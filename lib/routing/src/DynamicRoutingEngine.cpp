/**
 * @file DynamicRoutingEngine.cpp
 * @brief Implementation of opportunistic routing, peer discovery, and name resolution.
 *
 * @author Alberto Soncini <alberto.soncini3@studio.unibo.it>
 * @author Supervisor: Carlo Caini <carlo.caini@unibo.it>
 * @copyright Copyright (c) 2026 Alma Mater Studiorum, University of Bologna.
 */

#include <muon/routing/DynamicRoutingEngine.h>
#include <muon/common/Logger.h>
#include <stdlib.h>

namespace muon {
namespace routing {

DynamicRoutingEngine::DynamicRoutingEngine(StaticRoutingEngine* fallbackRouter,
                                           TimeProviderMsFn timeProvider)
    : _localEid({0, 0}),
      _fallbackRouter(fallbackRouter),
      _hasDefaultRoute(false),
      _defaultRouteLinkId(0),
      _timeProvider(timeProvider),
      _internalTickMs(0),
#if defined(CONFIG_MUON_ROUTING_DYNAMIC_OPPORTUNISTIC)
      _opportunisticEnabled(true),
#else
      _opportunisticEnabled(true),
#endif
#if defined(CONFIG_MUON_ROUTING_DYNAMIC_PEER_DISCOVERY)
      _peerDiscoveryEnabled(true),
#else
      _peerDiscoveryEnabled(true),
#endif
#if defined(CONFIG_MUON_ROUTING_DYNAMIC_NAME_RESOLUTION)
      _nameResolutionEnabled(true),
#else
      _nameResolutionEnabled(true),
#endif
      _opportunisticDefaultTtlMs(CONFIG_MUON_ROUTING_OPPORTUNISTIC_DEFAULT_TTL_SEC * 1000UL),
      _peerDiscoveryTimeoutMs(CONFIG_MUON_ROUTING_PEER_DISCOVERY_TIMEOUT_SEC * 1000UL),
      _nameServerQueryFn(nullptr)
{
    clearOpportunisticRoutes();
    clearPeers();
    clearNameBindings();
}

uint32_t DynamicRoutingEngine::getNowMs() {
    if (_timeProvider) {
        return _timeProvider();
    }
    return _internalTickMs;
}

void DynamicRoutingEngine::setLocalEndpoint(const bpa::IpnEndpointId& localEid) {
    _localEid = localEid;
    if (_fallbackRouter) {
        _fallbackRouter->setLocalEndpoint(localEid);
    }
}

// ============================================================================
// 1. Opportunistic Routing Implementation
// ============================================================================

bool DynamicRoutingEngine::learnRoute(uint32_t sourceNode,
                                     uint8_t linkId,
                                     const char* peerAddress,
                                     uint16_t peerPort,
                                     ClaProtocolType protocol,
                                     uint32_t ttlMs)
{
    if (!_opportunisticEnabled || sourceNode == 0) {
        return false;
    }

    uint32_t now = getNowMs();
    uint32_t ttl = (ttlMs > 0) ? ttlMs : _opportunisticDefaultTtlMs;
    uint32_t expires = now + ttl;

    // Check if an existing entry for this node exists (update in-place)
    for (size_t i = 0; i < MAX_OPPORTUNISTIC; ++i) {
        if (_opportunisticTable[i].isActive &&
            _opportunisticTable[i].destinationNode == sourceNode)
        {
            _opportunisticTable[i].targetLinkId = linkId;
            _opportunisticTable[i].peerPort = peerPort;
            _opportunisticTable[i].protocol = protocol;
            _opportunisticTable[i].expiresAtMs = expires;
            if (peerAddress) {
                strncpy(_opportunisticTable[i].peerAddress, peerAddress, sizeof(_opportunisticTable[i].peerAddress) - 1);
                _opportunisticTable[i].peerAddress[sizeof(_opportunisticTable[i].peerAddress) - 1] = '\0';
            } else {
                _opportunisticTable[i].peerAddress[0] = '\0';
            }
            return true;
        }
    }

    // Find first inactive or expired slot
    size_t victimIdx = MAX_OPPORTUNISTIC;
    uint32_t oldestExpires = 0xFFFFFFFF;

    for (size_t i = 0; i < MAX_OPPORTUNISTIC; ++i) {
        if (!_opportunisticTable[i].isActive || now >= _opportunisticTable[i].expiresAtMs) {
            victimIdx = i;
            break;
        }
        if (_opportunisticTable[i].expiresAtMs < oldestExpires) {
            oldestExpires = _opportunisticTable[i].expiresAtMs;
            victimIdx = i;
        }
    }

    if (victimIdx < MAX_OPPORTUNISTIC) {
        _opportunisticTable[victimIdx].destinationNode = sourceNode;
        _opportunisticTable[victimIdx].targetLinkId = linkId;
        _opportunisticTable[victimIdx].peerPort = peerPort;
        _opportunisticTable[victimIdx].protocol = protocol;
        _opportunisticTable[victimIdx].expiresAtMs = expires;
        _opportunisticTable[victimIdx].isActive = true;
        if (peerAddress) {
            strncpy(_opportunisticTable[victimIdx].peerAddress, peerAddress, sizeof(_opportunisticTable[victimIdx].peerAddress) - 1);
            _opportunisticTable[victimIdx].peerAddress[sizeof(_opportunisticTable[victimIdx].peerAddress) - 1] = '\0';
        } else {
            _opportunisticTable[victimIdx].peerAddress[0] = '\0';
        }
        return true;
    }

    return false;
}

bool DynamicRoutingEngine::getOpportunisticRoute(uint32_t destinationNode,
                                                OpportunisticRouteEntry& outEntry) const
{
    if (!_opportunisticEnabled || destinationNode == 0) {
        return false;
    }

    uint32_t now = const_cast<DynamicRoutingEngine*>(this)->getNowMs();

    for (size_t i = 0; i < MAX_OPPORTUNISTIC; ++i) {
        if (_opportunisticTable[i].isActive &&
            _opportunisticTable[i].destinationNode == destinationNode &&
            now < _opportunisticTable[i].expiresAtMs)
        {
            outEntry = _opportunisticTable[i];
            return true;
        }
    }
    return false;
}

size_t DynamicRoutingEngine::getOpportunisticRouteCount() const {
    size_t count = 0;
    uint32_t now = const_cast<DynamicRoutingEngine*>(this)->getNowMs();
    for (size_t i = 0; i < MAX_OPPORTUNISTIC; ++i) {
        if (_opportunisticTable[i].isActive && now < _opportunisticTable[i].expiresAtMs) {
            count++;
        }
    }
    return count;
}

void DynamicRoutingEngine::clearOpportunisticRoutes() {
    for (size_t i = 0; i < MAX_OPPORTUNISTIC; ++i) {
        _opportunisticTable[i].destinationNode = 0;
        _opportunisticTable[i].targetLinkId = 0;
        _opportunisticTable[i].peerAddress[0] = '\0';
        _opportunisticTable[i].peerPort = 0;
        _opportunisticTable[i].protocol = ClaProtocolType::UNKNOWN;
        _opportunisticTable[i].expiresAtMs = 0;
        _opportunisticTable[i].isActive = false;
    }
}

void DynamicRoutingEngine::pruneExpiredRoutes(uint32_t nowMs) {
    for (size_t i = 0; i < MAX_OPPORTUNISTIC; ++i) {
        if (_opportunisticTable[i].isActive && nowMs >= _opportunisticTable[i].expiresAtMs) {
            _opportunisticTable[i].isActive = false;
        }
    }
}

// ============================================================================
// 2. Peer Discovery Implementation
// ============================================================================

bool DynamicRoutingEngine::updatePeer(uint32_t nodeId,
                                     uint8_t linkId,
                                     const char* peerAddress,
                                     uint16_t peerPort,
                                     ClaProtocolType protocol,
                                     uint32_t nowMs)
{
    if (!_peerDiscoveryEnabled || nodeId == 0) {
        return false;
    }

    uint32_t now = (nowMs > 0) ? nowMs : getNowMs();

    // Check if peer exists (refresh liveness)
    for (size_t i = 0; i < MAX_PEERS; ++i) {
        if (_peerTable[i].isActive && _peerTable[i].nodeId == nodeId) {
            _peerTable[i].linkId = linkId;
            _peerTable[i].peerPort = peerPort;
            _peerTable[i].protocol = protocol;
            _peerTable[i].lastSeenMs = now;
            if (peerAddress) {
                strncpy(_peerTable[i].peerAddress, peerAddress, sizeof(_peerTable[i].peerAddress) - 1);
                _peerTable[i].peerAddress[sizeof(_peerTable[i].peerAddress) - 1] = '\0';
            }
            return true;
        }
    }

    // Find free slot or expired peer slot
    size_t victimIdx = MAX_PEERS;
    uint32_t oldestSeen = 0xFFFFFFFF;

    for (size_t i = 0; i < MAX_PEERS; ++i) {
        if (!_peerTable[i].isActive || (now - _peerTable[i].lastSeenMs > _peerDiscoveryTimeoutMs)) {
            victimIdx = i;
            break;
        }
        if (_peerTable[i].lastSeenMs < oldestSeen) {
            oldestSeen = _peerTable[i].lastSeenMs;
            victimIdx = i;
        }
    }

    if (victimIdx < MAX_PEERS) {
        _peerTable[victimIdx].nodeId = nodeId;
        _peerTable[victimIdx].linkId = linkId;
        _peerTable[victimIdx].peerPort = peerPort;
        _peerTable[victimIdx].protocol = protocol;
        _peerTable[victimIdx].lastSeenMs = now;
        _peerTable[victimIdx].isActive = true;
        if (peerAddress) {
            strncpy(_peerTable[victimIdx].peerAddress, peerAddress, sizeof(_peerTable[victimIdx].peerAddress) - 1);
            _peerTable[victimIdx].peerAddress[sizeof(_peerTable[victimIdx].peerAddress) - 1] = '\0';
        } else {
            _peerTable[victimIdx].peerAddress[0] = '\0';
        }
        return true;
    }

    return false;
}

bool DynamicRoutingEngine::getPeer(uint32_t nodeId, PeerDiscoveryEntry& outPeer) const {
    if (!_peerDiscoveryEnabled || nodeId == 0) {
        return false;
    }

    uint32_t now = const_cast<DynamicRoutingEngine*>(this)->getNowMs();

    for (size_t i = 0; i < MAX_PEERS; ++i) {
        if (_peerTable[i].isActive && _peerTable[i].nodeId == nodeId) {
            if (now - _peerTable[i].lastSeenMs <= _peerDiscoveryTimeoutMs) {
                outPeer = _peerTable[i];
                return true;
            }
        }
    }
    return false;
}

size_t DynamicRoutingEngine::getActivePeerCount() const {
    size_t count = 0;
    uint32_t now = const_cast<DynamicRoutingEngine*>(this)->getNowMs();
    for (size_t i = 0; i < MAX_PEERS; ++i) {
        if (_peerTable[i].isActive && (now - _peerTable[i].lastSeenMs <= _peerDiscoveryTimeoutMs)) {
            count++;
        }
    }
    return count;
}

void DynamicRoutingEngine::clearPeers() {
    for (size_t i = 0; i < MAX_PEERS; ++i) {
        _peerTable[i].nodeId = 0;
        _peerTable[i].linkId = 0;
        _peerTable[i].peerAddress[0] = '\0';
        _peerTable[i].peerPort = 0;
        _peerTable[i].protocol = ClaProtocolType::UNKNOWN;
        _peerTable[i].lastSeenMs = 0;
        _peerTable[i].isActive = false;
    }
}

void DynamicRoutingEngine::pruneInactivePeers(uint32_t nowMs) {
    for (size_t i = 0; i < MAX_PEERS; ++i) {
        if (_peerTable[i].isActive && (nowMs - _peerTable[i].lastSeenMs > _peerDiscoveryTimeoutMs)) {
            _peerTable[i].isActive = false;
        }
    }
}

// ============================================================================
// 3. Name Resolution Implementation
// ============================================================================

bool DynamicRoutingEngine::addNameBinding(const char* serviceName,
                                         uint32_t ipnNode,
                                         uint32_t ipnService,
                                         const char* peerAddress,
                                         uint16_t peerPort,
                                         ClaProtocolType protocol)
{
    if (!_nameResolutionEnabled || !serviceName || serviceName[0] == '\0') {
        return false;
    }

    // Check existing
    for (size_t i = 0; i < MAX_NAME_BINDINGS; ++i) {
        if (_nameTable[i].isActive && strncmp(_nameTable[i].serviceName, serviceName, sizeof(_nameTable[i].serviceName)) == 0) {
            _nameTable[i].ipnNode = ipnNode;
            _nameTable[i].ipnService = ipnService;
            _nameTable[i].peerPort = peerPort;
            _nameTable[i].protocol = protocol;
            if (peerAddress) {
                strncpy(_nameTable[i].peerAddress, peerAddress, sizeof(_nameTable[i].peerAddress) - 1);
                _nameTable[i].peerAddress[sizeof(_nameTable[i].peerAddress) - 1] = '\0';
            }
            return true;
        }
    }

    // Find free slot
    for (size_t i = 0; i < MAX_NAME_BINDINGS; ++i) {
        if (!_nameTable[i].isActive) {
            strncpy(_nameTable[i].serviceName, serviceName, sizeof(_nameTable[i].serviceName) - 1);
            _nameTable[i].serviceName[sizeof(_nameTable[i].serviceName) - 1] = '\0';
            _nameTable[i].ipnNode = ipnNode;
            _nameTable[i].ipnService = ipnService;
            _nameTable[i].peerPort = peerPort;
            _nameTable[i].protocol = protocol;
            _nameTable[i].isActive = true;
            if (peerAddress) {
                strncpy(_nameTable[i].peerAddress, peerAddress, sizeof(_nameTable[i].peerAddress) - 1);
                _nameTable[i].peerAddress[sizeof(_nameTable[i].peerAddress) - 1] = '\0';
            } else {
                _nameTable[i].peerAddress[0] = '\0';
            }
            return true;
        }
    }

    return false;
}

bool DynamicRoutingEngine::resolveName(const char* serviceName, NameResolutionResult& outResult) {
    if (!_nameResolutionEnabled || !serviceName) {
        return false;
    }

    // 1. Search local bindings table
    for (size_t i = 0; i < MAX_NAME_BINDINGS; ++i) {
        if (_nameTable[i].isActive && strncmp(_nameTable[i].serviceName, serviceName, sizeof(_nameTable[i].serviceName)) == 0) {
            outResult.ipnNode = _nameTable[i].ipnNode;
            outResult.ipnService = _nameTable[i].ipnService;
            outResult.peerPort = _nameTable[i].peerPort;
            outResult.protocol = _nameTable[i].protocol;
            strncpy(outResult.peerAddress, _nameTable[i].peerAddress, sizeof(outResult.peerAddress) - 1);
            outResult.peerAddress[sizeof(outResult.peerAddress) - 1] = '\0';
            return true;
        }
    }

    // 2. Query external name server callback if configured
    if (_nameServerQueryFn) {
        if (_nameServerQueryFn(serviceName, outResult)) {
            // Cache resolution locally
            addNameBinding(serviceName, outResult.ipnNode, outResult.ipnService,
                           outResult.peerAddress, outResult.peerPort, outResult.protocol);
            return true;
        }
    }

    return false;
}

bool DynamicRoutingEngine::resolveEndpoint(const char* eidString, bpa::IpnEndpointId& outEid) {
    if (!eidString) {
        return false;
    }

    // Direct IPN scheme check: "ipn:node.service"
    if (strncmp(eidString, "ipn:", 4) == 0) {
        const char* p = eidString + 4;
        char* endp = nullptr;
        unsigned long node = strtoul(p, &endp, 10);
        if (endp && *endp == '.') {
            unsigned long service = strtoul(endp + 1, nullptr, 10);
            outEid.nodeNbr = static_cast<uint32_t>(node);
            outEid.serviceNbr = static_cast<uint32_t>(service);
            return true;
        }
    }

    // Check service name resolution
    NameResolutionResult result = {};
    if (resolveName(eidString, result)) {
        outEid.nodeNbr = result.ipnNode;
        outEid.serviceNbr = result.ipnService;
        return true;
    }

    return false;
}

void DynamicRoutingEngine::clearNameBindings() {
    for (size_t i = 0; i < MAX_NAME_BINDINGS; ++i) {
        _nameTable[i].serviceName[0] = '\0';
        _nameTable[i].ipnNode = 0;
        _nameTable[i].ipnService = 0;
        _nameTable[i].peerAddress[0] = '\0';
        _nameTable[i].peerPort = 0;
        _nameTable[i].protocol = ClaProtocolType::UNKNOWN;
        _nameTable[i].isActive = false;
    }
}

// ============================================================================
// Lifecycle & Evaluation
// ============================================================================

void DynamicRoutingEngine::tick(uint32_t nowMs) {
    if (nowMs == 0) {
        _internalTickMs += 10;
        nowMs = getNowMs();
    } else {
        _internalTickMs = nowMs;
    }

    if (_opportunisticEnabled) {
        pruneExpiredRoutes(nowMs);
    }
    if (_peerDiscoveryEnabled) {
        pruneInactivePeers(nowMs);
    }
}

RouteDecision DynamicRoutingEngine::evaluate(const bpa::BundleHeader& header, uint8_t& outLinkId) {
    if (header.destination == _localEid ||
        (header.destination.nodeNbr == _localEid.nodeNbr && _localEid.nodeNbr != 0))
    {
        return RouteDecision::DELIVER_LOCAL;
    }

    return evaluateNode(header.destination.nodeNbr, outLinkId);
}

RouteDecision DynamicRoutingEngine::evaluateNode(uint32_t destinationNode, uint8_t& outLinkId) {
    // 1. Local delivery check
    if (destinationNode == _localEid.nodeNbr && _localEid.nodeNbr != 0) {
        return RouteDecision::DELIVER_LOCAL;
    }

    uint32_t now = getNowMs();

    // 2. Opportunistic routing check (highest priority dynamic route)
    if (_opportunisticEnabled) {
        for (size_t i = 0; i < MAX_OPPORTUNISTIC; ++i) {
            if (_opportunisticTable[i].isActive &&
                _opportunisticTable[i].destinationNode == destinationNode &&
                now < _opportunisticTable[i].expiresAtMs)
            {
                outLinkId = _opportunisticTable[i].targetLinkId;
                MUON_LOG_STR("[DynamicRouting] -> Matched opportunistic route: Dest Node ");
                MUON_LOG_U32(destinationNode);
                MUON_LOG_STR(" -> Link ID ");
                MUON_LOG_U32(outLinkId);
                MUON_LOG_LN(" (FORWARD_DIRECT)");
                return RouteDecision::FORWARD_DIRECT;
            }
        }
    }

    // 3. Peer discovery check (active directly reachable neighbor)
    if (_peerDiscoveryEnabled) {
        for (size_t i = 0; i < MAX_PEERS; ++i) {
            if (_peerTable[i].isActive &&
                _peerTable[i].nodeId == destinationNode &&
                (now - _peerTable[i].lastSeenMs <= _peerDiscoveryTimeoutMs))
            {
                outLinkId = _peerTable[i].linkId;
                MUON_LOG_STR("[DynamicRouting] -> Matched active peer: Dest Node ");
                MUON_LOG_U32(destinationNode);
                MUON_LOG_STR(" -> Link ID ");
                MUON_LOG_U32(outLinkId);
                MUON_LOG_LN(" (FORWARD_DIRECT)");
                return RouteDecision::FORWARD_DIRECT;
            }
        }
    }

    // 4. Fallback Static Router check (deterministic tables & ranges)
    if (_fallbackRouter) {
        RouteDecision dec = _fallbackRouter->evaluateNode(destinationNode, outLinkId);
        if (dec != RouteDecision::STORE_FOR_LATER && dec != RouteDecision::DROP) {
            return dec;
        }
    }

    // 5. Default Route Gateway fallback
    if (_hasDefaultRoute) {
        outLinkId = _defaultRouteLinkId;
        MUON_LOG_STR("[DynamicRouting] -> Default route fallback: Link ID ");
        MUON_LOG_U32(outLinkId);
        MUON_LOG_LN(" (FORWARD_DIRECT)");
        return RouteDecision::FORWARD_DIRECT;
    }

    // 6. No route available
    return RouteDecision::STORE_FOR_LATER;
}

} // namespace routing
} // namespace muon
