/**
 * @file OledDisplayPlugin.cpp
 * @brief Implementation of OLED Display status dashboard and DTN message receiver.
 *
 * @author Alberto Soncini <alberto.soncini3@studio.unibo.it>
 * @author Supervisor: Carlo Caini <carlo.caini@unibo.it>
 * @copyright Copyright (c) 2026 Alma Mater Studiorum, University of Bologna.
 */

#include "muon/plugins/OledDisplayPlugin.h"
#include <muon/bpa/MuonEvents.h>
#include <muon/bpa/StorageStream.h>
#include <muon/bpa/CBORSerializer.h>
#include <muon/bpa/BundleAgent.h>
#include <cstdio>
#include <cstring>

#if defined(ESP_PLATFORM)
#include <driver/spi_master.h>
#include <driver/gpio.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#endif

namespace muon {
namespace plugins {

namespace {

void sanitizePrintableString(char* str) {
    if (!str) {
        return;
    }
    size_t msgLen = strlen(str);
    for (size_t i = 0; i < msgLen; i++) {
        if (str[i] == '\r' || str[i] == '\n') {
            str[i] = ' ';
        } else if (static_cast<uint8_t>(str[i]) < 32 || static_cast<uint8_t>(str[i]) > 126) {
            str[i] = '.';
        }
    }
    while (msgLen > 0 && str[msgLen - 1] == ' ') {
        str[--msgLen] = '\0';
    }
}

bool extractJsonStringField(const char* json, const char* key, char* out, size_t outSize) {
    if (!json || !key || !out || outSize == 0) {
        return false;
    }
    char pattern[24];
    snprintf(pattern, sizeof(pattern), "\"%s\"", key);
    const char* p = strstr(json, pattern);
    if (!p) {
        return false;
    }
    p += strlen(pattern);
    while (*p == ' ' || *p == '\t' || *p == ':') {
        if (*p == ':') {
            p++;
            break;
        }
        p++;
    }
    while (*p == ' ' || *p == '\t') {
        p++;
    }
    if (*p != '"') {
        return false;
    }
    p++;
    size_t idx = 0;
    while (*p != '\0' && *p != '"' && idx + 1 < outSize) {
        if (*p == '\\' && *(p + 1) != '\0') {
            p++;
        }
        out[idx++] = *p++;
    }
    out[idx] = '\0';
    return idx > 0;
}

} // namespace

OledDisplayPlugin::OledDisplayPlugin(IOledRenderer* renderer, 
                                     ggg::hal::IStorage* storage, 
                                     uint8_t appServiceId,
                                     uint8_t refreshRateHz,
                                     muon::bpa::ITimeProvider* timeProvider,
                                     muon::bpa::BundleAgent* bpa)
    : _renderer(renderer),
      _storage(storage),
      _appServiceId(appServiceId),
      _minRefreshIntervalMs((refreshRateHz > 0) ? (1000 / refreshRateHz) : 500),
      _lastDrawTimeMs(0),
      _lastScrollTickMs(0),
      _isDirty(true),
      _isInitialized(false),
      _hasHardwareError(false),
      _timeProvider(timeProvider),
      _bpa(bpa)
{
    memset(&_data, 0, sizeof(_data));
    snprintf(_data.roleStr, sizeof(_data.roleStr), "muON Node");
    snprintf(_data.statusStr, sizeof(_data.statusStr), "BOOT");
    snprintf(_data.lastMessage, sizeof(_data.lastMessage), "No messages");
    snprintf(_data.rtcStr, sizeof(_data.rtcStr), "RTC:--");
    _data.isRtcAuthoritative = false;
    _data.scrollOffset = 0;
    _data.lastRssi = 0;
    _data.lastSnr = 0;
    _data.uptimeSec = 0;
    _data.heartbeatChar = '|';
    _data.isHostConnected = false;
    _data.loraToaBudgetMs = 36000;
    _data.loraToaMaxMs = 36000;
    snprintf(_data.lastSender, sizeof(_data.lastSender), "IPNSIG");
    snprintf(_data.lastActionStr, sizeof(_data.lastActionStr), "Waiting traffic");
}

bool OledDisplayPlugin::begin() {
    if (_renderer == nullptr) {
        return false;
    }

    if (!_renderer->begin()) {
        return false;
    }

    _isInitialized = true;
    updateStorageCount();
    forceRedraw();

    return ggg::system::SystemBus::getInstance().subscribe(this);
}

void OledDisplayPlugin::end() {
    if (_isInitialized) {
        ggg::system::SystemBus::getInstance().unsubscribe(this);
        _isInitialized = false;
    }
}

void OledDisplayPlugin::setRoleString(const char* role) {
    if (role != nullptr) {
        strncpy(_data.roleStr, role, sizeof(_data.roleStr) - 1);
        _data.roleStr[sizeof(_data.roleStr) - 1] = '\0';
        _isDirty = true;
    }
}

void OledDisplayPlugin::updateRfTelemetry(int16_t rssi, int8_t snr) {
    _data.lastRssi = rssi;
    _data.lastSnr = snr;
    _isDirty = true;
}

void OledDisplayPlugin::setHostConnected(bool connected) {
    if (_data.isHostConnected != connected) {
        _data.isHostConnected = connected;
        _isDirty = true;
    }
}

void OledDisplayPlugin::updateStorageCount() {
    if (_storage != nullptr) {
        _data.storageCount = static_cast<uint16_t>(_storage->getCommittedCount());
    }
}

void OledDisplayPlugin::forceRedraw() {
    if (_renderer != nullptr) {
        updateStorageCount();
        _renderer->draw(_data);
        _isDirty = false;
    }
}

void OledDisplayPlugin::tick() {
#if defined(ARDUINO) && !defined(TARGET_NATIVE) && !defined(GGG_TARGET_NATIVE)
    tick(millis());
#else
    static uint32_t s_hostMillis = 0;
    s_hostMillis += 100;
    tick(s_hostMillis);
#endif
}

void OledDisplayPlugin::tick(uint32_t nowMs) {
    if (!_isInitialized) {
        return;
    }

    // Update uptime
    uint32_t currentUptime = nowMs / 1000;
    if (currentUptime != _data.uptimeSec) {
        _data.uptimeSec = currentUptime;
        _isDirty = true;
    }

    // 4-phase spinner rotating every 250ms: |, /, -, backslash
    static const char spinnerChars[] = { '|', '/', '-', '\\' };
    char currentSpinner = spinnerChars[(nowMs / 250) % 4];
    if (currentSpinner != _data.heartbeatChar) {
        _data.heartbeatChar = currentSpinner;
        _isDirty = true;
    }

    // Query Real-Time Clock from time provider
    if (_timeProvider != nullptr) {
        uint32_t dtnTime = _timeProvider->getDtnTimestamp();
        bool isAuth = _timeProvider->isAuthoritative() || (dtnTime >= 1000000UL);
        if (isAuth) {
            uint32_t daySec = dtnTime % 86400;
            uint32_t hh = daySec / 3600;
            uint32_t mm = (daySec % 3600) / 60;
            uint32_t ss = daySec % 60;
            char tempRtc[12];
            snprintf(tempRtc, sizeof(tempRtc), "%02lu:%02lu:%02lu", (unsigned long)hh, (unsigned long)mm, (unsigned long)ss);
            if (strcmp(_data.rtcStr, tempRtc) != 0 || !_data.isRtcAuthoritative) {
                strncpy(_data.rtcStr, tempRtc, sizeof(_data.rtcStr) - 1);
                _data.rtcStr[sizeof(_data.rtcStr) - 1] = '\0';
                _data.isRtcAuthoritative = true;
                _isDirty = true;
            }
        } else {
            if (_data.isRtcAuthoritative || strcmp(_data.rtcStr, "RTC:--") != 0) {
                strncpy(_data.rtcStr, "RTC:--", sizeof(_data.rtcStr) - 1);
                _data.rtcStr[sizeof(_data.rtcStr) - 1] = '\0';
                _data.isRtcAuthoritative = false;
                _isDirty = true;
            }
        }
    }

    // Marquee horizontal scroll for payload message
    size_t msgLen = strlen(_data.lastMessage);
    uint16_t textPxWidth = static_cast<uint16_t>(msgLen * 6);
    if (textPxWidth > 124) {
        if (nowMs - _lastScrollTickMs >= 80) {
            _lastScrollTickMs = nowMs;
            _data.scrollOffset += 2;
            if (_data.scrollOffset > textPxWidth + 24) {
                _data.scrollOffset = 0;
            }
            _isDirty = true;
        }
    } else {
        if (_data.scrollOffset != 0) {
            _data.scrollOffset = 0;
            _isDirty = true;
        }
    }

    if (!_isDirty) {
        return;
    }

    if (nowMs - _lastDrawTimeMs >= _minRefreshIntervalMs) {
        _lastDrawTimeMs = nowMs;
        forceRedraw();
    }
}

void OledDisplayPlugin::onEvent(const ggg::system::SystemEvent& event) {
    switch (event.type) {
        case ggg::system::GGG_EVT_STARTUP:
            if (!_hasHardwareError) {
                snprintf(_data.statusStr, sizeof(_data.statusStr), "IDLE");
                snprintf(_data.lastActionStr, sizeof(_data.lastActionStr), "System Ready");
            }
            updateStorageCount();
            _isDirty = true;
            break;

        case muon::events::MUON_EVT_TX_SUCCESS:
            _data.txSuccessCount++;
            snprintf(_data.statusStr, sizeof(_data.statusStr), "TX OK");
            snprintf(_data.lastActionStr, sizeof(_data.lastActionStr), "TX OK H:%u", (unsigned int)event.payload.u32[0]);
            updateStorageCount();
            _isDirty = true;
            break;

        case muon::events::MUON_EVT_TX_FAILURE:
            _data.txFailureCount++;
            snprintf(_data.statusStr, sizeof(_data.statusStr), "TX ERR");
            snprintf(_data.lastActionStr, sizeof(_data.lastActionStr), "TX ERR H:%u", (unsigned int)event.payload.u32[0]);
            updateStorageCount();
            _isDirty = true;
            break;

        case muon::events::MUON_EVT_RX_READY:
            _data.rxReadyCount++;
            snprintf(_data.statusStr, sizeof(_data.statusStr), "RX OK");
            snprintf(_data.lastActionStr, sizeof(_data.lastActionStr), "RX H:%u", (unsigned int)event.payload.u32[0]);
            updateStorageCount();
            _isDirty = true;
            break;

        case muon::events::MUON_EVT_ROUTE_REQ:
            snprintf(_data.statusStr, sizeof(_data.statusStr), "ROUTING");
            snprintf(_data.lastActionStr, sizeof(_data.lastActionStr), "FWD H:%u", (unsigned int)event.payload.u32[0]);
            updateStorageCount();
            _isDirty = true;
            break;

        case muon::events::MUON_EVT_BUNDLE_EXPIRED:
            snprintf(_data.statusStr, sizeof(_data.statusStr), "EXPIRED");
            snprintf(_data.lastActionStr, sizeof(_data.lastActionStr), "EXP H:%u", (unsigned int)event.payload.u32[0]);
            updateStorageCount();
            _isDirty = true;
            break;

        case muon::events::MUON_EVT_BUNDLE_DELIVERED: {
            // payload.u32[0] = StorageHandle_t
            // payload.u32[1] = destService (Service Number)
            uint32_t service = event.payload.u32[1];
            snprintf(_data.lastActionStr, sizeof(_data.lastActionStr), "DLV S:%u H:%u", (unsigned int)service, (unsigned int)event.payload.u32[0]);
            if (service == _appServiceId && _storage != nullptr) {
                ggg::hal::StorageHandle_t handle = static_cast<ggg::hal::StorageHandle_t>(event.payload.u32[0]);
                if (handle != GGG_INVALID_HANDLE) {
                    bool decoded = false;
                    char rawBuf[160] = {0};
                    muon::bpa::StorageInputStream inStream(*_storage, handle);
                    muon::bpa::BundleHeader header;
                    size_t payloadLength = 0;

                    if (muon::bpa::CBORSerializer::deserializeBundleHeader(inStream, header, payloadLength)) {
                        size_t toRead = (payloadLength < sizeof(rawBuf) - 1) ? payloadLength : (sizeof(rawBuf) - 1);
                        size_t bytesRead = inStream.readBytes(reinterpret_cast<uint8_t*>(rawBuf), toRead);
                        rawBuf[bytesRead] = '\0';
                        decoded = true;
                    }

                    if (!decoded) {
                        // Fallback for raw data in storage
                        size_t sz = _storage->getSize(handle);
                        if (sz > 0) {
                            size_t toRead = (sz < sizeof(rawBuf) - 1) ? sz : (sizeof(rawBuf) - 1);
                            _storage->readData(handle, 0, reinterpret_cast<uint8_t*>(rawBuf), toRead);
                            rawBuf[toRead] = '\0';
                            decoded = true;
                        }
                    }

                    if (decoded) {
                        // Check for compact JSON {"t":"msg","u":"<nick>","m":"<text>"}
                        char parsedSender[20] = {0};
                        char parsedMsg[96] = {0};
                        if (rawBuf[0] == '{' &&
                            extractJsonStringField(rawBuf, "t", parsedSender, sizeof(parsedSender)) &&
                            strcmp(parsedSender, "msg") == 0 &&
                            extractJsonStringField(rawBuf, "m", parsedMsg, sizeof(parsedMsg)))
                        {
                            if (extractJsonStringField(rawBuf, "u", parsedSender, sizeof(parsedSender))) {
                                sanitizePrintableString(parsedSender);
                                snprintf(_data.lastSender, sizeof(_data.lastSender), "%s", parsedSender);
                            } else {
                                snprintf(_data.lastSender, sizeof(_data.lastSender), "Web");
                            }
                            sanitizePrintableString(parsedMsg);
                            snprintf(_data.lastMessage, sizeof(_data.lastMessage), "%s", parsedMsg);
                        } else if (strncmp(rawBuf, "OLED:", 5) == 0) {
                            snprintf(_data.lastSender, sizeof(_data.lastSender), "CMD");
                            strncpy(_data.lastMessage, rawBuf + 5, sizeof(_data.lastMessage) - 1);
                            _data.lastMessage[sizeof(_data.lastMessage) - 1] = '\0';
                            sanitizePrintableString(_data.lastMessage);
                        } else {
                            strncpy(_data.lastMessage, rawBuf, sizeof(_data.lastMessage) - 1);
                            _data.lastMessage[sizeof(_data.lastMessage) - 1] = '\0';
                            sanitizePrintableString(_data.lastMessage);
                        }
                        _data.hasNewMessage = true;
                        _data.scrollOffset = 0;
                        snprintf(_data.statusStr, sizeof(_data.statusStr), "MSG RCVD");
                        _isDirty = true;
                    }

                    if (_bpa != nullptr) {
                        _bpa->consumeDeliveredBundle(handle);
                    }
                    updateStorageCount();
                }
            }
            break;
        }

        case ggg::system::GGG_EVT_HARDWARE_FAULT:
            snprintf(_data.statusStr, sizeof(_data.statusStr), "FAULT!");
            snprintf(_data.lastActionStr, sizeof(_data.lastActionStr), "HW Fault code:%u", (unsigned int)event.payload.u32[0]);
            _hasHardwareError = true;
            _isDirty = true;
            break;

        case muon::events::MUON_EVT_RF_TELEMETRY: {
            int16_t rssi = 0;
            memcpy(&rssi, &event.payload.bytes[4], sizeof(int16_t));
            int8_t snr = static_cast<int8_t>(event.payload.bytes[6]);
            updateRfTelemetry(rssi, snr);
            break;
        }

        case muon::events::MUON_EVT_HOST_STATE: {
            bool connected = (event.payload.u32[1] != 0);
            setHostConnected(connected);
            break;
        }

        default:
            break;
    }
}

#if defined(ESP_PLATFORM) || defined(TARGET_NATIVE) || defined(GGG_TARGET_NATIVE) || defined(CONFIG_MUON_OLED_DRIVER_SSD1331_SPI)

namespace {

// Compact 5x7 ASCII font (0x20..0x5F mapped uppercase/digits/punct; lowercase folded to uppercase to save Flash/RAM)
static const uint8_t s_font5x7[64][5] = {
    {0x00,0x00,0x00,0x00,0x00}, // ' '
    {0x00,0x00,0x5F,0x00,0x00}, // '!'
    {0x00,0x07,0x00,0x07,0x00}, // '"'
    {0x14,0x7F,0x14,0x7F,0x14}, // '#'
    {0x24,0x2A,0x7F,0x2A,0x12}, // '$'
    {0x23,0x13,0x08,0x64,0x62}, // '%'
    {0x36,0x49,0x55,0x22,0x50}, // '&'
    {0x00,0x05,0x03,0x00,0x00}, // '''
    {0x00,0x1C,0x22,0x41,0x00}, // '('
    {0x00,0x41,0x22,0x1C,0x00}, // ')'
    {0x14,0x08,0x3E,0x08,0x14}, // '*'
    {0x08,0x08,0x3E,0x08,0x08}, // '+'
    {0x00,0x50,0x30,0x00,0x00}, // ','
    {0x08,0x08,0x08,0x08,0x08}, // '-'
    {0x00,0x60,0x60,0x00,0x00}, // '.'
    {0x20,0x10,0x08,0x04,0x02}, // '/'
    {0x3E,0x51,0x49,0x45,0x3E}, // '0'
    {0x00,0x42,0x7F,0x40,0x00}, // '1'
    {0x42,0x61,0x51,0x49,0x46}, // '2'
    {0x21,0x41,0x45,0x4B,0x31}, // '3'
    {0x18,0x14,0x12,0x7F,0x10}, // '4'
    {0x27,0x45,0x45,0x45,0x39}, // '5'
    {0x3C,0x4A,0x49,0x49,0x30}, // '6'
    {0x01,0x71,0x09,0x05,0x03}, // '7'
    {0x36,0x49,0x49,0x49,0x36}, // '8'
    {0x06,0x49,0x49,0x29,0x1E}, // '9'
    {0x00,0x36,0x36,0x00,0x00}, // ':'
    {0x00,0x56,0x36,0x00,0x00}, // ';'
    {0x08,0x14,0x22,0x41,0x00}, // '<'
    {0x14,0x14,0x14,0x14,0x14}, // '='
    {0x00,0x41,0x22,0x14,0x08}, // '>'
    {0x02,0x01,0x51,0x09,0x06}, // '?'
    {0x32,0x49,0x79,0x41,0x3E}, // '@'
    {0x7E,0x11,0x11,0x11,0x7E}, // 'A'
    {0x7F,0x49,0x49,0x49,0x36}, // 'B'
    {0x3E,0x41,0x41,0x41,0x22}, // 'C'
    {0x7F,0x41,0x41,0x22,0x1C}, // 'D'
    {0x7F,0x49,0x49,0x49,0x41}, // 'E'
    {0x7F,0x09,0x09,0x09,0x01}, // 'F'
    {0x3E,0x41,0x49,0x49,0x7A}, // 'G'
    {0x7F,0x08,0x08,0x08,0x7F}, // 'H'
    {0x00,0x41,0x7F,0x41,0x00}, // 'I'
    {0x20,0x40,0x41,0x3F,0x01}, // 'J'
    {0x7F,0x08,0x14,0x22,0x41}, // 'K'
    {0x7F,0x40,0x40,0x40,0x40}, // 'L'
    {0x7F,0x02,0x0C,0x02,0x7F}, // 'M'
    {0x7F,0x04,0x08,0x10,0x7F}, // 'N'
    {0x3E,0x41,0x41,0x41,0x3E}, // 'O'
    {0x7F,0x09,0x09,0x09,0x06}, // 'P'
    {0x3E,0x41,0x51,0x21,0x5E}, // 'Q'
    {0x7F,0x09,0x19,0x29,0x46}, // 'R'
    {0x46,0x49,0x49,0x49,0x31}, // 'S'
    {0x01,0x01,0x7F,0x01,0x01}, // 'T'
    {0x3F,0x40,0x40,0x40,0x3F}, // 'U'
    {0x1F,0x20,0x40,0x20,0x1F}, // 'V'
    {0x3F,0x40,0x38,0x40,0x3F}, // 'W'
    {0x63,0x14,0x08,0x14,0x63}, // 'X'
    {0x07,0x08,0x70,0x08,0x07}, // 'Y'
    {0x61,0x51,0x49,0x45,0x43}, // 'Z'
    {0x00,0x7F,0x41,0x41,0x00}, // '['
    {0x02,0x04,0x08,0x10,0x20}, // '\'
    {0x00,0x41,0x41,0x7F,0x00}, // ']'
    {0x04,0x02,0x01,0x02,0x04}, // '^'
    {0x40,0x40,0x40,0x40,0x40}  // '_'
};

constexpr uint16_t RGB565_BE(uint8_t r, uint8_t g, uint8_t b) {
    // Store in big-endian byte order directly so raw byte writes feed SSD1331 GRAM cleanly
    uint16_t native = static_cast<uint16_t>(((r & 0xF8U) << 8) | ((g & 0xFCU) << 3) | (b >> 3));
    return static_cast<uint16_t>((native >> 8) | ((native & 0xFFU) << 8));
}

} // namespace

#if defined(ESP_PLATFORM)
EspIdfSsd1331Transport::EspIdfSsd1331Transport(int hostId, int pinMosi, int pinSclk, int pinCs, int pinDc, int pinRst, uint32_t clockHz)
    : _hostId(hostId),
      _pinMosi(pinMosi),
      _pinSclk(pinSclk),
      _pinCs(pinCs),
      _pinDc(pinDc),
      _pinRst(pinRst),
      _clockHz(clockHz),
      _spiHandle(nullptr),
      _initialized(false) {}

bool EspIdfSsd1331Transport::begin() {
    if (_initialized) {
        return true;
    }
    gpio_config_t io = {};
    io.mode = GPIO_MODE_OUTPUT;
    io.pin_bit_mask = (1ULL << _pinDc) | ((_pinRst >= 0) ? (1ULL << _pinRst) : 0ULL);
    gpio_config(&io);

    spi_device_interface_config_t devcfg = {};
    devcfg.clock_speed_hz = static_cast<int>(_clockHz);
    devcfg.mode = 0;
    devcfg.spics_io_num = _pinCs;
    devcfg.queue_size = 4;

    spi_device_handle_t handle = nullptr;
    esp_err_t err = spi_bus_add_device(static_cast<spi_host_device_t>(_hostId), &devcfg, &handle);
    if (err != ESP_OK) {
        return false;
    }
    _spiHandle = handle;
    _initialized = true;
    return true;
}

void EspIdfSsd1331Transport::setReset(bool high) {
    if (_pinRst >= 0) {
        gpio_set_level(static_cast<gpio_num_t>(_pinRst), high ? 1 : 0);
    }
}

void EspIdfSsd1331Transport::writeCommand(uint8_t cmd) {
    if (!_initialized || !_spiHandle) return;
    gpio_set_level(static_cast<gpio_num_t>(_pinDc), 0);
    spi_transaction_t t = {};
    t.length = 8;
    t.tx_buffer = &cmd;
    spi_device_polling_transmit(static_cast<spi_device_handle_t>(_spiHandle), &t);
}

void EspIdfSsd1331Transport::writeCommandSeq(const uint8_t* cmds, size_t len) {
    if (!_initialized || !_spiHandle || !cmds || len == 0) return;
    gpio_set_level(static_cast<gpio_num_t>(_pinDc), 0);
    spi_transaction_t t = {};
    t.length = len * 8;
    t.tx_buffer = cmds;
    spi_device_polling_transmit(static_cast<spi_device_handle_t>(_spiHandle), &t);
}

void EspIdfSsd1331Transport::writeData(const uint8_t* data, size_t len) {
    if (!_initialized || !_spiHandle || !data || len == 0) return;
    gpio_set_level(static_cast<gpio_num_t>(_pinDc), 1);
    size_t offset = 0;
    while (offset < len) {
        size_t chunk = len - offset;
        if (chunk > 2048) chunk = 2048;
        spi_transaction_t t = {};
        t.length = chunk * 8;
        t.tx_buffer = data + offset;
        spi_device_polling_transmit(static_cast<spi_device_handle_t>(_spiHandle), &t);
        offset += chunk;
    }
}

void EspIdfSsd1331Transport::delayMs(uint32_t ms) {
    vTaskDelay(pdMS_TO_TICKS(ms));
}
#endif

Ssd1331SpiRenderer::Ssd1331SpiRenderer(ISsd1331Transport* transport, ggg::plugins::ISpiBusLock* spiLock)
    : _transport(transport),
      _spiLock(spiLock),
      _drawCount(0),
      _initialized(false)
{
    memset(_fb, 0, sizeof(_fb));
}

bool Ssd1331SpiRenderer::begin() {
    if (_transport == nullptr) {
        return false;
    }
    ggg::plugins::SpiBusGuard guard(_spiLock);
    if (!_transport->begin()) {
        return false;
    }
    _transport->setReset(false);
    _transport->delayMs(10);
    _transport->setReset(true);
    _transport->delayMs(10);

    static const uint8_t initSeq[] = {
        0xAE,       // Display OFF
        0xA0, 0x72, // Remap & 65k color RGB
        0xA1, 0x00, // Start line 0
        0xA2, 0x00, // Display offset 0
        0xA4,       // Normal display
        0xA8, 0x3F, // Multiplex ratio 64
        0xAD, 0x8E, // External Vcc
        0xB0, 0x0B, // Power save disable
        0xB1, 0x31, // Phase 1/2 period
        0xB3, 0xF0, // Oscillator divide/freq
        0xBB, 0x3A, // Precharge level
        0xBE, 0x3E, // VCOMH
        0x87, 0x06, // Master current
        0x81, 0x91, // Contrast A
        0x82, 0x50, // Contrast B
        0x83, 0x7D, // Contrast C
        0xAF        // Display ON
    };
    _transport->writeCommandSeq(initSeq, sizeof(initSeq));
    _initialized = true;
    return true;
}

void Ssd1331SpiRenderer::fillRect(uint8_t x, uint8_t y, uint8_t w, uint8_t h, uint16_t color) {
    for (uint8_t dy = 0; dy < h; ++dy) {
        uint8_t py = static_cast<uint8_t>(y + dy);
        if (py >= HEIGHT) break;
        for (uint8_t dx = 0; dx < w; ++dx) {
            uint8_t px = static_cast<uint8_t>(x + dx);
            if (px >= WIDTH) break;
            _fb[static_cast<size_t>(py) * WIDTH + px] = color;
        }
    }
}

void Ssd1331SpiRenderer::drawChar(uint8_t x, uint8_t y, char c, uint16_t fg, uint16_t bg) {
    if (c >= 'a' && c <= 'z') {
        c = static_cast<char>(c - ('a' - 'A'));
    }
    uint8_t idx = (static_cast<uint8_t>(c) >= 0x20 && static_cast<uint8_t>(c) <= 0x5F)
                  ? static_cast<uint8_t>(c - 0x20)
                  : 0;
    const uint8_t* glyph = s_font5x7[idx];
    for (uint8_t col = 0; col < 5; ++col) {
        uint8_t px = static_cast<uint8_t>(x + col);
        if (px >= WIDTH) break;
        uint8_t colBits = glyph[col];
        for (uint8_t row = 0; row < 7; ++row) {
            uint8_t py = static_cast<uint8_t>(y + row);
            if (py >= HEIGHT) break;
            bool on = ((colBits >> row) & 0x01U) != 0;
            _fb[static_cast<size_t>(py) * WIDTH + px] = on ? fg : bg;
        }
    }
}

void Ssd1331SpiRenderer::drawString(uint8_t x, uint8_t y, const char* str, uint16_t fg, uint16_t bg, size_t maxChars) {
    if (!str) return;
    size_t i = 0;
    while (str[i] != '\0' && i < maxChars) {
        uint8_t cx = static_cast<uint8_t>(x + i * 6);
        if (cx + 5 > WIDTH) break;
        drawChar(cx, y, str[i], fg, bg);
        i++;
    }
}

uint16_t Ssd1331SpiRenderer::getPixelRgb565(uint8_t x, uint8_t y) const {
    if (x >= WIDTH || y >= HEIGHT) return 0;
    return _fb[static_cast<size_t>(y) * WIDTH + x];
}

void Ssd1331SpiRenderer::flushFramebuffer() {
    if (_transport == nullptr) return;
    ggg::plugins::SpiBusGuard guard(_spiLock);
    static const uint8_t windowCmds[] = {
        0x15, 0x00, WIDTH - 1,
        0x75, 0x00, HEIGHT - 1
    };
    _transport->writeCommandSeq(windowCmds, sizeof(windowCmds));
    _transport->writeData(reinterpret_cast<const uint8_t*>(_fb), sizeof(_fb));
}

void Ssd1331SpiRenderer::draw(const OledDashboardData& data) {
    if (!_initialized) return;

    const uint16_t cBlack  = RGB565_BE(0, 0, 0);
    const uint16_t cNavy   = RGB565_BE(12, 32, 84);
    const uint16_t cWhite  = RGB565_BE(255, 255, 255);
    const uint16_t cCyan   = RGB565_BE(0, 220, 255);
    const uint16_t cGreen  = RGB565_BE(40, 230, 80);
    const uint16_t cYellow = RGB565_BE(255, 200, 0);
    const uint16_t cRed    = RGB565_BE(255, 60, 60);
    const uint16_t cGray   = RGB565_BE(90, 90, 110);

    fillRect(0, 0, WIDTH, HEIGHT, cBlack);

    // Header Bar (y=0..9)
    fillRect(0, 0, WIDTH, 9, cNavy);
    drawString(1, 1, data.roleStr, cWhite, cNavy, 14);
    char hb[2] = { data.heartbeatChar ? data.heartbeatChar : '*', '\0' };
    drawString(90, 1, hb, cCyan, cNavy, 1);

    // Row 1 (y=11): Status + TX/RX
    char row1[32];
    snprintf(row1, sizeof(row1), "%s T%u R%u",
             data.statusStr,
             static_cast<unsigned>(data.txSuccessCount),
             static_cast<unsigned>(data.rxReadyCount));
    drawString(1, 11, row1, cYellow, cBlack, 15);

    // Row 2 (y=20): LoRa ToA bar (0..100%)
    uint32_t maxMs = (data.loraToaMaxMs > 0) ? data.loraToaMaxMs : 36000;
    uint32_t pct = (data.loraToaBudgetMs * 100UL) / maxMs;
    if (pct > 100) pct = 100;
    uint8_t fillW = static_cast<uint8_t>((pct * 60UL) / 100UL);
    uint16_t barColor = (pct > 50) ? cGreen : ((pct > 15) ? cYellow : cRed);
    drawString(1, 20, "TOA", cCyan, cBlack, 3);
    fillRect(22, 20, 60, 6, cGray);
    if (fillW > 0) {
        fillRect(22, 20, fillW, 6, barColor);
    }

    // Row 3 (y=29): Sender tag + RSSI
    char row3[32];
    snprintf(row3, sizeof(row3), "@%-8.8s %d", data.lastSender[0] ? data.lastSender : "DTN", static_cast<int>(data.lastRssi));
    drawString(1, 29, row3, cCyan, cBlack, 15);

    // Rows 4..6 (y=39, 48, 56): Word-wrapped message (up to 45 chars across 3x15)
    const char* msg = data.lastMessage;
    size_t len = strlen(msg);
    drawString(1, 39, msg, cWhite, cBlack, 15);
    if (len > 15) {
        drawString(1, 48, msg + 15, cWhite, cBlack, 15);
    }
    if (len > 30) {
        drawString(1, 56, msg + 30, cWhite, cBlack, 15);
    }

    flushFramebuffer();
    _drawCount++;
}

#endif

} // namespace plugins
} // namespace muon
