/**
 * @file DtnPortalDiscoveryPlugin.h
 * @brief Discovery plugin notifying the DTN Control Portal upon IP / AP changes.
 *
 * @author Alberto Soncini <alberto.soncini3@studio.unibo.it>
 * @author Supervisor: Carlo Caini <carlo.caini@unibo.it>
 * @copyright Copyright (c) 2026 Alma Mater Studiorum, University of Bologna.
 */

#ifndef MUON_PLUGINS_DTN_PORTAL_DISCOVERY_PLUGIN_H
#define MUON_PLUGINS_DTN_PORTAL_DISCOVERY_PLUGIN_H

#include <ggg/core/IPlugin.h>
#include <ggg/system/SystemBus.h>
#include <muon/bpa/MuonEvents.h>
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#if defined(__has_include)
#if __has_include("autoconf.h")
#include "autoconf.h"
#endif
#endif

#ifndef CONFIG_MUON_PORTAL_DISCOVERY_URL
#define CONFIG_MUON_PORTAL_DISCOVERY_URL "https://api-dtn.synergon-lab.xyz/api/discovery/register"
#endif

#ifndef CONFIG_MUON_PORTAL_DISCOVERY_NODE_ID
#define CONFIG_MUON_PORTAL_DISCOVERY_NODE_ID "muon-supergateway"
#endif

#ifndef CONFIG_MUON_PORTAL_DISCOVERY_RETRY_SEC
#define CONFIG_MUON_PORTAL_DISCOVERY_RETRY_SEC 15
#endif

#ifndef CONFIG_MUON_PORTAL_DISCOVERY_HEARTBEAT_SEC
#define CONFIG_MUON_PORTAL_DISCOVERY_HEARTBEAT_SEC 300
#endif

#if !defined(CONFIG_MUON_PLUGIN_DTN_PORTAL_DISCOVERY)
#ifndef CONFIG_MUON_PORTAL_DISCOVERY_TAILNET_PROBE_ENABLE
#define CONFIG_MUON_PORTAL_DISCOVERY_TAILNET_PROBE_ENABLE 1
#endif
#endif

#ifndef CONFIG_MUON_PORTAL_DISCOVERY_TAILNET_HELPER_PORT
#define CONFIG_MUON_PORTAL_DISCOVERY_TAILNET_HELPER_PORT 4559
#endif

#ifndef CONFIG_MUON_PORTAL_DISCOVERY_TAILNET_DIRECT_URL
#define CONFIG_MUON_PORTAL_DISCOVERY_TAILNET_DIRECT_URL "http://100.64.0.2:30896/api/discovery/register"
#endif

#ifndef CONFIG_MUON_PORTAL_DISCOVERY_TAILNET_TIMEOUT_MS
#define CONFIG_MUON_PORTAL_DISCOVERY_TAILNET_TIMEOUT_MS 1500
#endif

#ifndef CONFIG_MUON_LOCAL_NODE_ID
#define CONFIG_MUON_LOCAL_NODE_ID 268500004
#endif

#ifndef CONFIG_MUON_UDPCL_PORT
#define CONFIG_MUON_UDPCL_PORT 4556
#endif

#ifndef CONFIG_MUON_TCPCL_PORT
#define CONFIG_MUON_TCPCL_PORT 4556
#endif

#ifndef CONFIG_MUON_APP_VERSION
#define CONFIG_MUON_APP_VERSION "0.1.0"
#endif

namespace muon {
namespace plugins {

typedef uint32_t (*DiscoveryTimeSecFn)();

/**
 * @brief Abstract HTTP JSON transport interface (injectable for native unit testing).
 */
class IDiscoveryHttpTransport {
public:
    virtual ~IDiscoveryHttpTransport() = default;
    virtual bool postJson(const char* url,
                          const char* jsonBody,
                          char* respBuf,
                          size_t respBufSize,
                          int* outStatusCode = nullptr) = 0;

