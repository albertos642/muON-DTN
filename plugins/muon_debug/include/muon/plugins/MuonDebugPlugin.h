/**
 * @file MuonDebugPlugin.h
 * @brief Diagnostic observer plugin translating muON DTN events into formatted log strings.
 *
 * @author Alberto Soncini <alberto.soncini3@studio.unibo.it>
 * @author Supervisor: Carlo Caini <carlo.caini@unibo.it>
 * @copyright Copyright (c) 2026 Alma Mater Studiorum, University of Bologna.
 */

#ifndef MUON_DEBUG_PLUGIN_H
#define MUON_DEBUG_PLUGIN_H

#include <stdint.h>
#include <stddef.h>
#include <ggg/core/IPlugin.h>
#include <ggg/system/SystemBus.h>
#include <muon/bpa/MuonEvents.h>

#if __has_include("autoconf.h")
#include "autoconf.h"
#endif

namespace muon {
namespace plugins {

class MuonDebugPlugin : public ggg::core::IPlugin {
private:
    char _logBuffer[160];
    ggg::system::EventId_t _targetEventId;
    bool _isInitialized;

    void publishLog(const char* text);

public:
    MuonDebugPlugin();
    ~MuonDebugPlugin() override = default;

    bool begin() override;
    void onEvent(const ggg::system::SystemEvent& event) override;
    bool requiresTick() const override { return false; }
    void tick() override {}
};

} // namespace plugins
} // namespace muon

#endif // MUON_DEBUG_PLUGIN_H
