#include "EspUsbHost.h"
#include "esp_log.h"

static const char *TAG = "EspUsbHost";

EspUsbHost usbHost;

EspUsbHost::EspUsbHost() {
    for (size_t i = 0; i < MAX_ENDPOINTS; i++) {
        _endpoints[i].active = false;
        _endpoints[i].transfer = NULL;
        _endpoints[i].dev_hdl = NULL;
        _endpoints[i].hasReportId = -1;
    }
}

EspUsbHost::~EspUsbHost() {
    end();
}

char EspUsbHost::hidCodeToAscii(uint8_t keycode, uint8_t modifiers) {
    bool shift = (modifiers & (ESP_USB_HOST_MOD_LSHIFT | ESP_USB_HOST_MOD_RSHIFT));

    // a-z / A-Z
    if (keycode >= 0x04 && keycode <= 0x1D) {
        char base = shift ? 'A' : 'a';
        return base + (keycode - 0x04);
    }
    // 1-0 / !-)
    if (keycode >= 0x1E && keycode <= 0x27) {
        const char unshifted[] = "1234567890";
        const char shifted[]   = "!@#$%^&*()";
        int idx = (keycode == 0x27) ? 9 : (keycode - 0x1E);
        return shift ? shifted[idx] : unshifted[idx];
    }
    switch (keycode) {
        case 0x28: return '\n'; // Enter
        case 0x2A: return '\b'; // Backspace
        case 0x2B: return '\t'; // Tab
        case 0x2C: return ' ';  // Space
        case 0x2D: return shift ? '_' : '-';
        case 0x2E: return shift ? '+' : '=';
        case 0x2F: return shift ? '{' : '[';
        case 0x30: return shift ? '}' : ']';
        case 0x31: return shift ? '|' : '\\';
        case 0x33: return shift ? ':' : ';';
        case 0x34: return shift ? '"' : '\'';
        case 0x35: return shift ? '~' : '`';
        case 0x36: return shift ? '<' : ',';
        case 0x37: return shift ? '>' : '.';
        case 0x38: return shift ? '?' : '/';
        // Keypad numbers (0x59 to 0x62: 1 to 9, 0)
        case 0x59: return '1';
        case 0x5A: return '2';
        case 0x5B: return '3';
        case 0x5C: return '4';
        case 0x5D: return '5';
        case 0x5E: return '6';
        case 0x5F: return '7';
        case 0x60: return '8';
        case 0x61: return '9';
        case 0x62: return '0';
        case 0x54: return '/';
        case 0x55: return '*';
        case 0x56: return '-';
        case 0x57: return '+';
        case 0x58: return '\n';
        default: return 0;
    }
}

const char* EspUsbHost::getConsumerUsageName(uint16_t usage) {
    switch (usage) {
        case ESP_USB_HOST_CONSUMER_VOLUME_UP:   return "Volume Up";
        case ESP_USB_HOST_CONSUMER_VOLUME_DOWN: return "Volume Down";
        case ESP_USB_HOST_CONSUMER_MUTE:        return "Mute";
        case ESP_USB_HOST_CONSUMER_PLAY_PAUSE:  return "Play/Pause";
        case ESP_USB_HOST_CONSUMER_NEXT_TRACK:  return "Next Track";
        case ESP_USB_HOST_CONSUMER_PREV_TRACK:  return "Previous Track";
        default:                                return "Consumer Control";
    }
}

bool EspUsbHost::begin() {
    return begin(EspUsbHostConfig());
}

