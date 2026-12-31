/*==============================================================================

 Copyright (c) 2018 - 2026 by Roland Rabien.
 For more information visit www.rabiensoftware.com

 ==============================================================================*/

// Note: <GameController/GameController.h> is imported at global scope from
// gin_controllers.mm before this file is included inside namespace gin.

/** All controllers GameController.framework knows. A controller only calls one
    handler, so everybody shares this through a SharedResourcePointer. Message
    thread only.
*/
class MacControllers
{
public:
    class Listener
    {
    public:
        virtual ~Listener() = default;

        /** Called for every change, and when a controller is plugged in or out. */
        virtual void controllerChanged (int port) = 0;
    };

    MacControllers()
    {
        const auto observe = [] (NSNotificationName name, std::function<void (GCController*)> callback)
        {
            return [[NSNotificationCenter defaultCenter] addObserverForName: name
                                                                     object: nil
                                                                      queue: [NSOperationQueue mainQueue]
                                                                 usingBlock: ^(NSNotification* n)
                                                                 {
                                                                     // A listener may be the last one who uses this
                                                                     const juce::SharedResourcePointer<MacControllers> keepAlive;
                                                                     callback ((GCController*) n.object);
                                                                 }];
        };

        connectObserver    = observe (GCControllerDidConnectNotification,    [this] (GCController* c) { add (c); });
        disconnectObserver = observe (GCControllerDidDisconnectNotification, [this] (GCController* c) { remove (c); });

        for (GCController* c in [GCController controllers])
            add (c);

        // GameController.framework discovers controllers asynchronously — calling
        // startWirelessControllerDiscoveryWithCompletionHandler kicks off the BT
        // scan so wireless pads show up shortly after the app starts.
        [GCController startWirelessControllerDiscoveryWithCompletionHandler: ^{}];
    }

    ~MacControllers()
    {
        [GCController stopWirelessControllerDiscovery];

        [[NSNotificationCenter defaultCenter] removeObserver: connectObserver];
        [[NSNotificationCenter defaultCenter] removeObserver: disconnectObserver];

        for (int port = 0; port < (int) pinned.size(); ++port)
            unpin (port);
    }

    /** nil if there's none. */
    GCController* getController (int port) const
    {
        return (__bridge GCController*) pinned[(size_t) port];
    }

    void addListener    (Listener* l)  { listeners.add (l); }
    void removeListener (Listener* l)  { listeners.remove (l); }

private:
    int findPort (GCController* c) const
    {
        for (int port = 0; port < (int) pinned.size(); ++port)
            if (getController (port) == c)
                return port;

        return -1;
    }

    void add (GCController* c)
    {
        const auto port = findPort (nil);
        if (c == nil || port < 0 || findPort (c) >= 0)
            return;

        pinned[(size_t) port] = c;
        CFRetain ((__bridge CFTypeRef) c);

        c.extendedGamepad.valueChangedHandler = ^(GCExtendedGamepad*, GCControllerElement*)
        {
            const juce::SharedResourcePointer<MacControllers> keepAlive;
            notify (port);
        };

        notify (port);
    }

    void remove (GCController* c)
    {
        const auto port = findPort (c);
        if (c == nil || port < 0)
            return;

        unpin (port);
        notify (port);
    }

    void unpin (int port)
    {
        GCController* c = getController (port);
        if (c == nil)
            return;

        c.extendedGamepad.valueChangedHandler = nil;
        pinned[(size_t) port] = nil;
        CFRelease ((__bridge CFTypeRef) c);
    }

    void notify (int port)
    {
        listeners.call ([port] (Listener& l) { l.controllerChanged (port); });
    }

    std::array<id, (size_t) GameControllerManager::maxControllers> pinned {};
    juce::ListenerList<Listener> listeners;

    id connectObserver    = nil;
    id disconnectObserver = nil;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MacControllers)
};

//==============================================================================
class GameControllerMacBackend : public GameControllerManager::Backend,
                                 private MacControllers::Listener
{
public:
    GameControllerMacBackend()
    {
        controllers->addListener (this);
    }

    ~GameControllerMacBackend() override
    {
        controllers->removeListener (this);
    }

    void getState (int port, GameControllerManager::State& s) override
    {
        @autoreleasepool
        {
            GCController* controller = controllers->getController (port);
            if (controller == nil)
            {
                s.connected = false;
                return;
            }

            s.connected = true;
            s.name = controller.vendorName != nil
                       ? juce::String::fromUTF8 ([controller.vendorName UTF8String])
                       : juce::String ("Game Controller");

            GCExtendedGamepad* g = controller.extendedGamepad;
            if (g == nil)
                return; // Connected but not an extended gamepad — leave inputs at default.

            auto setBtn = [&] (GameController::Button b, GCControllerButtonInput* input)
            {
                s.buttons[(size_t) b] = (input != nil) && input.isPressed;
            };

            setBtn (GameController::Button::faceDown,      g.buttonA);
            setBtn (GameController::Button::faceRight,     g.buttonB);
            setBtn (GameController::Button::faceLeft,      g.buttonX);
            setBtn (GameController::Button::faceUp,        g.buttonY);

            setBtn (GameController::Button::leftShoulder,  g.leftShoulder);
            setBtn (GameController::Button::rightShoulder, g.rightShoulder);

            setBtn (GameController::Button::dpadUp,        g.dpad.up);
            setBtn (GameController::Button::dpadDown,      g.dpad.down);
            setBtn (GameController::Button::dpadLeft,      g.dpad.left);
            setBtn (GameController::Button::dpadRight,     g.dpad.right);

            // Stick clicks were added in macOS 10.14.1.
            if (@available (macOS 10.14.1, *))
            {
                setBtn (GameController::Button::leftStick,  g.leftThumbstickButton);
                setBtn (GameController::Button::rightStick, g.rightThumbstickButton);
            }

            // Menu/start, options/select were added at different points.
            setBtn (GameController::Button::start, g.buttonMenu);

            if (@available (macOS 10.15, *))
                setBtn (GameController::Button::select, g.buttonOptions);

            if (@available (macOS 11.0, *))
                setBtn (GameController::Button::home, g.buttonHome);

            s.axes[(size_t) GameController::Axis::leftX]  =  g.leftThumbstick.xAxis.value;
            s.axes[(size_t) GameController::Axis::leftY]  = -g.leftThumbstick.yAxis.value;
            s.axes[(size_t) GameController::Axis::rightX] =  g.rightThumbstick.xAxis.value;
            s.axes[(size_t) GameController::Axis::rightY] = -g.rightThumbstick.yAxis.value;

            s.axes[(size_t) GameController::Axis::leftTrigger]  = g.leftTrigger.value;
            s.axes[(size_t) GameController::Axis::rightTrigger] = g.rightTrigger.value;
        }
    }

private:
    void controllerChanged (int port) override
    {
        if (onStateChanged)
            onStateChanged (port);
    }

    juce::SharedResourcePointer<MacControllers> controllers;
};

std::unique_ptr<GameControllerManager::Backend> createGameControllerBackend()
{
    return std::make_unique<GameControllerMacBackend>();
}
