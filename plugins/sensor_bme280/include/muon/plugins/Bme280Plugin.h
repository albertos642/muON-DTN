/**
 * @file Bme280Plugin.h
 * @brief BME280 Environmental Sensor plugin producing DTN telemetry bundles upon trigger.
 *
 * @author Alberto Soncini <alberto.soncini3@studio.unibo.it>
 * @author Supervisor: Carlo Caini <carlo.caini@unibo.it>
 * @copyright Copyright (c) 2026 Alma Mater Studiorum, University of Bologna.
 */

#ifndef MUON_PLUGINS_BME280_PLUGIN_H
#define MUON_PLUGINS_BME280_PLUGIN_H

#include <ggg/core/IPlugin.h>
#include <muon/bpa/BundleAgent.h>
#include <stdint.h>
#include <stddef.h>

#if __has_include("autoconf.h")
#include "autoconf.h"
#endif

#if defined(ARDUINO) && !defined(TARGET_NATIVE) && !defined(GGG_TARGET_NATIVE) && defined(CONFIG_MUON_PLUGIN_SENSOR_BME280)
#include <Arduino.h>
#include <Wire.h>
#include <Adafruit_BME280.h>
#endif

// Compile-time fallbacks if not configured via Kconfig
#ifndef CONFIG_MUON_BME280_I2C_ADDRESS
#define CONFIG_MUON_BME280_I2C_ADDRESS 0x76
#endif

#ifndef CONFIG_MUON_BME280_TRIGGER_EVENT_ID
#define CONFIG_MUON_BME280_TRIGGER_EVENT_ID 0x0100
#endif

#ifndef CONFIG_MUON_BME280_TRIGGER_CODE
#define CONFIG_MUON_BME280_TRIGGER_CODE 1
#endif

#ifndef CONFIG_MUON_BME280_DEST_NODE
#define CONFIG_MUON_BME280_DEST_NODE 268484800
#endif

#ifndef CONFIG_MUON_BME280_DEST_SERVICE
#define CONFIG_MUON_BME280_DEST_SERVICE 6
#endif

#ifndef CONFIG_MUON_BME280_BUNDLE_PRIORITY
#define CONFIG_MUON_BME280_BUNDLE_PRIORITY 1
#endif

#ifndef CONFIG_MUON_BME280_BUNDLE_LIFETIME_SEC
#define CONFIG_MUON_BME280_BUNDLE_LIFETIME_SEC 3600
#endif

#ifndef CONFIG_MUON_BME280_PAYLOAD_TEMPLATE
#define CONFIG_MUON_BME280_PAYLOAD_TEMPLATE "{\"ts\":{TS},\"temp\":{T},\"press\":{P},\"humid\":{H},\"loc\":\"muON-DTN Edge\"}"
#endif

#ifndef CONFIG_MUON_BME280_CONTROL_SERVICE_ID
#define CONFIG_MUON_BME280_CONTROL_SERVICE_ID 4
#endif

#define MUON_BME280_MAX_MAPPINGS 4

namespace muon {
namespace plugins {

struct Bme280DestinationMapping {
    uint32_t triggerCode;
    uint32_t destNode;
    uint32_t destService;
    uint8_t  priority;
    uint32_t lifetimeSec;
    uint32_t explicitNextHopNode;
    bool     active;
};

/**
 * @brief Hardware abstraction driver interface for BME280 sensor.
 */
class IBme280Driver {
public:
    virtual ~IBme280Driver() = default;
    virtual bool begin(uint8_t i2cAddress) = 0;
    virtual bool readTelemetry(float& tempC, float& humidityPercent, float& pressureHpa) = 0;
};

/**
 * @brief In-memory mock BME280 driver for host unit testing and simulation.
 */
class MockBme280Driver : public IBme280Driver {
public:
    MockBme280Driver(float tempC = 23.5f, float humidity = 48.2f, float pressure = 1013.25f)
        : _temp(tempC), _hum(humidity), _press(pressure), _readCount(0), _isInitialized(false) {}