bool EspUsbHost::begin(const EspUsbHostConfig &config) {
    if (_running) {
        ESP_LOGW(TAG, "USB Host already running");
        return true;
    }

    _config = config;

    // Enable VBUS 5V power supply to USB port if configured
    if (_config.enableVbus && _config.vbusPin >= 0) {
        ESP_LOGI(TAG, "Enabling VBUS Power on GPIO %d...", _config.vbusPin);
        pinMode(_config.vbusPin, OUTPUT);
        digitalWrite(_config.vbusPin, HIGH);
        delay(150); // Allow rail capacitors to charge
    }

    // 1. Install USB Host Library driver
    const usb_host_config_t host_config = {
        .skip_phy_setup = false,
        .intr_flags = ESP_INTR_FLAG_LEVEL1,
    };
    esp_err_t err = usb_host_install(&host_config);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "usb_host_install failed: 0x%x", err);
        return false;
    }

    // 2. Register USB Host Client
    const usb_host_client_config_t client_config = {
        .is_synchronous = false,
        .max_num_event_msg = 10,
        .async = {
            .client_event_callback = _clientEventCallback,
            .callback_arg = this,
        }
    };
    err = usb_host_client_register(&client_config, &_clientHdl);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "usb_host_client_register failed: 0x%x", err);
        usb_host_uninstall();
        return false;
    }

    _running = true;

    // 3. Create FreeRTOS Background Event Task
    BaseType_t taskRet;
    if (_config.taskCore == tskNO_AFFINITY) {
        taskRet = xTaskCreate(_usbLibTask, "UsbHostTask", _config.taskStackSize, this, _config.taskPriority, &_taskHdl);
    } else {
        taskRet = xTaskCreatePinnedToCore(_usbLibTask, "UsbHostTask", _config.taskStackSize, this, _config.taskPriority, &_taskHdl, _config.taskCore);
    }

    if (taskRet != pdPASS) {
        ESP_LOGE(TAG, "Failed to create USB Host event task");
        end();
        return false;
    }

    _ready = true;
    ESP_LOGI(TAG, "ESP32-S3 EspUsbHost started successfully (Core %d, Priority %d)", (int)_config.taskCore, (int)_config.taskPriority);
    return true;
}

void EspUsbHost::end() {
    _running = false;
    _ready = false;

    // Free all active interface transfers
    for (size_t i = 0; i < MAX_ENDPOINTS; i++) {
        if (_endpoints[i].active) {
            _endpoints[i].active = false;
            if (_endpoints[i].transfer) {
                usb_host_transfer_free(_endpoints[i].transfer);
                _endpoints[i].transfer = NULL;
            }
            if (_endpoints[i].dev_hdl) {
                usb_host_device_close(_clientHdl, _endpoints[i].dev_hdl);
                _endpoints[i].dev_hdl = NULL;
            }
        }
    }

    if (_taskHdl) {
        vTaskDelete(_taskHdl);
        _taskHdl = NULL;
    }

    if (_clientHdl) {
        usb_host_client_deregister(_clientHdl);
        _clientHdl = NULL;
    }

    usb_host_uninstall();

    if (_config.enableVbus && _config.vbusPin >= 0) {
        digitalWrite(_config.vbusPin, LOW);
    }
}

void EspUsbHost::_usbLibTask(void *arg) {
    EspUsbHost *host = (EspUsbHost *)arg;
    ESP_LOGI(TAG, "USB Lib Task running...");

    while (host->_running) {
        uint32_t event_flags = 0;
        esp_err_t err = usb_host_lib_handle_events(pdMS_TO_TICKS(10), &event_flags);
        if (err != ESP_OK && err != ESP_ERR_TIMEOUT) {
            ESP_LOGD(TAG, "lib_handle_events: 0x%x", err);
        }

        if (host->_clientHdl) {
            err = usb_host_client_handle_events(host->_clientHdl, pdMS_TO_TICKS(10));
            if (err != ESP_OK && err != ESP_ERR_TIMEOUT) {
                ESP_LOGD(TAG, "client_handle_events: 0x%x", err);
            }
        }

        if (event_flags & USB_HOST_LIB_EVENT_FLAGS_NO_CLIENTS) {
            usb_host_device_free_all();
        }

        vTaskDelay(pdMS_TO_TICKS(1));
    }

    vTaskDelete(NULL);
}

