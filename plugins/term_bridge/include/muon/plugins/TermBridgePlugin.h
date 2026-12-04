/**
 * @file TermBridgePlugin.h
 * @brief SG1 <-> TERM NDJSON UART controller bridge for IPNSIG live demo (Zero-Malloc).
 *
 * @author Alberto Soncini <alberto.soncini3@studio.unibo.it>
 * @author Supervisor: Carlo Caini <carlo.caini@unibo.it>
 * @copyright Copyright (c) 2026 Alma Mater Studiorum, University of Bologna.
 */

#ifndef MUON_PLUGINS_TERM_BRIDGE_PLUGIN_H
#define MUON_PLUGINS_TERM_BRIDGE_PLUGIN_H

#include <stdint.h>
#include <stddef.h>
#include <ggg/core/IPlugin.h>
#include <ggg/hal/IStream.h>
#include <ggg/hal/IStorage.h>
#include <muon/bpa/BundleAgent.h>
#include "muon/plugins/GatewayTelemetryPlugin.h"

#if defined(__has_include)
#if __has_include("autoconf.h")
#include "autoconf.h"
#endif
#endif

#ifndef CONFIG_MUON_TERM_BRIDGE_MSG_SERVICE_ID
#define CONFIG_MUON_TERM_BRIDGE_MSG_SERVICE_ID 11
#endif
#ifndef CONFIG_MUON_TERM_BRIDGE_TEL_SERVICE_ID
#define CONFIG_MUON_TERM_BRIDGE_TEL_SERVICE_ID 12
#endif

namespace muon {
namespace plugins {

/**
 * @brief Non-blocking NDJSON line bridge connecting TERM controller to SG1 BPA & Telemetry.
 * Strictly conforms to Specs/IPNSIG_Demo_TERM_Lua_Plugin_Spec.md (Zero-Malloc, <512B/line).
 */
class TermBridgePlugin : public ggg::core::IPlugin {
public:
    static constexpr size_t MAX_LINE_LEN = 512;

    TermBridgePlugin(ggg::hal::IInputStream* inStream,
                     ggg::hal::IOutputStream* outStream,
                     muon::bpa::BundleAgent* bpa,
                     ggg::hal::IStorage* storage,
                     GatewayTelemetryPlugin* localTelemetry = nullptr,
                     uint32_t msgServiceId = CONFIG_MUON_TERM_BRIDGE_MSG_SERVICE_ID,
                     uint32_t telServiceId = CONFIG_MUON_TERM_BRIDGE_TEL_SERVICE_ID);

    ~TermBridgePlugin() override { end(); }

    bool begin() override;
    void end();
    void onEvent(const ggg::system::SystemEvent& event) override;
    bool requiresTick() const override { return true; }
    void tick() override;

    void setTimeProvider(muon::bpa::ITimeProvider* tp) { _timeProvider = tp; }

    /**
     * @brief Processes one complete inbound JSON command line manually (also invoked from tick).
     */
    void processInboundLine(const char* line);

    bool hasCachedSg2Telemetry() const { return _hasCachedSg2Tel; }
    const char* getCachedSg2Telemetry() const { return _cachedSg2Json; }
    uint32_t getInboundCommandCount() const { return _inboundCmdCount; }
    uint32_t getOutboundLineCount() const { return _outboundLineCount; }
    uint32_t getEventLogCount() const { return _eventLogCount; }

private:
    ggg::hal::IInputStream*  _inStream;
    ggg::hal::IOutputStream* _outStream;
    muon::bpa::BundleAgent*  _bpa;
    ggg::hal::IStorage*      _storage;
    GatewayTelemetryPlugin*  _localTelemetry;
    muon::bpa::ITimeProvider* _timeProvider;
    uint32_t                 _msgServiceId;
    uint32_t                 _telServiceId;
    bool                     _initialized;

    char                     _rxLine[MAX_LINE_LEN];
    size_t                   _rxPos;
    bool                     _rxOverflow;

    bool                     _hasCachedSg2Tel;
    char                     _cachedSg2Json[MAX_LINE_LEN];

    uint32_t                 _inboundCmdCount;
    uint32_t                 _outboundLineCount;
    uint32_t                 _eventLogCount;

    void writeNdjsonLine(const char* lineWithNewline);
    void sendCmdAck(const char* op, const char* info);
    void sendCmdErr(const char* op, const char* errMsg);
    void emitEventLog(const char* level, const char* msg);
    void handleDeliveredMsgBundle(ggg::hal::StorageHandle_t handle);
    void handleDeliveredTelemetryBundle(ggg::hal::StorageHandle_t handle);
};

} // namespace plugins
} // namespace muon

#endif // MUON_PLUGINS_TERM_BRIDGE_PLUGIN_H
