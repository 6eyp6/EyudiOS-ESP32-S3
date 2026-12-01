#ifndef ESP_USB_HOST_H
#define ESP_USB_HOST_H

#include <Arduino.h>
#include <functional>
#include <usb/usb_host.h>

// ==============================================================================
// 🚀 EspUsbHost: Production Native USB Host Driver for ESP32-S3 (EyudiOS Edition)
// ==============================================================================
// Supports:
//  - USB HID Keyboards (Boot & Report, 6KRO / NKRO, multi-lingual ASCII translation)
//  - USB HID Mice (Buttons, Movement Deltas, Scroll Wheel, Pan)
//  - USB HID Gamepads & Joysticks (D-pad/Hat Switch, Buttons, Analog Sticks)
//  - USB Consumer Control (Multimedia / Volume / Playback keys)
//  - USB Hubs & Composite Multi-interface Devices (Wireless Keyboard + Mouse combos)
//  - Hotplugging & Safe Device Lifecycle Handling
// ==============================================================================

// Mouse Button Bitmasks
#define ESP_USB_HOST_MOUSE_LEFT    0x01
#define ESP_USB_HOST_MOUSE_RIGHT   0x02
#define ESP_USB_HOST_MOUSE_MIDDLE  0x04
#define ESP_USB_HOST_MOUSE_BACK    0x08
#define ESP_USB_HOST_MOUSE_FORWARD 0x10

// Keyboard Modifier Bitmasks
#define ESP_USB_HOST_MOD_LCTRL     0x01
#define ESP_USB_HOST_MOD_LSHIFT    0x02
#define ESP_USB_HOST_MOD_LALT      0x04
#define ESP_USB_HOST_MOD_LGUI      0x08
#define ESP_USB_HOST_MOD_RCTRL     0x10
#define ESP_USB_HOST_MOD_RSHIFT    0x20
#define ESP_USB_HOST_MOD_RALT      0x40
#define ESP_USB_HOST_MOD_RGUI      0x80

// Consumer Control Usages
#define ESP_USB_HOST_CONSUMER_VOLUME_UP     0x00E9
#define ESP_USB_HOST_CONSUMER_VOLUME_DOWN   0x00EA
#define ESP_USB_HOST_CONSUMER_MUTE          0x00E2
#define ESP_USB_HOST_CONSUMER_PLAY_PAUSE    0x00CD
#define ESP_USB_HOST_CONSUMER_NEXT_TRACK    0x00B5
#define ESP_USB_HOST_CONSUMER_PREV_TRACK    0x00B6

// Events Data Structures
struct EspUsbHostKeyboardEvent {
    uint8_t address = 0;
    uint8_t interfaceNumber = 0;
    bool pressed = false;
    bool released = false;
    uint8_t keycode = 0;       // USB HID Keycode (0x04 = 'a', 0x28 = Enter, etc.)
    uint8_t ascii = 0;         // ASCII character translation (0 if non-printable)
    uint8_t modifiers = 0;     // Shift, Ctrl, Alt, GUI bitmask
    bool numLock = false;
    bool capsLock = false;
    bool scrollLock = false;
};

struct EspUsbHostMouseEvent {
    uint8_t address = 0;
    uint8_t interfaceNumber = 0;
    int16_t x = 0;             // Delta X
    int16_t y = 0;             // Delta Y
    int16_t wheel = 0;         // Vertical scroll wheel delta (+1 up, -1 down)
    int16_t pan = 0;           // Horizontal scroll delta
    uint8_t buttons = 0;       // Bitmask: bit 0 Left, bit 1 Right, bit 2 Middle
    uint8_t previousButtons = 0;
    bool moved = false;
    bool buttonsChanged = false;
};

struct EspUsbHostGamepadEvent {
    uint8_t address = 0;
    uint8_t interfaceNumber = 0;
    int16_t leftX = 0;         // Normalized -128 .. 127
    int16_t leftY = 0;         // Normalized -128 .. 127
    int16_t rightX = 0;        // Normalized -128 .. 127
    int16_t rightY = 0;        // Normalized -128 .. 127
    int8_t hatX = 0;           // D-Pad X: -1 Left, 0 Center, 1 Right
    int8_t hatY = 0;           // D-Pad Y: -1 Up, 0 Center, 1 Down
    uint8_t hat = 8;           // 0=Up .. 7=UpLeft, 8=Center
    uint32_t buttons = 0;      // 32-bit button bitmask
    bool dpadUp = false;
    bool dpadDown = false;
    bool dpadLeft = false;
    bool dpadRight = false;
    bool buttonA = false;      // Cross / A
    bool buttonB = false;      // Circle / B
    bool buttonX = false;      // Square / X
    bool buttonY = false;      // Triangle / Y
    bool buttonL1 = false;
    bool buttonR1 = false;
    bool buttonL2 = false;
    bool buttonR2 = false;
    bool buttonSelect = false;
    bool buttonStart = false;
};

