/*==============================================================================

 Copyright (c) 2018 - 2026 by Roland Rabien.
 For more information visit www.rabiensoftware.com

 ==============================================================================*/

// <windows.h> and <hidsdi.h> are hoisted at global scope from
// gin_controllers.cpp before this file is included inside namespace gin.

#pragma comment (lib, "hid.lib")

/** Joysticks and gamepads that don't use XInput, read through Raw Input. For the
    others it only tells when there's something new.

    Windows sends the raw input of these devices to one window per process, so
    everybody shares this one through a SharedResourcePointer. Message thread only.
*/
class RawInputJoysticks
{
public:
    static constexpr int maxJoysticks = 4;

    class Listener
    {
    public:
        virtual ~Listener() = default;

        /** Called for every report that changes something, and when a joystick
            is plugged in or out. */
        virtual void joystickChanged (int index) = 0;

        /** One of the XInput controllers has sent something, or they are other
            ones than before. */
        virtual void xinputChanged (bool areOthers) = 0;
    };

    RawInputJoysticks()
    {
        const auto instance = (HINSTANCE) juce::Process::getCurrentModuleInstanceHandle();

        // Several modules in one process can have a copy of this
        className = "ginRawInput_" + juce::String::toHexString ((juce::pointer_sized_int) this);

        WNDCLASSEXW wc {};
        wc.cbSize        = sizeof (wc);
        wc.lpfnWndProc   = wndProc;
        wc.hInstance     = instance;
        wc.lpszClassName = className.toWideCharPointer();
        RegisterClassExW (&wc);

        window = CreateWindowExW (0, className.toWideCharPointer(), L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, instance, nullptr);
        jassert (window != nullptr);

        SetWindowLongPtrW (window, GWLP_USERDATA, (LONG_PTR) this);

        addPluggedInDevices();
        registerDevices (RIDEV_INPUTSINK | RIDEV_DEVNOTIFY, window);
    }

    ~RawInputJoysticks()
    {
        registerDevices (RIDEV_REMOVE, nullptr);

        SetWindowLongPtrW (window, GWLP_USERDATA, 0);
        DestroyWindow (window);
        UnregisterClassW (className.toWideCharPointer(), (HINSTANCE) juce::Process::getCurrentModuleInstanceHandle());
    }

    const GameControllerManager::State& getState (int index) const    { return joysticks[(size_t) index].state; }

    int getNumXInputControllers() const    { return (int) xinputControllers.size(); }

    void addListener    (Listener* l)  { listeners.add (l); }
    void removeListener (Listener* l)  { listeners.remove (l); }

private:
    using Button = GameController::Button;
    using Axis   = GameController::Axis;

    struct Value
    {
        USAGE usage = 0;
        LONG  min = 0, max = 0;
        USHORT numBits = 0;
    };

    struct Joystick
    {
        HANDLE       handle = nullptr;      // nullptr = unplugged
        juce::String path;                  // stays, so it gets the same index again

        juce::HeapBlock<char> preparsedData;
        std::vector<Value>    values;
        std::vector<USAGE>    pressedButtons;
        bool                  isPlayStation = false;

        GameControllerManager::State state;

        PHIDP_PREPARSED_DATA getPreparsedData() const    { return (PHIDP_PREPARSED_DATA) preparsedData.get(); }
    };

    //==========================================================================
    static void registerDevices (DWORD flags, HWND target)
    {
        RAWINPUTDEVICE devices[]
        {
            { HID_USAGE_PAGE_GENERIC, HID_USAGE_GENERIC_JOYSTICK, flags, target },
            { HID_USAGE_PAGE_GENERIC, HID_USAGE_GENERIC_GAMEPAD,  flags, target },
        };

        const auto ok = RegisterRawInputDevices (devices, (UINT) std::size (devices), sizeof (RAWINPUTDEVICE));
        jassert (ok);
        juce::ignoreUnused (ok);
    }