void EspUsbHost::_clientEventCallback(const usb_host_client_event_msg_t *eventMsg, void *arg) {
    EspUsbHost *host = (EspUsbHost *)arg;
    if (!host || !eventMsg) return;

    switch (eventMsg->event) {
        case USB_HOST_CLIENT_EVENT_NEW_DEV:
            ESP_LOGI(TAG, "New USB Device connected! Address: %d", eventMsg->new_dev.address);
            host->_handleNewDevice(eventMsg->new_dev.address);
            break;

        case USB_HOST_CLIENT_EVENT_DEV_GONE:
            ESP_LOGI(TAG, "USB Device disconnected: handle 0x%p", eventMsg->dev_gone.dev_hdl);
            host->_handleDeviceGone(eventMsg->dev_gone.dev_hdl);
            break;

        default:
            break;
    }
}

void EspUsbHost::_handleNewDevice(uint8_t address) {
    usb_device_handle_t dev_hdl = NULL;
    esp_err_t err = usb_host_device_open(_clientHdl, address, &dev_hdl);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "usb_host_device_open(addr %d) failed: 0x%x", address, err);
        return;
    }

    const usb_device_desc_t *dev_desc = NULL;
    err = usb_host_get_device_descriptor(dev_hdl, &dev_desc);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to get device descriptor: 0x%x", err);
        usb_host_device_close(_clientHdl, dev_hdl);
        return;
    }

    ESP_LOGI(TAG, "USB Device [Addr %d]: VID=0x%04X PID=0x%04X Class=0x%02X SubClass=0x%02X",
             address, dev_desc->idVendor, dev_desc->idProduct, dev_desc->bDeviceClass, dev_desc->bDeviceSubClass);

    if (_deviceConnectedCb) {
        EspUsbHostDeviceInfo info;
        info.address = address;
        info.vid = dev_desc->idVendor;
        info.pid = dev_desc->idProduct;
        info.deviceClass = dev_desc->bDeviceClass;
        info.deviceSubClass = dev_desc->bDeviceSubClass;
        info.deviceProtocol = dev_desc->bDeviceProtocol;
        _deviceConnectedCb(info);
    }

    // Get Active Configuration Descriptor
    const usb_config_desc_t *config_desc = NULL;
    err = usb_host_get_active_config_descriptor(dev_hdl, &config_desc);
    if (err != ESP_OK || !config_desc) {
        ESP_LOGE(TAG, "Failed to get config descriptor: 0x%x", err);
        usb_host_device_close(_clientHdl, dev_hdl);
        return;
    }

    // Parse and claim interfaces & endpoints
    _parseConfigDescriptor(dev_hdl, address, config_desc);
}

void EspUsbHost::_handleDeviceGone(usb_device_handle_t dev_hdl) {
    // Notify disconnected callback before cleanup
    if (_deviceDisconnectedCb) {
        EspUsbHostDeviceInfo info;
        for (size_t i = 0; i < MAX_ENDPOINTS; i++) {
            if (_endpoints[i].active && _endpoints[i].dev_hdl == dev_hdl) {
                info.address = _endpoints[i].address;
                break;
            }
        }
        _deviceDisconnectedCb(info);
    }

    _freeEndpointsForDevice(dev_hdl);
    usb_host_device_close(_clientHdl, dev_hdl);
}

EspUsbHost::InterfaceEndpoint* EspUsbHost::_allocateEndpointSlot() {
    for (size_t i = 0; i < MAX_ENDPOINTS; i++) {
        if (!_endpoints[i].active) {
            return &_endpoints[i];
        }
    }
    return NULL;
}

void EspUsbHost::_freeEndpointsForDevice(usb_device_handle_t dev_hdl) {
    for (size_t i = 0; i < MAX_ENDPOINTS; i++) {
        if (_endpoints[i].dev_hdl == dev_hdl) {
            _endpoints[i].active = false;
            if (_endpoints[i].transfer) {
                usb_host_transfer_free(_endpoints[i].transfer);
                _endpoints[i].transfer = NULL;
            }
            _endpoints[i].dev_hdl = NULL;
            memset(_endpoints[i].prevKeys, 0, sizeof(_endpoints[i].prevKeys));
            _endpoints[i].prevModifiers = 0;
            _endpoints[i].prevMouseButtons = 0;
            _endpoints[i].hasReportId = -1;
        }
    }
}