    bool begin(uint8_t i2cAddress) override {
        (void)i2cAddress;
        _isInitialized = true;
        return true;
    }

    bool readTelemetry(float& tempC, float& humidityPercent, float& pressureHpa) override {
        if (!_isInitialized) return false;
        _readCount++;
        tempC = _temp;
        humidityPercent = _hum;
        pressureHpa = _press;
        return true;
    }

    void setMockValues(float tempC, float humidityPercent, float pressureHpa) {
        _temp = tempC;
        _hum = humidityPercent;
        _press = pressureHpa;
    }

    size_t getReadCount() const { return _readCount; }
    bool isInitialized() const { return _isInitialized; }

private:
    float  _temp;
    float  _hum;
    float  _press;
    size_t _readCount;
    bool   _isInitialized;
};

#if defined(ARDUINO) && !defined(TARGET_NATIVE) && !defined(GGG_TARGET_NATIVE) && defined(CONFIG_MUON_PLUGIN_SENSOR_BME280)

/**
 * @brief Hardware implementation using Adafruit_BME280 library in low-power Forced Mode.
 */
class AdafruitBme280Driver : public IBme280Driver {
public:
    AdafruitBme280Driver() : _isInitialized(false) {}

    bool begin(uint8_t i2cAddress) override {
        if (!_bme.begin(i2cAddress)) {
            return false;
        }

        // Configure weather monitoring forced mode (ultra-low power: sleeps until triggered)
        _bme.setSampling(Adafruit_BME280::MODE_FORCED,
                         Adafruit_BME280::SAMPLING_X1, // Temperature
                         Adafruit_BME280::SAMPLING_X1, // Pressure
                         Adafruit_BME280::SAMPLING_X1, // Humidity
                         Adafruit_BME280::FILTER_OFF);

        _isInitialized = true;
        return true;
    }

    bool readTelemetry(float& tempC, float& humidityPercent, float& pressureHpa) override {
        if (!_isInitialized) return false;

        _bme.takeForcedMeasurement();
        tempC = _bme.readTemperature();
        humidityPercent = _bme.readHumidity();
        pressureHpa = _bme.readPressure() / 100.0f; // Convert Pa to hPa
        return true;
    }

private:
    Adafruit_BME280 _bme;
    bool            _isInitialized;
};
#endif

/**
 * @brief BME280 Environmental Sensor Plugin for muON.
 * Reacts to SystemBus trigger events, samples environmental data,
 * formats a compact string on the stack using a configurable template (Zero-Malloc),
 * and sends a DTN bundle.
 */
class Bme280Plugin : public ggg::core::IPlugin {
public:
    Bme280Plugin(IBme280Driver* driver,
                 muon::bpa::BundleAgent* bpa,
                 uint8_t i2cAddress = CONFIG_MUON_BME280_I2C_ADDRESS,
                 uint16_t triggerEventId = CONFIG_MUON_BME280_TRIGGER_EVENT_ID,
                 uint32_t triggerCode = CONFIG_MUON_BME280_TRIGGER_CODE,
                 uint32_t destNode = CONFIG_MUON_BME280_DEST_NODE,
                 uint32_t destService = CONFIG_MUON_BME280_DEST_SERVICE,
                 uint8_t priority = CONFIG_MUON_BME280_BUNDLE_PRIORITY,
                 uint32_t lifetimeSec = CONFIG_MUON_BME280_BUNDLE_LIFETIME_SEC,
                 const char* payloadTemplate = CONFIG_MUON_BME280_PAYLOAD_TEMPLATE,
                 muon::bpa::ITimeProvider* timeProvider = nullptr);

    virtual ~Bme280Plugin() override { end(); }

    /**
     * @brief Initialises sensor hardware and subscribes to the SystemBus.
     */
    bool begin() override;
    void end();

    /**
     * @brief SystemBus listener callback that reacts to the configured trigger event.
     */
    void onEvent(const ggg::system::SystemEvent& event) override;

