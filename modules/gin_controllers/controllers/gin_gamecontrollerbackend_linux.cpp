/*==============================================================================

 Copyright (c) 2018 - 2026 by Roland Rabien.
 For more information visit www.rabiensoftware.com

 ==============================================================================*/

// System headers (fcntl.h, unistd.h, sys/inotify.h, linux/joystick.h, etc.) are hoisted
// at global scope from gin_controllers.cpp before this file is included
// inside namespace gin — including them here would put `::open`, `::close`,
// `::ioctl` into `gin::` and break the calls below.

namespace
{
    // Standard xpad (Xbox-style) layout. Most popular pads — Xbox, PS via
    // ds4drv/dualsensectl, generic XInput-compatible USB pads — present this
    // ordering through joydev. Vendor-specific quirks would need an SDL-style
    // mapping database, which is outside the scope of this module.
    constexpr int kBtnA      = 0;
    constexpr int kBtnB      = 1;
    constexpr int kBtnX      = 2;
    constexpr int kBtnY      = 3;
    constexpr int kBtnLB     = 4;
    constexpr int kBtnRB     = 5;
    constexpr int kBtnSelect = 6;
    constexpr int kBtnStart  = 7;
    constexpr int kBtnHome   = 8;
    constexpr int kBtnLStick = 9;
    constexpr int kBtnRStick = 10;

    constexpr int kAxisLX = 0;
    constexpr int kAxisLY = 1;
    constexpr int kAxisLT = 2;
    constexpr int kAxisRX = 3;
    constexpr int kAxisRY = 4;
    constexpr int kAxisRT = 5;
    constexpr int kAxisDX = 6;   // dpad as analog axis (-1 / 0 / +1)
    constexpr int kAxisDY = 7;
}

/** Reads /dev/input/js*. The message loop calls when a joystick has sent something,
    and inotify when there's another one.
*/
class JoydevBackend : public GameControllerManager::Backend
{
public:
    JoydevBackend()
    {
        // Before opening them, so that none gets lost in between
        startWatching();

        for (int port = 0; port < GameControllerManager::maxControllers; ++port)
            open (port);
    }

    ~JoydevBackend() override
    {
        for (int port = 0; port < GameControllerManager::maxControllers; ++port)
            close (port);

        if (watchFd >= 0)
        {
            juce::LinuxEventLoop::unregisterFdCallback (watchFd);
            ::close (watchFd);
        }
    }

    void getState (int port, GameControllerManager::State& s) override
    {
        const auto& dev = devices[(size_t) port];

        if (dev.fd < 0)
        {
            s.connected = false;
            return;
        }

        s.connected = true;
        s.name      = dev.name;

        auto setBtnIfValid = [&] (GameController::Button b, int idx)
        {
            if (idx >= 0 && idx < (int) dev.btnState.size())
                s.buttons[(size_t) b] = dev.btnState[(size_t) idx];
        };

        setBtnIfValid (GameController::Button::faceDown,      kBtnA);
        setBtnIfValid (GameController::Button::faceRight,     kBtnB);
        setBtnIfValid (GameController::Button::faceLeft,      kBtnX);
        setBtnIfValid (GameController::Button::faceUp,        kBtnY);
        setBtnIfValid (GameController::Button::leftShoulder,  kBtnLB);
        setBtnIfValid (GameController::Button::rightShoulder, kBtnRB);
        setBtnIfValid (GameController::Button::select,        kBtnSelect);
        setBtnIfValid (GameController::Button::start,         kBtnStart);
        setBtnIfValid (GameController::Button::home,          kBtnHome);
        setBtnIfValid (GameController::Button::leftStick,     kBtnLStick);
        setBtnIfValid (GameController::Button::rightStick,    kBtnRStick);

        auto axis = [&] (int idx) -> float
        {
            if (idx < 0 || idx >= dev.numAxes)
                return 0.0f;
            return juce::jlimit (-1.0f, 1.0f, float (dev.axisState[(size_t) idx]) / 32767.0f);
        };

        s.axes[(size_t) GameController::Axis::leftX]  = axis (kAxisLX);
        s.axes[(size_t) GameController::Axis::leftY]  = axis (kAxisLY);
        s.axes[(size_t) GameController::Axis::rightX] = axis (kAxisRX);
        s.axes[(size_t) GameController::Axis::rightY] = axis (kAxisRY);

        // Triggers come through as -1..1 on joydev; remap to 0..1. Without them the
        // center of an axis would be a trigger that's half pressed.
        if (dev.numAxes > kAxisRT)
        {
            s.axes[(size_t) GameController::Axis::leftTrigger]  = juce::jlimit (0.0f, 1.0f, (axis (kAxisLT) + 1.0f) * 0.5f);
            s.axes[(size_t) GameController::Axis::rightTrigger] = juce::jlimit (0.0f, 1.0f, (axis (kAxisRT) + 1.0f) * 0.5f);
        }

        // Convert dpad axes to digital button state. Many joysticks only have a
        // stick, then it's both.
        const bool hasDpad = dev.numAxes > kAxisDY;
        const float dx = axis (hasDpad ? kAxisDX : kAxisLX);
        const float dy = axis (hasDpad ? kAxisDY : kAxisLY);
        s.buttons[(size_t) GameController::Button::dpadLeft]  = dx < -0.5f;
        s.buttons[(size_t) GameController::Button::dpadRight] = dx >  0.5f;
        s.buttons[(size_t) GameController::Button::dpadUp]    = dy < -0.5f;
        s.buttons[(size_t) GameController::Button::dpadDown]  = dy >  0.5f;
    }

private:
    struct Device
    {
        int fd = -1;
        int numAxes = 0;
        juce::String name;
        std::array<bool,   256> btnState  {};
        std::array<int16_t,  64> axisState {};
    };

