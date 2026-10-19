/**
 * @file DynamicRoutingEngine.h
 * @brief Dynamic routing engine with opportunistic routing, peer discovery, and name resolution.
 *
 * @author Alberto Soncini <alberto.soncini3@studio.unibo.it>
 * @author Supervisor: Carlo Caini <carlo.caini@unibo.it>
 * @copyright Copyright (c) 2026 Alma Mater Studiorum, University of Bologna.
 */

#ifndef MUON_ROUTING_DYNAMIC_ROUTING_ENGINE_H
#define MUON_ROUTING_DYNAMIC_ROUTING_ENGINE_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include <string.h>

#include <muon/routing/IRoutingEngine.h>
#include <muon/routing/StaticRoutingEngine.h>

#if defined(__has_include)
#if __has_include("autoconf.h")
#include "autoconf.h"
#endif
#endif

// ============================================================================
// Default Configuration Capacities (from Kconfig or Fallback Defaults)
// ============================================================================

#ifndef CONFIG_MUON_ROUTING_OPPORTUNISTIC_MAX_ENTRIES
#define CONFIG_MUON_ROUTING_OPPORTUNISTIC_MAX_ENTRIES 8
#endif

#ifndef CONFIG_MUON_ROUTING_OPPORTUNISTIC_DEFAULT_TTL_SEC
#define CONFIG_MUON_ROUTING_OPPORTUNISTIC_DEFAULT_TTL_SEC 300
#endif

#ifndef CONFIG_MUON_ROUTING_PEER_DISCOVERY_MAX_PEERS
#define CONFIG_MUON_ROUTING_PEER_DISCOVERY_MAX_PEERS 8
#endif

#ifndef CONFIG_MUON_ROUTING_PEER_DISCOVERY_TIMEOUT_SEC
#define CONFIG_MUON_ROUTING_PEER_DISCOVERY_TIMEOUT_SEC 60
#endif

#ifndef CONFIG_MUON_ROUTING_NAME_RESOLUTION_MAX_ENTRIES
#define CONFIG_MUON_ROUTING_NAME_RESOLUTION_MAX_ENTRIES 8
#endif

namespace muon {
namespace routing {

/**
 * @brief Convergence Layer Protocol Type identifier.
 */
enum class ClaProtocolType : uint8_t {
    UNKNOWN = 0,
    LORA    = 1,
    UDP     = 2,
    TCP_V4  = 3,
    TCP_V3  = 4,
    UART    = 5
};

/**
 * @brief Learned opportunistic route from transit/incoming traffic.
 */
struct OpportunisticRouteEntry {
    uint32_t destinationNode;
    uint8_t targetLinkId;
    char peerAddress[32];
    uint16_t peerPort;
    ClaProtocolType protocol;
    uint32_t expiresAtMs;
    bool isActive;
};

/**
 * @brief Tracked neighbor peer in peer discovery table.
 */
struct PeerDiscoveryEntry {
    uint32_t nodeId;
    uint8_t linkId;
    char peerAddress[32];
    uint16_t peerPort;
    ClaProtocolType protocol;
    uint32_t lastSeenMs;
    bool isActive;
};

/**
 * @brief Service name to IPN endpoint resolution entry.
 */
struct NameResolutionEntry {
    char serviceName[32];
    uint32_t ipnNode;
    uint32_t ipnService;
    char peerAddress[32];
    uint16_t peerPort;
    ClaProtocolType protocol;
    bool isActive;
};

/**
 * @brief Output container for name resolution queries.
 */
struct NameResolutionResult {
    uint32_t ipnNode;
    uint32_t ipnService;
    char peerAddress[32];
    uint16_t peerPort;
    ClaProtocolType protocol;
};

typedef bool (*NameServerQueryFn)(const char* serviceName, NameResolutionResult& outResult);
typedef uint32_t (*TimeProviderMsFn)();

/**
 * @brief Dynamic Routing Engine for muON-DTN.
 * Provides zero-malloc opportunistic route learning, neighbor peer discovery & liveness,
 * and service name resolution, individually toggleable via Kconfig.
 */
class DynamicRoutingEngine : public IRoutingEngine {
public:
    static constexpr size_t MAX_OPPORTUNISTIC = CONFIG_MUON_ROUTING_OPPORTUNISTIC_MAX_ENTRIES;
    static constexpr size_t MAX_PEERS         = CONFIG_MUON_ROUTING_PEER_DISCOVERY_MAX_PEERS;
    static constexpr size_t MAX_NAME_BINDINGS = CONFIG_MUON_ROUTING_NAME_RESOLUTION_MAX_ENTRIES;

private:
    bpa::IpnEndpointId _localEid;
    StaticRoutingEngine* _fallbackRouter;

    bool _hasDefaultRoute;
    uint8_t _defaultRouteLinkId;