    bool requiresTick() const override { return false; }
    void tick() override {}

    /**
     * @brief Manually triggers a telemetry read and DTN bundle transmission to default destination.
     */
    bool readAndSend();

    /**
     * @brief Manually triggers a telemetry read and DTN bundle transmission to explicit destination.
     */
    bool readAndSendTo(uint32_t destNode, uint32_t destService, uint8_t priority = 1, uint32_t lifetimeSec = 3600, uint32_t explicitNextHopNode = 0);

    /**
     * @brief Registers a tabular trigger-to-destination mapping.
     */
    bool addDestinationMapping(uint32_t triggerCode, uint32_t destNode, uint32_t destService, uint8_t priority = 1, uint32_t lifetimeSec = 3600, uint32_t explicitNextHopNode = 0);
    void clearMappings();

    /**
     * @brief Configures BPv7 remote capture command endpoint (default Service 4).
     */
    void setControlEndpoint(uint32_t serviceId, ggg::hal::IStorage* storage) {
        _controlServiceId = serviceId;
        _storage = storage;
    }

    /**
     * @brief Sets time provider to obtain DTN/system timestamps.
     */
    void setTimeProvider(muon::bpa::ITimeProvider* tp) { _timeProvider = tp; }
    muon::bpa::ITimeProvider* getTimeProvider() const { return _timeProvider; }

    /**
     * @brief Dynamically updates the destination EID (e.g., local Node C ipn:3.1 or IPNSIG ipn:268484800.6).
     */
    void setDestination(uint32_t node, uint32_t service) {
        _destNode = node;
        _destService = service;
    }
    uint32_t getDestNode() const { return _destNode; }
    uint32_t getDestService() const { return _destService; }

    /**
     * @brief Sets the format template string for the generated payload.
     * Supported placeholders: {TS} (Timestamp), {T} (Temp), {H} (Humidity), {P} (Pressure).
     */
    void setPayloadTemplate(const char* tpl);
    const char* getPayloadTemplate() const { return _payloadTemplate; }

    /**
     * @brief Static helper to format telemetry according to template into a stack buffer.
     */
    static size_t formatPayloadWithTemplate(const char* tpl, 
                                            float tempC, 
                                            float humidityPercent, 
                                            float pressureHpa, 
                                            uint32_t timestamp,
                                            char* outBuf, 
                                            size_t outSize);

    static size_t formatPayloadWithTemplate(const char* tpl, 
                                            float tempC, 
                                            float humidityPercent, 
                                            float pressureHpa, 
                                            char* outBuf, 
                                            size_t outSize) {
        return formatPayloadWithTemplate(tpl, tempC, humidityPercent, pressureHpa, 0, outBuf, outSize);
    }

    size_t getTransmittedCount() const { return _transmittedCount; }
    uint32_t getRemoteCaptureCount() const { return _remoteCaptureCount; }
    bool isInitialized() const { return _isInitialized; }
    bool isSensorDetected() const { return _sensorDetected; }

private:
    IBme280Driver*            _driver;
    muon::bpa::BundleAgent*   _bpa;
    muon::bpa::ITimeProvider* _timeProvider;
    ggg::hal::IStorage*       _storage;
    uint8_t                   _i2cAddress;
    uint16_t                  _triggerEventId;
    uint32_t                  _triggerCode;
    uint32_t                  _destNode;
    uint32_t                  _destService;
    uint8_t                   _priority;
    uint32_t                  _lifetimeSec;
    uint32_t                  _controlServiceId;
    Bme280DestinationMapping  _mappings[MUON_BME280_MAX_MAPPINGS];
    size_t                    _mappingCount;
    char                      _payloadTemplate[128];
    size_t                    _transmittedCount;
    uint32_t                  _remoteCaptureCount;
    bool                      _isInitialized;
    bool                      _sensorDetected;
};


} // namespace plugins
} // namespace muon

#endif // MUON_PLUGINS_BME280_PLUGIN_H