void EspUsbHost::_parseConfigDescriptor(usb_device_handle_t dev_hdl, uint8_t address, const usb_config_desc_t *config_desc) {
    const uint8_t *p = &config_desc->val[0];
    int totalLength = config_desc->wTotalLength;

    uint8_t currentIfaceNum = 0;
    EndpointType currentIfaceType = EP_TYPE_UNKNOWN;
    bool currentIfaceClaimed = false;

    while (totalLength > 2) {
        uint8_t bLength = p[0];
        uint8_t bDescriptorType = p[1];

        if (bLength == 0 || bLength > totalLength) break;

        if (bDescriptorType == USB_B_DESCRIPTOR_TYPE_INTERFACE) {
            const usb_intf_desc_t *intf = (const usb_intf_desc_t *)p;
            currentIfaceNum = intf->bInterfaceNumber;
            currentIfaceClaimed = false;
            currentIfaceType = EP_TYPE_UNKNOWN;

            ESP_LOGI(TAG, "Interface %d: Class=0x%02X SubClass=0x%02X Protocol=0x%02X",
                     intf->bInterfaceNumber, intf->bInterfaceClass, intf->bInterfaceSubClass, intf->bInterfaceProtocol);

            if (intf->bInterfaceClass == USB_CLASS_HID) {
                if (intf->bInterfaceProtocol == 1) {
                    currentIfaceType = EP_TYPE_KEYBOARD;
                } else if (intf->bInterfaceProtocol == 2) {
                    currentIfaceType = EP_TYPE_MOUSE;
                } else {
                    // Protocol 0: Generic HID -> gamepad or combo
                    currentIfaceType = EP_TYPE_GAMEPAD;
                }

                esp_err_t claimErr = usb_host_interface_claim(_clientHdl, dev_hdl, intf->bInterfaceNumber, intf->bAlternateSetting);
                if (claimErr == ESP_OK) {
                    currentIfaceClaimed = true;
                    ESP_LOGI(TAG, "Interface %d claimed successfully as %s", currentIfaceNum,
                             currentIfaceType == EP_TYPE_KEYBOARD ? "Keyboard" :
                             currentIfaceType == EP_TYPE_MOUSE ? "Mouse" : "Gamepad/HID");
                } else {
                    ESP_LOGW(TAG, "Failed to claim interface %d: 0x%x", currentIfaceNum, claimErr);
                }
            }
        }
        else if (bDescriptorType == USB_B_DESCRIPTOR_TYPE_ENDPOINT && currentIfaceClaimed) {
            const usb_ep_desc_t *ep = (const usb_ep_desc_t *)p;

            // Check if endpoint is Interrupt IN
            bool isInterrupt = ((ep->bmAttributes & USB_BM_ATTRIBUTES_XFERTYPE_MASK) == USB_BM_ATTRIBUTES_XFER_INT);
            bool isIn = ((ep->bEndpointAddress & USB_B_ENDPOINT_ADDRESS_EP_DIR_MASK) != 0);

            if (isInterrupt && isIn) {
                InterfaceEndpoint *slot = _allocateEndpointSlot();
                if (slot) {
                    slot->dev_hdl = dev_hdl;
                    slot->address = address;
                    slot->iface_num = currentIfaceNum;
                    slot->ep_addr = ep->bEndpointAddress;
                    slot->ep_interval = ep->bInterval;
                    slot->max_packet_size = (ep->wMaxPacketSize > 0 && ep->wMaxPacketSize <= 64) ? ep->wMaxPacketSize : 8;
                    slot->type = currentIfaceType;
                    slot->active = true;

                    // Allocate transfer
                    esp_err_t txErr = usb_host_transfer_alloc(slot->max_packet_size, 0, &slot->transfer);
                    if (txErr == ESP_OK && slot->transfer) {
                        slot->transfer->device_handle = dev_hdl;
                        slot->transfer->bEndpointAddress = slot->ep_addr;
                        slot->transfer->callback = _transferCallback;
                        slot->transfer->context = slot;
                        slot->transfer->num_bytes = slot->max_packet_size;

                        esp_err_t subErr = usb_host_transfer_submit(slot->transfer);
                        if (subErr == ESP_OK) {
                            ESP_LOGI(TAG, "Subscribed to Endpoint 0x%02X (Iface %d, MaxPacket %d, Interval %dms)",
                                     slot->ep_addr, slot->iface_num, (int)slot->max_packet_size, (int)slot->ep_interval);
                        } else {
                            ESP_LOGE(TAG, "Failed to submit initial transfer for EP 0x%02X: 0x%x", slot->ep_addr, subErr);
                            usb_host_transfer_free(slot->transfer);
                            slot->transfer = NULL;
                            slot->active = false;
                        }
                    } else {
                        ESP_LOGE(TAG, "Failed to allocate transfer for EP 0x%02X: 0x%x", slot->ep_addr, txErr);
                        slot->active = false;
                    }
                }
            }
        }

        totalLength -= bLength;
        p += bLength;
    }
}

