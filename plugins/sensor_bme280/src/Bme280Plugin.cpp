/**
 * @file Bme280Plugin.cpp
 * @brief Implementation of BME280 Environmental Sensor plugin for muON.
 *
 * @author Alberto Soncini <alberto.soncini3@studio.unibo.it>
 * @author Supervisor: Carlo Caini <carlo.caini@unibo.it>
 * @copyright Copyright (c) 2026 Alma Mater Studiorum, University of Bologna.
 */

#include "muon/plugins/Bme280Plugin.h"
#include "muon/common/Logger.h"
#include <muon/bpa/MuonEvents.h>
#include <muon/bpa/StorageStream.h>
#include <muon/bpa/CBORSerializer.h>
#include <cstdio>
#include <cstring>
#include <cstdlib>

namespace muon {
namespace plugins {

namespace {

bool bmeExtractJsonStr(const char* json, const char* key, char* out, size_t outSize) {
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
    size_t idx = 0;
    while (*p != '\0' && *p != '"' && idx + 1 < outSize) {
        out[idx++] = *p++;
    }
    out[idx] = '\0';
    return idx > 0;
}

bool bmeExtractJsonU32(const char* json, const char* key, uint32_t& outVal) {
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
    if (*p < '0' || *p > '9') return false;
    char* endPtr = nullptr;
    unsigned long v = strtoul(p, &endPtr, 10);
    if (endPtr == p) return false;
    outVal = static_cast<uint32_t>(v);
    return true;
}

} // namespace

Bme280Plugin::Bme280Plugin(IBme280Driver* driver,
                           muon::bpa::BundleAgent* bpa,
                           uint8_t i2cAddress,
                           uint16_t triggerEventId,
                           uint32_t triggerCode,
                           uint32_t destNode,
                           uint32_t destService,
                           uint8_t priority,
                           uint32_t lifetimeSec,
                           const char* payloadTemplate,
                           muon::bpa::ITimeProvider* timeProvider)
    : _driver(driver),
      _bpa(bpa),
      _timeProvider(timeProvider),
      _storage(bpa ? nullptr : nullptr),
      _i2cAddress(i2cAddress),
      _triggerEventId(triggerEventId),
      _triggerCode(triggerCode),
      _destNode(destNode),
      _destService(destService),
      _priority(priority),
      _lifetimeSec(lifetimeSec),
      _controlServiceId(CONFIG_MUON_BME280_CONTROL_SERVICE_ID),
      _mappingCount(0),
      _transmittedCount(0),
      _remoteCaptureCount(0),
      _isInitialized(false),
      _sensorDetected(false)
{
    clearMappings();
    setPayloadTemplate(payloadTemplate);
#if defined(CONFIG_MUON_BME280_DEFAULT_NEXT_HOP)
    uint32_t defaultNextHop = static_cast<uint32_t>(CONFIG_MUON_BME280_DEFAULT_NEXT_HOP);
#else
    uint32_t defaultNextHop = 0;
#endif
    addDestinationMapping(triggerCode, destNode, destService, priority, lifetimeSec, defaultNextHop);
#if defined(CONFIG_MUON_BME280_DEST2_ENABLE)
#if defined(CONFIG_MUON_BME280_DEST2_NEXT_HOP)
    uint32_t dest2NextHop = static_cast<uint32_t>(CONFIG_MUON_BME280_DEST2_NEXT_HOP);
#else
    uint32_t dest2NextHop = 0;
#endif
    addDestinationMapping(CONFIG_MUON_BME280_DEST2_TRIGGER_CODE,
                          CONFIG_MUON_BME280_DEST2_NODE,
                          CONFIG_MUON_BME280_DEST2_SERVICE,
                          priority, lifetimeSec, dest2NextHop);
#endif
}

void Bme280Plugin::clearMappings() {
    for (size_t i = 0; i < MUON_BME280_MAX_MAPPINGS; ++i) {
        _mappings[i].triggerCode = 0;
        _mappings[i].destNode = 0;
        _mappings[i].destService = 0;
        _mappings[i].priority = 1;
        _mappings[i].lifetimeSec = 3600;
        _mappings[i].explicitNextHopNode = 0;
        _mappings[i].active = false;
    }
    _mappingCount = 0;
}

bool Bme280Plugin::addDestinationMapping(uint32_t triggerCode, uint32_t destNode, uint32_t destService, uint8_t priority, uint32_t lifetimeSec, uint32_t explicitNextHopNode) {
    if (_mappingCount >= MUON_BME280_MAX_MAPPINGS) {
        return false;
    }
    for (size_t i = 0; i < _mappingCount; ++i) {
        if (_mappings[i].active && _mappings[i].triggerCode == triggerCode) {
            _mappings[i].destNode = destNode;
            _mappings[i].destService = destService;
            _mappings[i].priority = priority;
            _mappings[i].lifetimeSec = lifetimeSec;
            _mappings[i].explicitNextHopNode = explicitNextHopNode;
            return true;
        }
    }
    _mappings[_mappingCount].triggerCode = triggerCode;
    _mappings[_mappingCount].destNode = destNode;
    _mappings[_mappingCount].destService = destService;
    _mappings[_mappingCount].priority = priority;
    _mappings[_mappingCount].lifetimeSec = lifetimeSec;
    _mappings[_mappingCount].explicitNextHopNode = explicitNextHopNode;
    _mappings[_mappingCount].active = true;
    _mappingCount++;
    return true;
}

void Bme280Plugin::setPayloadTemplate(const char* tpl) {
    if (tpl != nullptr && tpl[0] != '\0') {
        strncpy(_payloadTemplate, tpl, sizeof(_payloadTemplate) - 1);
        _payloadTemplate[sizeof(_payloadTemplate) - 1] = '\0';
    } else {
        strncpy(_payloadTemplate, "{\"ts\":{TS},\"temp\":{T},\"press\":{P},\"humid\":{H},\"loc\":\"muON-DTN Edge\"}", sizeof(_payloadTemplate) - 1);
        _payloadTemplate[sizeof(_payloadTemplate) - 1] = '\0';
    }
}

size_t Bme280Plugin::formatPayloadWithTemplate(const char* tpl, 
                                               float tempC, 
                                               float humidityPercent, 
                                               float pressureHpa, 
                                               uint32_t timestamp,
                                               char* outBuf, 
                                               size_t outSize)
{
    if (tpl == nullptr || outBuf == nullptr || outSize == 0) {
        return 0;
    }

    size_t outIdx = 0;
    size_t inIdx = 0;
    size_t tplLen = strlen(tpl);

    while (inIdx < tplLen && outIdx + 1 < outSize) {
        if (tpl[inIdx] == '{') {
            // Check for {TS} or {ts}
            if (inIdx + 3 < tplLen && (tpl[inIdx + 1] == 'T' || tpl[inIdx + 1] == 't') && 
                (tpl[inIdx + 2] == 'S' || tpl[inIdx + 2] == 's') && tpl[inIdx + 3] == '}') {
                int written = snprintf(outBuf + outIdx, outSize - outIdx, "%lu", (unsigned long)timestamp);
                if (written > 0) {
                    outIdx += (static_cast<size_t>(written) < outSize - outIdx) ? written : (outSize - outIdx - 1);
                }
                inIdx += 4;
                continue;
            }
            // Check for {T} or {t}
            if (inIdx + 2 < tplLen && (tpl[inIdx + 1] == 'T' || tpl[inIdx + 1] == 't') && tpl[inIdx + 2] == '}') {
                int written = snprintf(outBuf + outIdx, outSize - outIdx, "%.2f", tempC);
                if (written > 0) {
                    outIdx += (static_cast<size_t>(written) < outSize - outIdx) ? written : (outSize - outIdx - 1);
                }
                inIdx += 3;
                continue;
            }
            // Check for {H} or {h}
            if (inIdx + 2 < tplLen && (tpl[inIdx + 1] == 'H' || tpl[inIdx + 1] == 'h') && tpl[inIdx + 2] == '}') {
                int written = snprintf(outBuf + outIdx, outSize - outIdx, "%.2f", humidityPercent);
                if (written > 0) {
                    outIdx += (static_cast<size_t>(written) < outSize - outIdx) ? written : (outSize - outIdx - 1);
                }
                inIdx += 3;
                continue;
            }
            // Check for {P} or {p}
            if (inIdx + 2 < tplLen && (tpl[inIdx + 1] == 'P' || tpl[inIdx + 1] == 'p') && tpl[inIdx + 2] == '}') {
                int written = snprintf(outBuf + outIdx, outSize - outIdx, "%.2f", pressureHpa);
                if (written > 0) {
                    outIdx += (static_cast<size_t>(written) < outSize - outIdx) ? written : (outSize - outIdx - 1);
                }
                inIdx += 3;
                continue;
            }
        }
        outBuf[outIdx++] = tpl[inIdx++];
    }

    outBuf[outIdx] = '\0';
    return outIdx;
}

bool Bme280Plugin::begin() {
    if (_driver != nullptr) {
        _sensorDetected = _driver->begin(_i2cAddress);
    }

    _isInitialized = true;
    return ggg::system::SystemBus::getInstance().subscribe(this);
}

void Bme280Plugin::end() {
    if (_isInitialized) {
        ggg::system::SystemBus::getInstance().unsubscribe(this);
        _isInitialized = false;
    }
}

void Bme280Plugin::onEvent(const ggg::system::SystemEvent& event) {
    if (!_isInitialized) {
        return;
    }

    if (event.type == _triggerEventId) {
        uint32_t code = event.payload.u32[0];

        // Check tabular mappings first
        for (size_t i = 0; i < _mappingCount; ++i) {
            if (_mappings[i].active && _mappings[i].triggerCode == code) {
                readAndSendTo(_mappings[i].destNode,
                              _mappings[i].destService,
                              _mappings[i].priority,
                              _mappings[i].lifetimeSec,
                              _mappings[i].explicitNextHopNode);
                return;
            }
        }

        // Fallback: if single triggerCode configured (or 0 wildcard)
        if (_triggerCode == 0 || code == _triggerCode) {
            readAndSend();
        }
    } else if (event.type == muon::events::MUON_EVT_BUNDLE_DELIVERED &&
               event.payload.u32[1] == _controlServiceId &&
               _storage != nullptr)
    {
        ggg::hal::StorageHandle_t handle = static_cast<ggg::hal::StorageHandle_t>(event.payload.u32[0]);
        if (handle != GGG_INVALID_HANDLE) {
            char cmdBuf[160] = {0};
            bool decoded = false;
            muon::bpa::StorageInputStream inStream(*_storage, handle);
            muon::bpa::BundleHeader hdr;
            size_t payloadLen = 0;

            if (muon::bpa::CBORSerializer::deserializeBundleHeader(inStream, hdr, payloadLen)) {
                size_t toRead = (payloadLen < sizeof(cmdBuf) - 1) ? payloadLen : (sizeof(cmdBuf) - 1);
                size_t n = inStream.readBytes(reinterpret_cast<uint8_t*>(cmdBuf), toRead);
                cmdBuf[n] = '\0';
                decoded = true;
            } else {
                size_t sz = _storage->getSize(handle);
                if (sz > 0) {
                    size_t toRead = (sz < sizeof(cmdBuf) - 1) ? sz : (sizeof(cmdBuf) - 1);
                    size_t n = _storage->readData(handle, 0, reinterpret_cast<uint8_t*>(cmdBuf), toRead);
                    cmdBuf[n] = '\0';
                    decoded = (n > 0);
                }
            }

            if (decoded) {
                char typeStr[16] = {0};
                if (bmeExtractJsonStr(cmdBuf, "t", typeStr, sizeof(typeStr)) &&
                    strcmp(typeStr, "cap") == 0)
                {
                    uint32_t targetNode = _destNode;
                    uint32_t targetSvc = _destService;
                    uint32_t nextHop = 0;

                    char destTag[20] = {0};
                    if (bmeExtractJsonStr(cmdBuf, "d", destTag, sizeof(destTag))) {
                        if (strcmp(destTag, "ipnsig") == 0) {
                            targetNode = 268484800UL;
                            targetSvc = 6;
                        } else if (strcmp(destTag, "portal") == 0 || strcmp(destTag, "bscope") == 0 || strcmp(destTag, "bundlescope") == 0) {
                            targetNode = 268500007UL;
                            targetSvc = 1;
                        }
                    }

                    char pathTag[20] = {0};
                    if (bmeExtractJsonStr(cmdBuf, "p", pathTag, sizeof(pathTag))) {
                        if (strcmp(pathTag, "nodeb") == 0 || strcmp(pathTag, "nodeb_c") == 0) {
                            nextHop = 268500003UL;
                        } else if (strcmp(pathTag, "sg1") == 0) {
                            nextHop = 268500004UL;
                        }
                    }

                    // Explicit numeric overrides if provided
                    bmeExtractJsonU32(cmdBuf, "n", targetNode);
                    bmeExtractJsonU32(cmdBuf, "s", targetSvc);
                    bmeExtractJsonU32(cmdBuf, "nh", nextHop);

                    if (readAndSendTo(targetNode, targetSvc, _priority, _lifetimeSec, nextHop)) {
                        _remoteCaptureCount++;
                    }
                }
            }

            if (_bpa != nullptr) {
                _bpa->consumeDeliveredBundle(handle);
            }
        }
    }
}

bool Bme280Plugin::readAndSend() {
    return readAndSendTo(_destNode, _destService, _priority, _lifetimeSec, 0);
}

bool Bme280Plugin::readAndSendTo(uint32_t destNode, uint32_t destService, uint8_t priority, uint32_t lifetimeSec, uint32_t explicitNextHopNode) {
    if (!_isInitialized) {
        return false;
    }

    float tempC = 23.5f;
    float humidityPercent = 48.0f;
    float pressureHpa = 1013.25f;

    if (_sensorDetected && _driver != nullptr) {
        if (!_driver->readTelemetry(tempC, humidityPercent, pressureHpa)) {
            tempC = 20.0f + static_cast<float>(_transmittedCount % 10);
        }
    } else {
        // Simulated telemetry variation if physical I2C sensor is absent
        tempC = 20.0f + static_cast<float>(_transmittedCount % 10);
    }

    // Zero-Malloc: format string on local stack buffer using configured template
    uint32_t ts = 0;
    if (_timeProvider != nullptr) {
        ts = _timeProvider->getDtnTimestamp();
    }
    char payloadBuf[160];
    size_t len = formatPayloadWithTemplate(_payloadTemplate, tempC, humidityPercent, pressureHpa, ts, payloadBuf, sizeof(payloadBuf));

    if (len == 0) {
        return false;
    }

    MUON_LOG_STR("[BME280] Sampled sensor: T=");
    MUON_LOG_FLOAT(tempC, 2);
    MUON_LOG_STR(" C, H=");
    MUON_LOG_FLOAT(humidityPercent, 2);
    MUON_LOG_STR(" %, P=");
    MUON_LOG_FLOAT(pressureHpa, 2);
    MUON_LOG_LN(" hPa");

    MUON_LOG_STR("[BME280] Generated ADU (");
    MUON_LOG_U32(len);
    MUON_LOG_STR(" bytes): ");
    MUON_LOG_STR(payloadBuf);
    MUON_LOG_LN("");

    MUON_LOG_STR("[BME280] Submitting bundle: Dest=ipn:");
    MUON_LOG_U32(destNode);
    MUON_LOG_STR(".");
    MUON_LOG_U32(destService);
    MUON_LOG_STR(", Priority=");
    MUON_LOG_U32(priority);
    MUON_LOG_STR(", Lifetime=");
    MUON_LOG_U32(lifetimeSec);
    MUON_LOG_LN("s");

    bool ok = false;
    if (_bpa != nullptr) {
        muon::bpa::IpnEndpointId destEid = { destNode, destService };
        ok = _bpa->sendLocalData(destEid, 
                                 reinterpret_cast<const uint8_t*>(payloadBuf), 
                                 len, 
                                 priority, 
                                 lifetimeSec,
                                 explicitNextHopNode);
    } else {
        // Decoupled submission via SystemBus
        events::AppDataSubmission sub = {};
        sub.payloadData = reinterpret_cast<const uint8_t*>(payloadBuf);
        sub.payloadLength = len;
        sub.destNode = destNode;
        sub.destService = destService;
        sub.priority = priority;
        sub.lifetimeSec = lifetimeSec;
        sub.explicitNextHopNode = explicitNextHopNode;

        ggg::system::SystemEvent submitEv = {};
        submitEv.type = muon::events::MUON_EVT_APP_DATA_SUBMIT;
        submitEv.source = 0x05;
        submitEv.priority = priority;
        submitEv.payload.ptr = &sub;
        ok = ggg::system::SystemBus::getInstance().publish(submitEv);
    }

    if (ok) {
        _transmittedCount++;
        MUON_LOG_STR("[BME280] Bundle accepted (Count: ");
        MUON_LOG_U32(_transmittedCount);
        MUON_LOG_LN(")");
    } else {
        MUON_LOG_LN("[BME280] ERROR: Bundle submission failed!");
    }

    return ok;
}


} // namespace plugins
} // namespace muon
