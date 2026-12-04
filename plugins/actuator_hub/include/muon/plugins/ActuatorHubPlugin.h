/**
 * @file ActuatorHubPlugin.h
 * @brief BPv7 Service 2 actuator command dispatcher for muON-DTN (Zero-Malloc).
 *
 * @author Alberto Soncini <alberto.soncini3@studio.unibo.it>
 * @author Supervisor: Carlo Caini <carlo.caini@unibo.it>
 * @copyright Copyright (c) 2026 Alma Mater Studiorum, University of Bologna.
 */

#ifndef MUON_PLUGINS_ACTUATOR_HUB_PLUGIN_H
#define MUON_PLUGINS_ACTUATOR_HUB_PLUGIN_H

#include <stdint.h>
#include <stddef.h>
#include <ggg/core/IPlugin.h>
#include <ggg/system/SystemBus.h>
#include <ggg/system/SystemEvent.h>
#include <ggg/hal/IStorage.h>
#include <muon/bpa/BundleAgent.h>

#if defined(__has_include)
#if __has_include("autoconf.h")
#include "autoconf.h"
#endif
#endif

#ifndef CONFIG_MUON_ACTUATOR_HUB_SERVICE_ID
#define CONFIG_MUON_ACTUATOR_HUB_SERVICE_ID 2
#endif

namespace muon {
namespace plugins {

/**
 * @brief Parses BPv7 Service 2 JSON actuator commands and publishes GGG SystemEvents.
 * Zero-Malloc, strictly independent of physical hardware HALs.
 */
class ActuatorHubPlugin : public ggg::core::IPlugin {
public:
    ActuatorHubPlugin(ggg::hal::IStorage* storage,
                      muon::bpa::BundleAgent* bpa = nullptr,
                      uint32_t appServiceId = CONFIG_MUON_ACTUATOR_HUB_SERVICE_ID);

    ~ActuatorHubPlugin() override { end(); }

    bool begin() override;
    void end();
    void onEvent(const ggg::system::SystemEvent& event) override;
    bool requiresTick() const override { return false; }
    void tick() override {}

    /**
     * @brief Processes a raw actuator payload buffer (JSON or legacy CMD:LED_*).
     * @return true if recognized and dispatched onto SystemBus.
     */
    bool processCommandPayload(const char* payload, size_t len);

    void setBundleAgent(muon::bpa::BundleAgent* bpa) { _bpa = bpa; }
    uint32_t getAppServiceId() const { return _appServiceId; }
    uint32_t getGpioDispatchCount() const { return _gpioCount; }
    uint32_t getRgbDispatchCount() const { return _rgbCount; }
    uint32_t getServoDispatchCount() const { return _servoCount; }
    uint32_t getInvalidCount() const { return _invalidCount; }

private:
    ggg::hal::IStorage*     _storage;
    muon::bpa::BundleAgent* _bpa;
    uint32_t                _appServiceId;
    bool                    _initialized;
    uint32_t                _gpioCount;
    uint32_t                _rgbCount;
    uint32_t                _servoCount;
    uint32_t                _invalidCount;
};

} // namespace plugins
} // namespace muon

#endif // MUON_PLUGINS_ACTUATOR_HUB_PLUGIN_H
