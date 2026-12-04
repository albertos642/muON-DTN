/**
 * @file GatewayTelemetryPlugin.h
 * @brief Deterministic BPA/LoRa telemetry collector & IP-only Service 12 reporter (Zero-Malloc).
 *
 * @author Alberto Soncini <alberto.soncini3@studio.unibo.it>
 * @author Supervisor: Carlo Caini <carlo.caini@unibo.it>
 * @copyright Copyright (c) 2026 Alma Mater Studiorum, University of Bologna.
 */

#ifndef MUON_PLUGINS_GATEWAY_TELEMETRY_PLUGIN_H
#define MUON_PLUGINS_GATEWAY_TELEMETRY_PLUGIN_H

#include <stdint.h>
#include <stddef.h>
#include <ggg/core/IPlugin.h>
#include <muon/bpa/BundleAgent.h>
#include <muon/lora/LoRaConvergenceLayer.h>

#if defined(__has_include)
#if __has_include("autoconf.h")
#include "autoconf.h"
#endif
#endif

#ifndef CONFIG_MUON_GW_TELEMETRY_NODE_TAG
#define CONFIG_MUON_GW_TELEMETRY_NODE_TAG "sg1"
#endif
#ifndef CONFIG_MUON_GW_TELEMETRY_DEST_NODE
#define CONFIG_MUON_GW_TELEMETRY_DEST_NODE 268500004
#endif
#ifndef CONFIG_MUON_GW_TELEMETRY_DEST_SERVICE
#define CONFIG_MUON_GW_TELEMETRY_DEST_SERVICE 12
#endif
#ifndef CONFIG_MUON_GW_TELEMETRY_INTERVAL_MS
#define CONFIG_MUON_GW_TELEMETRY_INTERVAL_MS 2000
#endif
#ifndef CONFIG_MUON_GW_TELEMETRY_TTL_SEC
#define CONFIG_MUON_GW_TELEMETRY_TTL_SEC 30
#endif

namespace muon {
namespace plugins {

struct PendingRetryItem {
    uint32_t handle;
    uint32_t destNode;
    uint16_t sizeBytes;
    uint8_t  priority;
    uint8_t  retryCount;
    uint32_t nextRetryInSec;
    char     state[8]; // "INFL", "TOA", "IP", "PEND"
};

struct GatewayTelemetrySnapshot {
    static constexpr size_t MAX_RETRY_ITEMS = 8;

    char             nodeTag[12];
    uint32_t         localNodeId;
    uint32_t         localServiceId;
    uint32_t         uptimeSec;
    uint16_t         pendingCount;
    uint32_t         loraToaBudgetMs;
    uint32_t         loraToaMaxMs;
    uint8_t          loraToaPct;
    uint16_t         loraToaWaitSec;
    int16_t          lastRssi;
    int8_t           lastSnr;
    bool             wifiConnected;
    bool             actOnline;
    size_t           retryItemCount;
    PendingRetryItem retries[MAX_RETRY_ITEMS];
};

typedef uint32_t (*TelemetryMillisFn)(void);
typedef bool (*TelemetryBoolQueryFn)(void);

/**
 * @brief Collects BPA + LoRa telemetry snapshots and dispatches Service 12 bundles IP-only.
 */
class GatewayTelemetryPlugin : public ggg::core::IPlugin {
public:
    GatewayTelemetryPlugin(muon::bpa::BundleAgent* bpa,
                           muon::lora::LoRaConvergenceLayer* loraCl = nullptr,
                           const char* nodeTag = CONFIG_MUON_GW_TELEMETRY_NODE_TAG,
                           uint32_t destNode = CONFIG_MUON_GW_TELEMETRY_DEST_NODE,
                           uint32_t destService = CONFIG_MUON_GW_TELEMETRY_DEST_SERVICE,
                           uint32_t intervalMs = CONFIG_MUON_GW_TELEMETRY_INTERVAL_MS,
                           uint32_t ttlSec = CONFIG_MUON_GW_TELEMETRY_TTL_SEC);

    ~GatewayTelemetryPlugin() override { end(); }

    bool begin() override;
    void end();
    void onEvent(const ggg::system::SystemEvent&) override {}
    bool requiresTick() const override { return true; }
    void tick() override;

    void setMillisProvider(TelemetryMillisFn fn) { _millisFn = fn; }
    void setIpLinkQuery(TelemetryBoolQueryFn fn) { _ipLinkFn = fn; }
    void setActOnlineQuery(TelemetryBoolQueryFn fn) { _actOnlineFn = fn; }
    void setActOnlineFlag(bool online) { _actOnlineManual = online; }
    void setPeriodicTxEnabled(bool enabled) { _periodicTxEnabled = enabled; }
    void setDestination(uint32_t destNode, uint32_t destService) {
        _destNode = destNode;
        _destService = destService;
    }

    /**
     * @brief Populates a fresh snapshot synchronously from BPA, LoRaCL, and link callbacks.
     */
    void collectSnapshot(GatewayTelemetrySnapshot& out) const;

    /**
     * @brief Formats compact JSON object (strictly fits within maxLen, no heap allocation).
     */
    size_t formatFullJson(const GatewayTelemetrySnapshot& snap, char* out, size_t maxLen) const;

    /**
     * @brief Formats NDJSON line (<512B, trailing newline) compatible with TERM & Portal.
     */
    size_t formatTermNdjson(char* out, size_t maxLen) const;

    /**
     * @brief Attempts immediate Service 12 bundle submission over IP only (suppressed if IP down).
     */
    bool transmitNow();

    uint32_t getTxCount() const { return _txCount; }
    uint32_t getSuppressedNoIpCount() const { return _suppressedNoIpCount; }
    bool isIpConnected() const { return (_ipLinkFn != nullptr) ? _ipLinkFn() : false; }

private:
    muon::bpa::BundleAgent*         _bpa;
    muon::lora::LoRaConvergenceLayer* _loraCl;
    TelemetryMillisFn               _millisFn;
    TelemetryBoolQueryFn            _ipLinkFn;
    TelemetryBoolQueryFn            _actOnlineFn;
    bool                            _actOnlineManual;
    bool                            _periodicTxEnabled;
    bool                            _initialized;
    char                            _nodeTag[12];
    uint32_t                        _destNode;
    uint32_t                        _destService;
    uint32_t                        _intervalMs;
    uint32_t                        _ttlSec;
    uint32_t                        _lastTxMs;
    uint32_t                        _txCount;
    uint32_t                        _suppressedNoIpCount;
};

} // namespace plugins
} // namespace muon

#endif // MUON_PLUGINS_GATEWAY_TELEMETRY_PLUGIN_H