void EspUsbHost::_transferCallback(usb_transfer_t *transfer) {
    if (!transfer) return;
    InterfaceEndpoint *ep = (InterfaceEndpoint *)transfer->context;
    if (!ep || !ep->active) return;

    if (transfer->status == USB_TRANSFER_STATUS_COMPLETED) {
        if (transfer->actual_num_bytes > 0 && transfer->data_buffer) {
            usbHost._processReport(ep, transfer->data_buffer, transfer->actual_num_bytes);
        }

        // Re-submit transfer for next report
        if (ep->active && ep->dev_hdl) {
            transfer->num_bytes = ep->max_packet_size;
            esp_err_t err = usb_host_transfer_submit(transfer);
            if (err != ESP_OK) {
                ESP_LOGD(TAG, "transfer re-submit err: 0x%x", err);
            }
        }
    } else if (transfer->status == USB_TRANSFER_STATUS_STALL) {
        ESP_LOGW(TAG, "Endpoint 0x%02X stalled, clearing...", ep->ep_addr);
        usb_host_endpoint_clear(ep->dev_hdl, ep->ep_addr);
        if (ep->active) {
            usb_host_transfer_submit(transfer);
        }
    } else {
        // Normal during disconnect or cancellation
        ESP_LOGD(TAG, "Transfer status: %d", transfer->status);
    }
}

void EspUsbHost::_processReport(InterfaceEndpoint *ep, const uint8_t *data, size_t len) {
    if (!data || len == 0) return;

    // Dispatch based on endpoint type or payload structure
    if (ep->type == EP_TYPE_KEYBOARD || (len >= 8 && ep->type == EP_TYPE_UNKNOWN)) {
        _processKeyboardReport(ep, data, len);
    } else if (ep->type == EP_TYPE_MOUSE || ((len >= 3 && len <= 8) && ep->type == EP_TYPE_UNKNOWN)) {
        _processMouseReport(ep, data, len);
    } else if (ep->type == EP_TYPE_GAMEPAD) {
        _processGamepadReport(ep, data, len);
    } else {
        // Fallback auto-detection
        if (len >= 8) {
            _processKeyboardReport(ep, data, len);
        } else if (len >= 3 && len <= 8) {
            _processMouseReport(ep, data, len);
        }
    }
}

