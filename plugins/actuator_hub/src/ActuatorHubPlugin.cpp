/**
 * @file ActuatorHubPlugin.cpp
 * @brief Implementation of Service 2 Actuator Command Hub for muON-DTN.
 *
 * @author Alberto Soncini <alberto.soncini3@studio.unibo.it>
 * @author Supervisor: Carlo Caini <carlo.caini@unibo.it>
 * @copyright Copyright (c) 2026 Alma Mater Studiorum, University of Bologna.
 */

#include "muon/plugins/ActuatorHubPlugin.h"
#include <muon/bpa/MuonEvents.h>
#include <muon/bpa/StorageStream.h>
#include <muon/bpa/CBORSerializer.h>
#include <muon/common/Logger.h>
#include <cstdio>
#include <cstring>
#include <cstdlib>

namespace muon {
namespace plugins {

namespace {

bool findJsonString(const char* json, const char* key, char* out, size_t outSize) {
    if (!json || !key || !out || outSize == 0) return false;
    char pat[24];
    snprintf(pat, sizeof(pat), "\"%s\"", key);
    const char* p = strstr(json, pat);
    if (!p) return false;
    p += strlen(pat);
    while (*p == ' ' || *p == '\t' || *p == ':') {
        if (*p == ':') { p++; break; }
        p++;
    }
    while (*p == ' ' || *p == '\t') p++;
    if (*p != '"') return false;
    p++;
    size_t n = 0;
    while (*p != '\0' && *p != '"' && n + 1 < outSize) {
        out[n++] = *p++;
    }
    out[n] = '\0';
    return n > 0;
}

bool findJsonInt(const char* json, const char* key, long& outVal) {
    if (!json || !key) return false;
    char pat[24];
    snprintf(pat, sizeof(pat), "\"%s\"", key);
    const char* p = strstr(json, pat);
    if (!p) return false;
    p += strlen(pat);
    while (*p == ' ' || *p == '\t' || *p == ':') {
        if (*p == ':') { p++; break; }
        p++;
    }
    while (*p == ' ' || *p == '\t') p++;
    if ((*p < '0' || *p > '9') && *p != '-') return false;
    char* endPtr = nullptr;
    outVal = strtol(p, &endPtr, 10);
    return endPtr != p;
}

} // namespace

ActuatorHubPlugin::ActuatorHubPlugin(ggg::hal::IStorage* storage,
                                     muon::bpa::BundleAgent* bpa,
                                     uint32_t appServiceId)
    : _storage(storage),
      _bpa(bpa),
      _appServiceId(appServiceId),
      _initialized(false),
      _gpioCount(0),
      _rgbCount(0),
      _servoCount(0),
      _invalidCount(0)
{}

bool ActuatorHubPlugin::begin() {
    if (_storage == nullptr) {
        return false;
    }
    _initialized = true;
    return ggg::system::SystemBus::getInstance().subscribe(this);
}

void ActuatorHubPlugin::end() {
    if (_initialized) {
        ggg::system::SystemBus::getInstance().unsubscribe(this);
        _initialized = false;
    }
}

void ActuatorHubPlugin::onEvent(const ggg::system::SystemEvent& event) {
    if (!_initialized || _storage == nullptr) {
        return;
    }

    if (event.type != muon::events::MUON_EVT_BUNDLE_DELIVERED) {
        return;
    }

    uint32_t service = event.payload.u32[1];
    if (service != _appServiceId) {
        return;
    }

    ggg::hal::StorageHandle_t handle = static_cast<ggg::hal::StorageHandle_t>(event.payload.u32[0]);
    if (handle == GGG_INVALID_HANDLE) {
        return;
    }

    char payloadBuf[160] = {0};
    bool decoded = false;
    muon::bpa::StorageInputStream inStream(*_storage, handle);
    muon::bpa::BundleHeader header;
    size_t payloadLen = 0;

    if (muon::bpa::CBORSerializer::deserializeBundleHeader(inStream, header, payloadLen)) {
        size_t toRead = (payloadLen < sizeof(payloadBuf) - 1) ? payloadLen : (sizeof(payloadBuf) - 1);
        size_t n = inStream.readBytes(reinterpret_cast<uint8_t*>(payloadBuf), toRead);
        payloadBuf[n] = '\0';
        decoded = true;
    } else {
        size_t sz = _storage->getSize(handle);
        if (sz > 0) {
            size_t toRead = (sz < sizeof(payloadBuf) - 1) ? sz : (sizeof(payloadBuf) - 1);
            size_t n = _storage->readData(handle, 0, reinterpret_cast<uint8_t*>(payloadBuf), toRead);
            payloadBuf[n] = '\0';
            decoded = (n > 0);
        }
    }

    if (decoded) {
        processCommandPayload(payloadBuf, strlen(payloadBuf));
    } else {
        _invalidCount++;
    }

    if (_bpa != nullptr) {
        _bpa->consumeDeliveredBundle(handle);
    }
}

bool ActuatorHubPlugin::processCommandPayload(const char* payload, size_t len) {
    if (!payload || len == 0) {
        _invalidCount++;
        return false;
    }

    // Legacy compatibility: CMD:LED_TOGGLE / LED_ON / LED_OFF
    if (strstr(payload, "CMD:LED_TOGGLE") != nullptr) {
        ggg::system::SystemEvent ev = {};
        ev.type = ggg::system::GGG_EVT_GPIO_LED_CMD;
        ev.source = static_cast<uint8_t>(_appServiceId & 0xFF);
        ev.payload.u32[0] = 0;
        ev.payload.u32[1] = 2; // TOGGLE
        ggg::system::SystemBus::getInstance().publish(ev);
        _gpioCount++;
        return true;
    }
    if (strstr(payload, "CMD:LED_ON") != nullptr) {
        ggg::system::SystemEvent ev = {};
        ev.type = ggg::system::GGG_EVT_GPIO_LED_CMD;
        ev.source = static_cast<uint8_t>(_appServiceId & 0xFF);
        ev.payload.u32[0] = 0;
        ev.payload.u32[1] = 1; // ON
        ggg::system::SystemBus::getInstance().publish(ev);
        _gpioCount++;
        return true;
    }
    if (strstr(payload, "CMD:LED_OFF") != nullptr) {
        ggg::system::SystemEvent ev = {};
        ev.type = ggg::system::GGG_EVT_GPIO_LED_CMD;
        ev.source = static_cast<uint8_t>(_appServiceId & 0xFF);
        ev.payload.u32[0] = 0;
        ev.payload.u32[1] = 0; // OFF
        ggg::system::SystemBus::getInstance().publish(ev);
        _gpioCount++;
        return true;
    }

    char cmdType[16] = {0};
    if (!findJsonString(payload, "t", cmdType, sizeof(cmdType))) {
        _invalidCount++;
        return false;
    }

    if (strcmp(cmdType, "led") == 0) {
        long ch = 0;
        long act = 2;
        findJsonInt(payload, "ch", ch);
        if (!findJsonInt(payload, "a", act)) {
            if (!findJsonInt(payload, "act", act)) {
                char actStr[16] = {0};
                if (findJsonString(payload, "a", actStr, sizeof(actStr)) ||
                    findJsonString(payload, "act", actStr, sizeof(actStr))) {
                    if (strcmp(actStr, "off") == 0) act = 0;
                    else if (strcmp(actStr, "on") == 0) act = 1;
                    else act = 2;
                }
            }
        }
        if (ch < 0) ch = 0;
        if (ch > 7) ch = 7;
        if (act < 0) act = 0;
        if (act > 2) act = 2;

        ggg::system::SystemEvent ev = {};
        ev.type = ggg::system::GGG_EVT_GPIO_LED_CMD;
        ev.source = static_cast<uint8_t>(_appServiceId & 0xFF);
        ev.payload.u32[0] = static_cast<uint32_t>(ch);
        ev.payload.u32[1] = static_cast<uint32_t>(act);
        ggg::system::SystemBus::getInstance().publish(ev);
        _gpioCount++;
        MUON_LOG_STR("[ActuatorHub] LED CH=");
        MUON_LOG_U32(static_cast<uint32_t>(ch));
        MUON_LOG_STR(" ACT=");
        MUON_LOG_U32(static_cast<uint32_t>(act));
        MUON_LOG_LN("");
        return true;
    }

    if (strcmp(cmdType, "rgb") == 0) {
        long r = 0, g = 0, b = 0, m = 0, p = 500;
        findJsonInt(payload, "r", r);
        findJsonInt(payload, "g", g);
        findJsonInt(payload, "b", b);
        findJsonInt(payload, "m", m);
        findJsonInt(payload, "p", p);

        if (r < 0) r = 0;
        if (r > 255) r = 255;
        if (g < 0) g = 0;
        if (g > 255) g = 255;
        if (b < 0) b = 0;
        if (b > 255) b = 255;
        if (m != 1) m = 0;
        if (p < 50) p = 50;

        ggg::system::SystemEvent ev = {};
        ev.type = ggg::system::GGG_EVT_RGB_LED_CMD;
        ev.source = static_cast<uint8_t>(_appServiceId & 0xFF);
        ev.payload.u32[1] = static_cast<uint32_t>(p);
        ev.payload.bytes[0] = static_cast<uint8_t>(r);
        ev.payload.bytes[1] = static_cast<uint8_t>(g);
        ev.payload.bytes[2] = static_cast<uint8_t>(b);
        ev.payload.bytes[3] = static_cast<uint8_t>(m);
        ggg::system::SystemBus::getInstance().publish(ev);
        _rgbCount++;
        MUON_LOG_STR("[ActuatorHub] WS2812B RGB=(");
        MUON_LOG_U32(static_cast<uint32_t>(r));
        MUON_LOG_STR(",");
        MUON_LOG_U32(static_cast<uint32_t>(g));
        MUON_LOG_STR(",");
        MUON_LOG_U32(static_cast<uint32_t>(b));
        MUON_LOG_LN(")");
        return true;
    }

    if (strcmp(cmdType, "srv") == 0) {
        long angle = 90;
        if (!findJsonInt(payload, "a", angle)) {
            if (!findJsonInt(payload, "ang", angle)) {
                findJsonInt(payload, "angle", angle);
            }
        }
        if (angle < 0) angle = 0;
        if (angle > 180) angle = 180;

        ggg::system::SystemEvent ev = {};
        ev.type = ggg::system::GGG_EVT_SERVO_CMD;
        ev.source = static_cast<uint8_t>(_appServiceId & 0xFF);
        ev.payload.u32[0] = 0;
        ev.payload.u32[1] = static_cast<uint32_t>(angle);
        ggg::system::SystemBus::getInstance().publish(ev);
        _servoCount++;
        MUON_LOG_STR("[ActuatorHub] Servo Angle=");
        MUON_LOG_U32(static_cast<uint32_t>(angle));
        MUON_LOG_LN(" deg");
        return true;
    }

    _invalidCount++;
    return false;
}

} // namespace plugins
} // namespace muon
