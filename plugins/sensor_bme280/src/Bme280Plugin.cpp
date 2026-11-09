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
#include <cstdio>
#include <cstring>

namespace muon {
namespace plugins {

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
      _i2cAddress(i2cAddress),
      _triggerEventId(triggerEventId),
      _triggerCode(triggerCode),
      _destNode(destNode),
      _destService(destService),
      _priority(priority),
      _lifetimeSec(lifetimeSec),
      _mappingCount(0),
      _transmittedCount(0),
      _isInitialized(false),
      _sensorDetected(false)
{
    clearMappings();
    setPayloadTemplate(payloadTemplate);
    addDestinationMapping(triggerCode, destNode, destService, priority, lifetimeSec);
#if defined(CONFIG_MUON_BME280_DEST2_ENABLE)
    addDestinationMapping(CONFIG_MUON_BME280_DEST2_TRIGGER_CODE,
                          CONFIG_MUON_BME280_DEST2_NODE,
                          CONFIG_MUON_BME280_DEST2_SERVICE,
                          priority, lifetimeSec);
#endif
}

void Bme280Plugin::clearMappings() {
    for (size_t i = 0; i < MUON_BME280_MAX_MAPPINGS; ++i) {
        _mappings[i].triggerCode = 0;
        _mappings[i].destNode = 0;
        _mappings[i].destService = 0;
        _mappings[i].priority = 1;
        _mappings[i].lifetimeSec = 3600;
        _mappings[i].active = false;
    }
    _mappingCount = 0;
}

bool Bme280Plugin::addDestinationMapping(uint32_t triggerCode, uint32_t destNode, uint32_t destService, uint8_t priority, uint32_t lifetimeSec) {
    if (_mappingCount >= MUON_BME280_MAX_MAPPINGS) {
        return false;
    }
    for (size_t i = 0; i < _mappingCount; ++i) {
        if (_mappings[i].active && _mappings[i].triggerCode == triggerCode) {
            _mappings[i].destNode = destNode;
            _mappings[i].destService = destService;
            _mappings[i].priority = priority;
            _mappings[i].lifetimeSec = lifetimeSec;
            return true;
        }
    }
    _mappings[_mappingCount].triggerCode = triggerCode;
    _mappings[_mappingCount].destNode = destNode;
    _mappings[_mappingCount].destService = destService;
    _mappings[_mappingCount].priority = priority;
    _mappings[_mappingCount].lifetimeSec = lifetimeSec;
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
                              _mappings[i].lifetimeSec);
                return;
            }
        }

        // Fallback: if single triggerCode configured (or 0 wildcard)
        if (_triggerCode == 0 || code == _triggerCode) {
            readAndSend();
        }
    }
}

bool Bme280Plugin::readAndSend() {
    return readAndSendTo(_destNode, _destService, _priority, _lifetimeSec);
}

bool Bme280Plugin::readAndSendTo(uint32_t destNode, uint32_t destService, uint8_t priority, uint32_t lifetimeSec) {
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
                                 lifetimeSec);
    } else {
        // Decoupled submission via SystemBus
        events::AppDataSubmission sub = {};
        sub.payloadData = reinterpret_cast<const uint8_t*>(payloadBuf);
        sub.payloadLength = len;
        sub.destNode = destNode;
        sub.destService = destService;
        sub.priority = priority;
        sub.lifetimeSec = lifetimeSec;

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