void EspUsbHost::_processKeyboardReport(InterfaceEndpoint *ep, const uint8_t *data, size_t len) {
    if (len < 8) return;

    uint8_t modifiers = data[0];
    const uint8_t *currKeys = &data[2];

    // 1. Detect newly pressed keys (Key Down)
    for (int i = 0; i < 6; i++) {
        uint8_t k = currKeys[i];
        if (k != 0) {
            bool isNew = true;
            for (int j = 0; j < 6; j++) {
                if (ep->prevKeys[j] == k) {
                    isNew = false;
                    break;
                }
            }
            if (isNew && _keyboardCb) {
                EspUsbHostKeyboardEvent ev;
                ev.address = ep->address;
                ev.interfaceNumber = ep->iface_num;
                ev.pressed = true;
                ev.released = false;
                ev.keycode = k;
                ev.modifiers = modifiers;
                ev.ascii = (uint8_t)hidCodeToAscii(k, modifiers);
                _keyboardCb(ev);
            }
        }
    }

    // 2. Detect released keys (Key Up)
    for (int i = 0; i < 6; i++) {
        uint8_t pk = ep->prevKeys[i];
        if (pk != 0) {
            bool stillPressed = false;
            for (int j = 0; j < 6; j++) {
                if (currKeys[j] == pk) {
                    stillPressed = true;
                    break;
                }
            }
            if (!stillPressed && _keyboardCb) {
                EspUsbHostKeyboardEvent ev;
                ev.address = ep->address;
                ev.interfaceNumber = ep->iface_num;
                ev.pressed = false;
                ev.released = true;
                ev.keycode = pk;
                ev.modifiers = modifiers;
                ev.ascii = (uint8_t)hidCodeToAscii(pk, modifiers);
                _keyboardCb(ev);
            }
        }
    }

    // 3. Modifier key transitions (Shift, Ctrl, Alt, GUI)
    if (modifiers != ep->prevModifiers && _keyboardCb) {
        uint8_t diff = modifiers ^ ep->prevModifiers;
        const uint8_t modHidCodes[8] = {0xE0, 0xE1, 0xE2, 0xE3, 0xE4, 0xE5, 0xE6, 0xE7};
        for (int b = 0; b < 8; b++) {
            if (diff & (1 << b)) {
                bool isPress = (modifiers & (1 << b));
                EspUsbHostKeyboardEvent ev;
                ev.address = ep->address;
                ev.interfaceNumber = ep->iface_num;
                ev.pressed = isPress;
                ev.released = !isPress;
                ev.keycode = modHidCodes[b];
                ev.modifiers = modifiers;
                ev.ascii = 0;
                _keyboardCb(ev);
            }
        }
    }

    memcpy(ep->prevKeys, currKeys, 6);
    ep->prevModifiers = modifiers;
}

void EspUsbHost::_processMouseReport(InterfaceEndpoint *ep, const uint8_t *data, size_t len) {
    if (len < 3) return;

    // Report ID tespiti: USB HID spesifikasyonunda Report ID 0x00 asla kullanılamaz (reserved).
    // data[0] == 0x00 ise bu paket kesinlikle Report ID öneki taşımaz (standart 3-5 bayt boot/HID).
    // data[0] 1..15 arasında ve data[1] geçerli buton maskesi bitlerine sahipse (üst bitler 0),
    // bu endpoint kesinlikle Report ID önekli çalışmaktadır.
    if (ep->hasReportId == -1) {
        if (data[0] == 0x00) {
            ep->hasReportId = 0;
        } else if (len >= 4 && data[0] <= 0x0F && (data[1] & 0xE0) == 0) {
            ep->hasReportId = 1;
        }
    }

    size_t offset = (ep->hasReportId == 1) ? 1 : 0;
    // Otomatik tespit henüz tamamlanmadıysa (örn. ilk pakette sol tuşa basılı tutularak takıldıysa)
    if (ep->hasReportId == -1 && len > 3 && (data[0] == 0x01 || data[0] == 0x02)) {
        offset = 1;
    }

    uint8_t buttons = data[offset] & 0x1F;
    int16_t dx = (int8_t)data[offset + 1];
    int16_t dy = (int8_t)data[offset + 2];
    int16_t wheel = 0;
    int16_t pan = 0;

    if (len > offset + 3) {
        wheel = (int8_t)data[offset + 3];
    }
    if (len > offset + 4) {
        pan = (int8_t)data[offset + 4];
    }

    // Tekerlek mantık filtresi: Fiziksel tekerlek adımları -7 ile +7 arasındadır.
    // Koordinat sızıntısı veya aşırı sıçramalar filtrelenir.
    if (wheel < -7 || wheel > 7) {
        wheel = 0;
    }
    if (pan < -7 || pan > 7) {
        pan = 0;
    }

    // Çapraz karışma (Crosstalk) koruması:
    // Fare masada aktif hareket ettirilirken (|dx| > 1 veya |dy| > 1), koordinat baytlarının
    // veya gürültünün yanlışlıkla tekerlek kaydırması olarak algılanmasını önle.
    if ((abs(dx) > 1 || abs(dy) > 1) && wheel != 0) {
        wheel = 0;
    }

    if (_mouseCb) {
        EspUsbHostMouseEvent ev;
        ev.address = ep->address;
        ev.interfaceNumber = ep->iface_num;
        ev.x = dx;
        ev.y = dy;
        ev.wheel = wheel;
        ev.pan = pan;
        ev.buttons = buttons;
        ev.previousButtons = ep->prevMouseButtons;
        ev.moved = (dx != 0 || dy != 0 || wheel != 0 || pan != 0);
        ev.buttonsChanged = (buttons != ep->prevMouseButtons);
        _mouseCb(ev);
    }

    ep->prevMouseButtons = buttons;
}