    virtual bool postJsonWithTimeout(const char* url,
                                     const char* jsonBody,
                                     char* respBuf,
                                     size_t respBufSize,
                                     int* outStatusCode = nullptr,
                                     uint32_t timeoutMs = 8000)
    {
        (void)timeoutMs;
        return postJson(url, jsonBody, respBuf, respBufSize, outStatusCode);
    }

    virtual bool getJson(const char* url,
                         char* respBuf,
                         size_t respBufSize,
                         int* outStatusCode = nullptr,
                         uint32_t timeoutMs = 1500)
    {
        (void)url;
        (void)respBuf;
        (void)respBufSize;
        (void)outStatusCode;
        (void)timeoutMs;
        return false;
    }
};

/**
 * @brief Registers IP-capable muON boards with dtn-control-backend upon AP/IP changes.
 *        Probes for an upstream Tailscale Tailnet bridge first when configured.
 *        Strictly Zero-Malloc on embedded targets.
 */
class DtnPortalDiscoveryPlugin : public ggg::core::IPlugin {
private:
    char _discoveryUrl[192];
    char _tailnetDirectUrl[192];
    char _nodeId[64];
    char _eidStr[40];
    uint16_t _udpPort;
    uint16_t _tcpPort;
    uint16_t _tailnetHelperPort;
    uint32_t _retryIntervalSec;
    uint32_t _heartbeatIntervalSec;
    uint32_t _tailnetTimeoutMs;
    bool _tailnetProbeEnabled;

    IDiscoveryHttpTransport* _transport;
    DiscoveryTimeSecFn _timeSecProvider;
    uint32_t _internalTickMs;

    bool _isInitialized;
    bool _networkUp;
    volatile bool _pendingNotify;
    bool _viaTailnet;
    uint32_t _nextAttemptSec;
    uint32_t _nextHeartbeatSec;
    uint32_t _notifySuccessCount;
    uint32_t _notifyFailCount;

    char _lastIp[32];
    char _lastGwIp[32];
    char _detectedTailnetIp[32];
    char _lastSsid[36];
    char _lastResponse[256];

    uint32_t getNowSec() const;
    size_t buildRegistrationJson(char* outBuf, size_t maxLen) const;
    void captureNetworkMetadata(const ggg::system::SystemEvent* netUpEvent);
    void triggerWorkerOrSync();

public:
    explicit DtnPortalDiscoveryPlugin(IDiscoveryHttpTransport* customTransport = nullptr);
    ~DtnPortalDiscoveryPlugin() override = default;

    bool begin() override;
    void onEvent(const ggg::system::SystemEvent& event) override;
    bool requiresTick() const override { return true; }
    void tick() override;

    bool performRegistrationSync();

    void setDiscoveryUrl(const char* url);
    void setNodeId(const char* nodeId);
    void setEid(const char* eid);
    void setPorts(uint16_t udpPort, uint16_t tcpPort);
    void setIntervals(uint32_t retrySec, uint32_t heartbeatSec);
    void setTailnetProbe(bool enabled,
                         uint16_t helperPort = CONFIG_MUON_PORTAL_DISCOVERY_TAILNET_HELPER_PORT,
                         const char* directUrl = nullptr,
                         uint32_t timeoutMs = CONFIG_MUON_PORTAL_DISCOVERY_TAILNET_TIMEOUT_MS);
    void setTimeProviderSec(DiscoveryTimeSecFn fn) { _timeSecProvider = fn; }
    void setTransport(IDiscoveryHttpTransport* transport) { _transport = transport; }

    bool isPendingNotify() const { return _pendingNotify; }
    bool isNetworkUp() const { return _networkUp; }
    bool isViaTailnet() const { return _viaTailnet; }
    uint32_t getSuccessCount() const { return _notifySuccessCount; }
    uint32_t getFailCount() const { return _notifyFailCount; }
    const char* getLastIp() const { return _lastIp; }
    const char* getLastGwIp() const { return _lastGwIp; }
    const char* getDetectedTailnetIp() const { return _detectedTailnetIp; }
    const char* getLastResponse() const { return _lastResponse; }
};

} // namespace plugins
} // namespace muon

#endif // MUON_PLUGINS_DTN_PORTAL_DISCOVERY_PLUGIN_H