    TimeProviderMsFn _timeProvider;
    uint32_t _internalTickMs;

    // Feature toggles
    bool _opportunisticEnabled;
    bool _peerDiscoveryEnabled;
    bool _nameResolutionEnabled;

    uint32_t _opportunisticDefaultTtlMs;
    uint32_t _peerDiscoveryTimeoutMs;

    // Tables
    OpportunisticRouteEntry _opportunisticTable[MAX_OPPORTUNISTIC];
    PeerDiscoveryEntry      _peerTable[MAX_PEERS];
    NameResolutionEntry     _nameTable[MAX_NAME_BINDINGS];

    NameServerQueryFn _nameServerQueryFn;

    uint32_t getNowMs();

public:
    DynamicRoutingEngine(StaticRoutingEngine* fallbackRouter = nullptr,
                         TimeProviderMsFn timeProvider = nullptr);

    void setLocalEndpoint(const bpa::IpnEndpointId& localEid) override;
    const bpa::IpnEndpointId& getLocalEndpoint() const { return _localEid; }

    void setFallbackRouter(StaticRoutingEngine* router) { _fallbackRouter = router; }
    void setTimeProvider(TimeProviderMsFn fn) { _timeProvider = fn; }

    void setDefaultRoute(uint8_t linkId) {
        _defaultRouteLinkId = linkId;
        _hasDefaultRoute = true;
    }
    void clearDefaultRoute() { _hasDefaultRoute = false; }
    bool hasDefaultRoute() const { return _hasDefaultRoute; }
    uint8_t getDefaultRoute() const { return _defaultRouteLinkId; }

    // ========================================================================
    // 1. Opportunistic Routing
    // ========================================================================
    bool isOpportunisticEnabled() const { return _opportunisticEnabled; }
    void setOpportunisticEnabled(bool enabled) { _opportunisticEnabled = enabled; }

    /**
     * @brief Learns a route to sourceNode from observed incoming traffic on linkId.
     */
    bool learnRoute(uint32_t sourceNode,
                    uint8_t linkId,
                    const char* peerAddress = nullptr,
                    uint16_t peerPort = 0,
                    ClaProtocolType protocol = ClaProtocolType::UNKNOWN,
                    uint32_t ttlMs = 0);

    bool getOpportunisticRoute(uint32_t destinationNode, OpportunisticRouteEntry& outEntry) const;
    size_t getOpportunisticRouteCount() const;
    void clearOpportunisticRoutes();
    void pruneExpiredRoutes(uint32_t nowMs);

    // ========================================================================
    // 2. Peer Discovery
    // ========================================================================
    bool isPeerDiscoveryEnabled() const { return _peerDiscoveryEnabled; }
    void setPeerDiscoveryEnabled(bool enabled) { _peerDiscoveryEnabled = enabled; }

    /**
     * @brief Registers or refreshes liveness of a neighbor peer node.
     */
    bool updatePeer(uint32_t nodeId,
                    uint8_t linkId,
                    const char* peerAddress = nullptr,
                    uint16_t peerPort = 0,
                    ClaProtocolType protocol = ClaProtocolType::UNKNOWN,
                    uint32_t nowMs = 0);

    bool getPeer(uint32_t nodeId, PeerDiscoveryEntry& outPeer) const;
    size_t getActivePeerCount() const;
    void clearPeers();
    void pruneInactivePeers(uint32_t nowMs);

    // ========================================================================
    // 3. Name Resolution
    // ========================================================================
    bool isNameResolutionEnabled() const { return _nameResolutionEnabled; }
    void setNameResolutionEnabled(bool enabled) { _nameResolutionEnabled = enabled; }

    bool addNameBinding(const char* serviceName,
                        uint32_t ipnNode,
                        uint32_t ipnService,
                        const char* peerAddress = nullptr,
                        uint16_t peerPort = 0,
                        ClaProtocolType protocol = ClaProtocolType::UNKNOWN);

    bool resolveName(const char* serviceName, NameResolutionResult& outResult);
    bool resolveEndpoint(const char* eidString, bpa::IpnEndpointId& outEid);

    void setNameServerQueryCallback(NameServerQueryFn queryFn) {
        _nameServerQueryFn = queryFn;
    }
    void clearNameBindings();

    // ========================================================================
    // Lifecycle & IRoutingEngine Interface
    // ========================================================================
    void tick(uint32_t nowMs = 0);

    RouteDecision evaluate(const bpa::BundleHeader& header, uint8_t& outLinkId) override;
    RouteDecision evaluateNode(uint32_t destinationNode, uint8_t& outLinkId) override;
};

} // namespace routing
} // namespace muon

#endif // MUON_ROUTING_DYNAMIC_ROUTING_ENGINE_H