void EspUsbHost::_processGamepadReport(InterfaceEndpoint *ep, const uint8_t *data, size_t len) {
    if (len < 4) return;

    size_t offset = 0;
    if (data[0] == 0x01 || data[0] == 0x02) {
        offset = 1; // Skip report ID
    }

    EspUsbHostGamepadEvent ev;
    ev.address = ep->address;
    ev.interfaceNumber = ep->iface_num;

    // Standard Gamepad Report decoding (Generic HID):
    // Byte 0: X (-128..127 or 0..255)
    // Byte 1: Y (-128..127 or 0..255)
    // Byte 2: Z / Rx
    // Byte 3: Rz / Ry
    int rawX = (int)data[offset];
    int rawY = (int)data[offset + 1];
    ev.leftX = (int16_t)(rawX - 128);
    ev.leftY = (int16_t)(rawY - 128);

    if (len > offset + 2) {
        ev.rightX = (int16_t)((int)data[offset + 2] - 128);
    }
    if (len > offset + 3) {
        ev.rightY = (int16_t)((int)data[offset + 3] - 128);
    }

    // Byte 4: Hat Switch (lower 4 bits) + buttons (upper 4 bits)
    if (len > offset + 4) {
        uint8_t hatAndBtns = data[offset + 4];
        uint8_t hat = hatAndBtns & 0x0F;
        ev.hat = hat;

        switch (hat) {
            case 0: ev.hatX =  0; ev.hatY = -1; ev.dpadUp    = true; break;
            case 1: ev.hatX =  1; ev.hatY = -1; ev.dpadUp    = true; ev.dpadRight = true; break;
            case 2: ev.hatX =  1; ev.hatY =  0; ev.dpadRight = true; break;
            case 3: ev.hatX =  1; ev.hatY =  1; ev.dpadDown  = true; ev.dpadRight = true; break;
            case 4: ev.hatX =  0; ev.hatY =  1; ev.dpadDown  = true; break;
            case 5: ev.hatX = -1; ev.hatY =  1; ev.dpadDown  = true; ev.dpadLeft  = true; break;
            case 6: ev.hatX = -1; ev.hatY =  0; ev.dpadLeft  = true; break;
            case 7: ev.hatX = -1; ev.hatY = -1; ev.dpadUp    = true; ev.dpadLeft  = true; break;
            default: ev.hatX = 0; ev.hatY =  0; break; // Released
        }

        uint32_t btns = (hatAndBtns >> 4);
        if (len > offset + 5) btns |= ((uint32_t)data[offset + 5] << 4);
        if (len > offset + 6) btns |= ((uint32_t)data[offset + 6] << 12);
        if (len > offset + 7) btns |= ((uint32_t)data[offset + 7] << 20);

        ev.buttons = btns;
        ev.buttonA      = (btns & 0x01);
        ev.buttonB      = (btns & 0x02);
        ev.buttonX      = (btns & 0x04);
        ev.buttonY      = (btns & 0x08);
        ev.buttonL1     = (btns & 0x10);
        ev.buttonR1     = (btns & 0x20);
        ev.buttonL2     = (btns & 0x40);
        ev.buttonR2     = (btns & 0x80);
        ev.buttonSelect = (btns & 0x100);
        ev.buttonStart  = (btns & 0x200);
    }

    if (_gamepadCb) {
        _gamepadCb(ev);
    }
}