struct EspUsbHostConsumerControlEvent {
    uint8_t address = 0;
    uint8_t interfaceNumber = 0;
    uint16_t usage = 0;        // 0x00E9 Volume Up, 0x00EA Volume Down, etc.
    bool pressed = false;
};

struct EspUsbHostDeviceInfo {
    uint8_t address = 0;
    uint16_t vid = 0;
    uint16_t pid = 0;
    uint8_t deviceClass = 0;
    uint8_t deviceSubClass = 0;
    uint8_t deviceProtocol = 0;
    const char *productName = "";
};

struct EspUsbHostConfig {
    uint32_t taskStackSize = 6144;
    UBaseType_t taskPriority = 5;
    BaseType_t taskCore = 0;   // Pin USB host events to Core 0 (leaving Core 1 for VGA / UI)
    int vbusPin = 21;          // 5V VBUS enable pin for ESP32-S3
    bool enableVbus = true;
};

class EspUsbHost {
public:
    using KeyboardCallback = std::function<void(const EspUsbHostKeyboardEvent&)>;
    using MouseCallback = std::function<void(const EspUsbHostMouseEvent&)>;
    using GamepadCallback = std::function<void(const EspUsbHostGamepadEvent&)>;
    using ConsumerControlCallback = std::function<void(const EspUsbHostConsumerControlEvent&)>;
    using DeviceCallback = std::function<void(const EspUsbHostDeviceInfo&)>;

    EspUsbHost();
    ~EspUsbHost();

    bool begin();
    bool begin(const EspUsbHostConfig &config);
    void end();
    bool ready() const { return _ready; }

    void onKeyboard(KeyboardCallback cb) { _keyboardCb = cb; }
    void onMouse(MouseCallback cb) { _mouseCb = cb; }
    void onGamepad(GamepadCallback cb) { _gamepadCb = cb; }
    void onConsumerControl(ConsumerControlCallback cb) { _consumerControlCb = cb; }
    void onDeviceConnected(DeviceCallback cb) { _deviceConnectedCb = cb; }
    void onDeviceDisconnected(DeviceCallback cb) { _deviceDisconnectedCb = cb; }

    // Helpers
    static char hidCodeToAscii(uint8_t keycode, uint8_t modifiers);
    static const char* getConsumerUsageName(uint16_t usage);

private:
    enum EndpointType {
        EP_TYPE_UNKNOWN = 0,
        EP_TYPE_KEYBOARD,
        EP_TYPE_MOUSE,
        EP_TYPE_GAMEPAD,
        EP_TYPE_CONSUMER
    };

    struct InterfaceEndpoint {
        usb_device_handle_t dev_hdl = NULL;
        uint8_t address = 0;
        uint8_t iface_num = 0;
        uint8_t ep_addr = 0;
        uint8_t ep_interval = 10;
        size_t max_packet_size = 8;
        usb_transfer_t *transfer = NULL;
        EndpointType type = EP_TYPE_UNKNOWN;
        bool active = false;
        uint8_t prevKeys[6] = {0};
        uint8_t prevModifiers = 0;
        uint8_t prevMouseButtons = 0;
        int8_t hasReportId = -1; // -1: bilinmiyor/otomatik tespit, 0: Report ID yok, 1: Report ID var
    };

    static const size_t MAX_ENDPOINTS = 8;
    InterfaceEndpoint _endpoints[MAX_ENDPOINTS];

    usb_host_client_handle_t _clientHdl = NULL;
    TaskHandle_t _taskHdl = NULL;
    EspUsbHostConfig _config;
    volatile bool _running = false;
    volatile bool _ready = false;

    KeyboardCallback _keyboardCb = nullptr;
    MouseCallback _mouseCb = nullptr;
    GamepadCallback _gamepadCb = nullptr;
    ConsumerControlCallback _consumerControlCb = nullptr;
    DeviceCallback _deviceConnectedCb = nullptr;
    DeviceCallback _deviceDisconnectedCb = nullptr;

    static void _usbLibTask(void *arg);
    static void _clientEventCallback(const usb_host_client_event_msg_t *eventMsg, void *arg);
    static void _transferCallback(usb_transfer_t *transfer);

    void _handleNewDevice(uint8_t address);
    void _handleDeviceGone(usb_device_handle_t dev_hdl);
    void _parseConfigDescriptor(usb_device_handle_t dev_hdl, uint8_t address, const usb_config_desc_t *config_desc);
    void _processReport(InterfaceEndpoint *ep, const uint8_t *data, size_t len);
    void _processKeyboardReport(InterfaceEndpoint *ep, const uint8_t *data, size_t len);
    void _processMouseReport(InterfaceEndpoint *ep, const uint8_t *data, size_t len);
    void _processGamepadReport(InterfaceEndpoint *ep, const uint8_t *data, size_t len);

    InterfaceEndpoint* _allocateEndpointSlot();
    void _freeEndpointsForDevice(usb_device_handle_t dev_hdl);
};

// Global instance export
extern EspUsbHost usbHost;

#endif // ESP_USB_HOST_H