    void addPluggedInDevices()
    {
        UINT num = 0;
        GetRawInputDeviceList (nullptr, &num, sizeof (RAWINPUTDEVICELIST));

        std::vector<RAWINPUTDEVICELIST> list (num);
        num = GetRawInputDeviceList (list.data(), &num, sizeof (RAWINPUTDEVICELIST));

        if (num == (UINT) -1)
            return;

        for (UINT i = 0; i < num; ++i)
            if (list[i].dwType == RIM_TYPEHID)
                addDevice (list[i].hDevice);
    }

    static juce::String getPath (HANDLE device)
    {
        UINT size = 0;
        GetRawInputDeviceInfoW (device, RIDI_DEVICENAME, nullptr, &size);

        std::vector<wchar_t> path (size + 1);
        if (GetRawInputDeviceInfoW (device, RIDI_DEVICENAME, path.data(), &size) == (UINT) -1)
            return {};

        return juce::String (path.data());
    }

    static juce::String getProductName (const juce::String& path, const RID_DEVICE_INFO_HID& info)
    {
        wchar_t product[128] {};

        const auto file = CreateFileW (path.toWideCharPointer(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
        if (file != INVALID_HANDLE_VALUE)
        {
            HidD_GetProductString (file, product, sizeof (product) - sizeof (wchar_t));
            CloseHandle (file);
        }

        const auto name = juce::String (product).trim();
        if (name.isNotEmpty())
            return name;

        return "Joystick " + juce::String::toHexString ((int) info.dwVendorId).paddedLeft ('0', 4)
                     + ":" + juce::String::toHexString ((int) info.dwProductId).paddedLeft ('0', 4);
    }

    Joystick* findFreeSlot (const juce::String& path)
    {
        for (auto& j : joysticks)
            if (j.path == path)
                return j.handle == nullptr ? &j : nullptr;

        for (auto& j : joysticks)
            if (j.path.isEmpty())
                return &j;

        for (auto& j : joysticks)
            if (j.handle == nullptr)
                return &j;

        return nullptr;
    }

    Joystick* addDevice (HANDLE device)
    {
        RID_DEVICE_INFO info {};
        info.cbSize = sizeof (info);
        UINT size = sizeof (info);

        if (GetRawInputDeviceInfoW (device, RIDI_DEVICEINFO, &info, &size) == (UINT) -1 || info.dwType != RIM_TYPEHID)
            return nullptr;

        if (info.hid.usUsagePage != HID_USAGE_PAGE_GENERIC
            || (info.hid.usUsage != HID_USAGE_GENERIC_JOYSTICK && info.hid.usUsage != HID_USAGE_GENERIC_GAMEPAD))
            return nullptr;

        const auto path = getPath (device);

        if (path.isEmpty())
            return nullptr;

        // That's how Windows marks devices XInput takes care of
        if (path.containsIgnoreCase ("IG_"))
        {
            if (! isXInputController (device))
                xinputControllers.push_back (device);

            return nullptr;
        }

        auto* j = findFreeSlot (path);
        if (j == nullptr)
            return nullptr;

        size = 0;
        GetRawInputDeviceInfoW (device, RIDI_PREPARSEDDATA, nullptr, &size);

        juce::HeapBlock<char> preparsedData (size);
        if (size == 0 || GetRawInputDeviceInfoW (device, RIDI_PREPARSEDDATA, preparsedData.get(), &size) == (UINT) -1)
            return nullptr;

        constexpr DWORD sony = 0x054c;

        *j = {};
        j->handle          = device;
        j->path            = path;
        j->preparsedData   = std::move (preparsedData);
        j->isPlayStation   = info.hid.dwVendorId == sony;
        j->state.connected = true;
        j->state.name      = getProductName (path, info.hid);

        readCaps (*j);
        return j;
    }

    static void readCaps (Joystick& j)
    {
        j.pressedButtons.resize (HidP_MaxUsageListLength (HidP_Input, HID_USAGE_PAGE_BUTTON, j.getPreparsedData()));

        HIDP_CAPS caps {};
        if (HidP_GetCaps (j.getPreparsedData(), &caps) != HIDP_STATUS_SUCCESS || caps.NumberInputValueCaps == 0)
            return;

        auto num = caps.NumberInputValueCaps;
        std::vector<HIDP_VALUE_CAPS> valueCaps (num);

        if (HidP_GetValueCaps (HidP_Input, valueCaps.data(), &num, j.getPreparsedData()) != HIDP_STATUS_SUCCESS)
            return;

        for (USHORT i = 0; i < num; ++i)
        {
            const auto& v = valueCaps[i];

            if (v.UsagePage != HID_USAGE_PAGE_GENERIC)
                continue;

            const int first = v.IsRange ? v.Range.UsageMin : v.NotRange.Usage;
            const int last  = v.IsRange ? v.Range.UsageMax : v.NotRange.Usage;

            // Many devices with unsigned 16 bit values say that the biggest one is -1
            const auto max = v.LogicalMax > v.LogicalMin || v.BitSize >= 32 ? v.LogicalMax
                                                                            : v.LogicalMin + (LONG) ((1u << v.BitSize) - 1);

            for (int usage = first; usage <= last; ++usage)
                j.values.push_back ({ (USAGE) usage, v.LogicalMin, max, v.BitSize });
        }
    }

    //==========================================================================
    /** Returns nothing if the device doesn't have it, or it isn't in this report. */
    static std::optional<LONG> readValue (const Joystick& j, const Value& v, char* report, ULONG size)
    {
        ULONG raw = 0;
        if (HidP_GetUsageValue (HidP_Input, HID_USAGE_PAGE_GENERIC, 0, v.usage, &raw, j.getPreparsedData(), report, size) != HIDP_STATUS_SUCCESS)
            return {};

        if (v.min < 0 && v.numBits < 32 && (raw & (1u << (v.numBits - 1))) != 0)
            raw |= ~0u << v.numBits;

        return (LONG) raw;
    }

    static const Value* findValue (const Joystick& j, USAGE usage)
    {
        for (auto& v : j.values)
            if (v.usage == usage)
                return &v;

        return nullptr;
    }

    /** -1..1 */
    static std::optional<float> readAxis (const Joystick& j, USAGE usage, char* report, ULONG size)
    {
        const auto* v = findValue (j, usage);
        if (v == nullptr || v->max <= v->min)
            return {};

        const auto value = readValue (j, *v, report, size);
        if (! value.has_value())
            return {};

        return juce::jlimit (-1.0f, 1.0f, float ((double (*value) - v->min) / (double (v->max) - v->min) * 2.0 - 1.0));
    }

    /** The center is never exactly in the middle, not even with digital sticks. */
    static float withDeadzone (float v)
    {
        constexpr float size = 0.1f;

        return std::abs (v) <= size ? 0.0f : (v - std::copysign (size, v)) / (1.0f - size);
    }

    static void readButtons (Joystick& j, char* report, ULONG size)
    {
        // There's no standard for the order. This is the one of most gamepads
        // on Linux and in XInput, only Sony has its own
        static constexpr Button anyDevice[]   { Button::faceDown, Button::faceRight, Button::faceLeft,  Button::faceUp };
        static constexpr Button playStation[] { Button::faceLeft, Button::faceDown,  Button::faceRight, Button::faceUp };

        static constexpr Button others[]
        {
            Button::leftShoulder, Button::rightShoulder, Button::leftTrigger, Button::rightTrigger,
            Button::select, Button::start, Button::leftStick, Button::rightStick, Button::home
        };

        auto num = (ULONG) j.pressedButtons.size();
        if (num == 0 || HidP_GetUsages (HidP_Input, HID_USAGE_PAGE_BUTTON, 0, j.pressedButtons.data(), &num, j.getPreparsedData(), report, size) != HIDP_STATUS_SUCCESS)
            return;

        const auto isPressed = [&] (size_t index)
        {
            const auto end = j.pressedButtons.begin() + (int) num;
            return std::find (j.pressedButtons.begin(), end, (USAGE) (index + 1)) != end;
        };

        auto& s = j.state;
        const auto& face = j.isPlayStation ? playStation : anyDevice;

        for (size_t i = 0; i < std::size (face); ++i)
            s.buttons[(size_t) face[i]] = isPressed (i);

        for (size_t i = 0; i < std::size (others); ++i)
        {
            const auto pressed = isPressed (std::size (face) + i);

            // The manager makes the trigger buttons from their axes
            if (others[i] == Button::leftTrigger)
                s.axes[(size_t) Axis::leftTrigger] = pressed ? 1.0f : 0.0f;
            else if (others[i] == Button::rightTrigger)
                s.axes[(size_t) Axis::rightTrigger] = pressed ? 1.0f : 0.0f;
            else
                s.buttons[(size_t) others[i]] = pressed;
        }
    }

    static void readAxes (Joystick& j, char* report, ULONG size)
    {
        auto& s = j.state;

        const auto setAxis = [&] (Axis axis, USAGE usage)
        {
            if (const auto v = readAxis (j, usage, report, size))
                s.axes[(size_t) axis] = withDeadzone (*v);
        };

        setAxis (Axis::leftX,  HID_USAGE_GENERIC_X);
        setAxis (Axis::leftY,  HID_USAGE_GENERIC_Y);
        setAxis (Axis::rightX, HID_USAGE_GENERIC_Z);
        setAxis (Axis::rightY, HID_USAGE_GENERIC_RZ);

        if (j.isPlayStation)
        {
            const auto setTrigger = [&] (Axis axis, USAGE usage)
            {
                if (const auto v = readAxis (j, usage, report, size))
                    s.axes[(size_t) axis] = (*v + 1.0f) * 0.5f;
            };

            setTrigger (Axis::leftTrigger,  HID_USAGE_GENERIC_RX);
            setTrigger (Axis::rightTrigger, HID_USAGE_GENERIC_RY);
        }
    }

    /** Many joysticks only have a stick or only a hat, then it's both. */
    static void readDpad (Joystick& j, char* report, ULONG size)
    {
        auto& s = j.state;

        const auto setDpad = [&s] (bool up, bool right, bool down, bool left)
        {
            s.buttons[(size_t) Button::dpadUp]    = up;
            s.buttons[(size_t) Button::dpadRight] = right;
            s.buttons[(size_t) Button::dpadDown]  = down;
            s.buttons[(size_t) Button::dpadLeft]  = left;
        };

        const auto* hat = findValue (j, HID_USAGE_GENERIC_HATSWITCH);

        if (hat == nullptr)
        {
            const auto x = s.axes[(size_t) Axis::leftX];
            const auto y = s.axes[(size_t) Axis::leftY];

            setDpad (y < -0.5f, x > 0.5f, y > 0.5f, x < -0.5f);
            return;
        }

        const auto value = readValue (j, *hat, report, size);
        if (! value.has_value())
            return;

        // Clockwise from the top in 4 or 8 steps, anything else is the center
        const auto isCentered = *value < hat->min || *value > hat->max;
        const auto direction  = isCentered ? -1 : int ((*value - hat->min) * 8 / (hat->max - hat->min + 1));

        const auto up    = direction == 7 || direction == 0 || direction == 1;
        const auto right = direction >= 1 && direction <= 3;
        const auto down  = direction >= 3 && direction <= 5;
        const auto left  = direction >= 5 && direction <= 7;

        setDpad (up, right, down, left);

        if (findValue (j, HID_USAGE_GENERIC_X) == nullptr)
        {
            s.axes[(size_t) Axis::leftX] = right ? 1.0f : left ? -1.0f : 0.0f;
            s.axes[(size_t) Axis::leftY] = down  ? 1.0f : up   ? -1.0f : 0.0f;
        }
    }

    //==========================================================================
    void notify (const Joystick& j)
    {
        const auto index = int (&j - joysticks.data());
        listeners.call ([index] (Listener& l) { l.joystickChanged (index); });
    }

    void notifyXInput (bool areOthers)
    {
        listeners.call ([areOthers] (Listener& l) { l.xinputChanged (areOthers); });
    }

    bool isXInputController (HANDLE device) const
    {
        return std::find (xinputControllers.begin(), xinputControllers.end(), device) != xinputControllers.end();
    }

    Joystick* findJoystick (HANDLE device)
    {
        for (auto& j : joysticks)
            if (device != nullptr && j.handle == device)
                return &j;

        return nullptr;
    }

    void handleInput (HRAWINPUT input)
    {
        // A listener may be the last one who uses this
        const juce::SharedResourcePointer<RawInputJoysticks> keepAlive;

        RAWINPUTHEADER header {};
        UINT size = sizeof (header);
        if (GetRawInputData (input, RID_HEADER, &header, &size, sizeof (RAWINPUTHEADER)) == (UINT) -1)
            return;

        if (isXInputController (header.hDevice))
        {
            notifyXInput (false);
            return;
        }

        size = 0;
        GetRawInputData (input, RID_INPUT, nullptr, &size, sizeof (RAWINPUTHEADER));

        // It has to be aligned like a RAWINPUT
        std::vector<RAWINPUT> buffer (size / sizeof (RAWINPUT) + 1);
        if (size == 0 || GetRawInputData (input, RID_INPUT, buffer.data(), &size, sizeof (RAWINPUTHEADER)) == (UINT) -1)
            return;

        auto& raw = buffer.front();
        if (raw.header.dwType != RIM_TYPEHID)
            return;

        for (DWORD i = 0; i < raw.data.hid.dwCount; ++i)
        {
            auto* j = findJoystick (raw.header.hDevice);
            if (j == nullptr)
                return;

            const auto reportSize = (ULONG) raw.data.hid.dwSizeHid;
            auto*      report     = (char*) raw.data.hid.bRawData + i * reportSize;

            const auto oldButtons = j->state.buttons;
            const auto oldAxes    = j->state.axes;

            readButtons (*j, report, reportSize);
            readAxes    (*j, report, reportSize);
            readDpad    (*j, report, reportSize);

            if (j->state.buttons != oldButtons || j->state.axes != oldAxes)
                notify (*j);
        }
    }

    void handleDeviceChange (WPARAM change, HANDLE device)
    {
        const juce::SharedResourcePointer<RawInputJoysticks> keepAlive;

        if (change == GIDC_ARRIVAL)
        {
            if (findJoystick (device) != nullptr || isXInputController (device))
                return;

            if (auto* j = addDevice (device))
                notify (*j);
            else if (isXInputController (device))
                notifyXInput (true);
        }
        else if (isXInputController (device))
        {
            xinputControllers.erase (std::find (xinputControllers.begin(), xinputControllers.end(), device));
            notifyXInput (true);
        }
        else if (auto* j = findJoystick (device))
        {
            j->handle = nullptr;
            j->state  = {};
            notify (*j);
        }
    }

    static LRESULT CALLBACK wndProc (HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam)
    {
        if (auto* self = (RawInputJoysticks*) GetWindowLongPtrW (hwnd, GWLP_USERDATA))
        {
            if (message == WM_INPUT)
                self->handleInput ((HRAWINPUT) lParam);
            else if (message == WM_INPUT_DEVICE_CHANGE)
                self->handleDeviceChange (wParam, (HANDLE) lParam);
        }

        return DefWindowProcW (hwnd, message, wParam, lParam);
    }

    juce::String className;
    HWND         window = nullptr;

    std::array<Joystick, (size_t) maxJoysticks> joysticks;
    std::vector<HANDLE>                         xinputControllers;
    juce::ListenerList<Listener>                listeners;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (RawInputJoysticks)
};