    void notify (int port)
    {
        if (onStateChanged)
            onStateChanged (port);
    }

    //==========================================================================
    void startWatching()
    {
        watchFd = ::inotify_init1 (IN_NONBLOCK | IN_CLOEXEC);
        if (watchFd < 0)
        {
            DBG ("Can't watch for new joysticks: " << ::strerror (errno));
            return;
        }

        watchFolder();
        juce::LinuxEventLoop::registerFdCallback (watchFd, [this] (int) { folderChanged(); });
    }

    void watchFolder()
    {
        // It takes a moment until a new joystick may be opened, that's IN_ATTRIB
        isWatchingInput = ::inotify_add_watch (watchFd, "/dev/input", IN_CREATE | IN_ATTRIB | IN_DELETE) >= 0;

        // Without any input device the folder isn't there yet
        if (! isWatchingInput && ::inotify_add_watch (watchFd, "/dev", IN_CREATE) < 0)
            DBG ("Can't watch for new joysticks: " << ::strerror (errno));
    }

    void folderChanged()
    {
        alignas (inotify_event) char buffer[4096];

        for (;;)
        {
            const auto size = ::read (watchFd, buffer, sizeof (buffer));
            if (size <= 0)
                break;

            for (ssize_t pos = 0; pos < size;)
            {
                const auto* e = reinterpret_cast<const inotify_event*> (buffer + pos);
                pos += (ssize_t) (sizeof (inotify_event) + e->len);

                int port = -1;
                if (isWatchingInput && e->len > 0 && std::sscanf (e->name, "js%d", &port) == 1
                    && juce::isPositiveAndBelow (port, GameControllerManager::maxControllers))
                {
                    if ((e->mask & IN_DELETE) != 0 ? close (port) : open (port))
                        notify (port);
                }
            }
        }

        if (! isWatchingInput)
        {
            watchFolder();

            if (isWatchingInput)
                for (int port = 0; port < GameControllerManager::maxControllers; ++port)
                    if (open (port))
                        notify (port);
        }
    }

    //==========================================================================
    /** Returns true if it's a new one. */
    bool open (int port)
    {
        auto& dev = devices[(size_t) port];
        if (dev.fd >= 0)
            return false;

        const auto path = "/dev/input/js" + juce::String (port);

        dev.fd = ::open (path.toRawUTF8(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (dev.fd < 0)
            return false;

        char nameBuf[256] = {};
        if (::ioctl (dev.fd, JSIOCGNAME (sizeof (nameBuf) - 1), nameBuf) < 0)
            std::snprintf (nameBuf, sizeof (nameBuf), "joydev js%d", port);

        uint8_t numAxes = 0;
        ::ioctl (dev.fd, JSIOCGAXES, &numAxes);

        dev.name    = juce::String::fromUTF8 (nameBuf);
        dev.numAxes = juce::jmin ((int) numAxes, (int) dev.axisState.size());

        // It starts with an event for everything it has
        while (readEvent (dev) == ReadResult::ok) {}

        juce::LinuxEventLoop::registerFdCallback (dev.fd, [this, port] (int) { readDevice (port); });
        return true;
    }

    /** Returns true if there was one. */
    bool close (int port)
    {
        auto& dev = devices[(size_t) port];
        if (dev.fd < 0)
            return false;

        juce::LinuxEventLoop::unregisterFdCallback (dev.fd);
        ::close (dev.fd);
        dev = {};
        return true;
    }

    enum class ReadResult { ok, nothingLeft, unplugged };

    static ReadResult readEvent (Device& dev)
    {
        js_event e {};
        const ssize_t r = ::read (dev.fd, &e, sizeof (e));

        if (r != (ssize_t) sizeof (e))
            return r < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) ? ReadResult::nothingLeft
                                                                                      : ReadResult::unplugged;

        const auto type = e.type & ~JS_EVENT_INIT;

        if (type == JS_EVENT_BUTTON && e.number < dev.btnState.size())
            dev.btnState[e.number] = (e.value != 0);
        else if (type == JS_EVENT_AXIS && e.number < dev.axisState.size())
            dev.axisState[e.number] = e.value;

        return ReadResult::ok;
    }

    void readDevice (int port)
    {
        auto& dev = devices[(size_t) port];

        // One by one, so that a short press doesn't get lost
        for (;;)
        {
            const auto result = readEvent (dev);

            if (result == ReadResult::nothingLeft)
                return;

            if (result == ReadResult::unplugged)
                close (port);

            notify (port);

            if (dev.fd < 0)
                return;
        }
    }

    std::array<Device, (size_t) GameControllerManager::maxControllers> devices;

    int  watchFd         = -1;
    bool isWatchingInput = false;
};

std::unique_ptr<GameControllerManager::Backend> createGameControllerBackend()
{
    return std::make_unique<JoydevBackend>();
}
