/**
 * @file StaticRoutingEngine.cpp
 * @brief Implementation of static routing table lookups, range routing, and Kconfig integration.
 *
 * @author Alberto Soncini <alberto.soncini3@studio.unibo.it>
 * @author Supervisor: Carlo Caini <carlo.caini@unibo.it>
 * @copyright Copyright (c) 2026 Alma Mater Studiorum, University of Bologna.
 */

#include <muon/routing/StaticRoutingEngine.h>
#include <muon/common/Logger.h>

namespace muon {
namespace routing {

StaticRoutingEngine::StaticRoutingEngine()
    : _localEid({0, 0}),
      _routeCount(0),
      _hasDefaultRoute(false),
      _defaultRouteLinkId(0)
{
    clear();
}

void StaticRoutingEngine::clear() {
    for (size_t i = 0; i < MAX_ROUTES; ++i) {
        _routes[i].minNode = 0;
        _routes[i].maxNode = 0;
        _routes[i].targetLinkId = 0;
        _routes[i].isActive = false;
    }
    _routeCount = 0;
    _hasDefaultRoute = false;
    _defaultRouteLinkId = 0;
}

void StaticRoutingEngine::setLocalEndpoint(const bpa::IpnEndpointId& localEid) {
    _localEid = localEid;
}

bool StaticRoutingEngine::addRoute(uint32_t targetNode, uint8_t linkId) {
    return addRangeRoute(targetNode, targetNode, linkId);
}

bool StaticRoutingEngine::addRangeRoute(uint32_t minNode, uint32_t maxNode, uint8_t linkId) {
    if (minNode > maxNode) {
        uint32_t temp = minNode;
        minNode = maxNode;
        maxNode = temp;
    }

    // Check if an existing route with the exact same range already exists (update)
    for (size_t i = 0; i < MAX_ROUTES; ++i) {
        if (_routes[i].isActive && _routes[i].minNode == minNode && _routes[i].maxNode == maxNode) {
            _routes[i].targetLinkId = linkId;
            return true;
        }
    }

    if (_routeCount >= MAX_ROUTES) {
        return false; // Table full
    }

    // Insert in first free slot
    for (size_t i = 0; i < MAX_ROUTES; ++i) {
        if (!_routes[i].isActive) {
            _routes[i].minNode = minNode;
            _routes[i].maxNode = maxNode;
            _routes[i].targetLinkId = linkId;
            _routes[i].isActive = true;
            _routeCount++;
            return true;
        }
    }
    return false;
}

bool StaticRoutingEngine::removeRoute(uint32_t targetNode) {
    return removeRangeRoute(targetNode, targetNode);
}

bool StaticRoutingEngine::removeRangeRoute(uint32_t minNode, uint32_t maxNode) {
    if (minNode > maxNode) {
        uint32_t temp = minNode;
        minNode = maxNode;
        maxNode = temp;
    }

    for (size_t i = 0; i < MAX_ROUTES; ++i) {
        if (_routes[i].isActive && _routes[i].minNode == minNode && _routes[i].maxNode == maxNode) {
            _routes[i].isActive = false;
            _routes[i].minNode = 0;
            _routes[i].maxNode = 0;
            _routes[i].targetLinkId = 0;
            _routeCount--;
            return true;
        }
    }
    return false;
}

void StaticRoutingEngine::setDefaultRoute(uint8_t linkId) {
    _defaultRouteLinkId = linkId;
    _hasDefaultRoute = true;
}

void StaticRoutingEngine::clearDefaultRoute() {
    _hasDefaultRoute = false;
    _defaultRouteLinkId = 0;
}

size_t StaticRoutingEngine::initFromKconfig() {
    size_t loaded = 0;

#if defined(CONFIG_MUON_ROUTING_HAS_DEFAULT_LINK)
#if defined(CONFIG_MUON_ROUTING_DEFAULT_LINK_ID)
    setDefaultRoute(CONFIG_MUON_ROUTING_DEFAULT_LINK_ID);
#endif
#endif

#if defined(CONFIG_MUON_ROUTING_KCONFIG_PRECONFIG_ENABLE)
#if defined(CONFIG_MUON_ROUTING_ROUTE_1_ENABLE)
    if (addRangeRoute(CONFIG_MUON_ROUTING_ROUTE_1_MIN_NODE,
                      CONFIG_MUON_ROUTING_ROUTE_1_MAX_NODE,
                      CONFIG_MUON_ROUTING_ROUTE_1_LINK_ID)) {
        loaded++;
    }
#endif

#if defined(CONFIG_MUON_ROUTING_ROUTE_2_ENABLE)
    if (addRangeRoute(CONFIG_MUON_ROUTING_ROUTE_2_MIN_NODE,
                      CONFIG_MUON_ROUTING_ROUTE_2_MAX_NODE,
                      CONFIG_MUON_ROUTING_ROUTE_2_LINK_ID)) {
        loaded++;
    }
#endif

#if defined(CONFIG_MUON_ROUTING_ROUTE_3_ENABLE)
    if (addRangeRoute(CONFIG_MUON_ROUTING_ROUTE_3_MIN_NODE,
                      CONFIG_MUON_ROUTING_ROUTE_3_MAX_NODE,
                      CONFIG_MUON_ROUTING_ROUTE_3_LINK_ID)) {
        loaded++;
    }
#endif

#if defined(CONFIG_MUON_ROUTING_ROUTE_4_ENABLE)
    if (addRangeRoute(CONFIG_MUON_ROUTING_ROUTE_4_MIN_NODE,
                      CONFIG_MUON_ROUTING_ROUTE_4_MAX_NODE,
                      CONFIG_MUON_ROUTING_ROUTE_4_LINK_ID)) {
        loaded++;
    }
#endif

#if defined(CONFIG_MUON_ROUTING_ROUTE_5_ENABLE)
    if (addRangeRoute(CONFIG_MUON_ROUTING_ROUTE_5_MIN_NODE,
                      CONFIG_MUON_ROUTING_ROUTE_5_MAX_NODE,
                      CONFIG_MUON_ROUTING_ROUTE_5_LINK_ID)) {
        loaded++;
    }
#endif

#if defined(CONFIG_MUON_ROUTING_ROUTE_6_ENABLE)
    if (addRangeRoute(CONFIG_MUON_ROUTING_ROUTE_6_MIN_NODE,
                      CONFIG_MUON_ROUTING_ROUTE_6_MAX_NODE,
                      CONFIG_MUON_ROUTING_ROUTE_6_LINK_ID)) {
        loaded++;
    }
#endif
#endif // CONFIG_MUON_ROUTING_KCONFIG_PRECONFIG_ENABLE

    return loaded;
}

RouteDecision StaticRoutingEngine::evaluate(const bpa::BundleHeader& header, uint8_t& outLinkId) {
    // 1. Local delivery check
    if (header.destination == _localEid ||
        (header.destination.nodeNbr == _localEid.nodeNbr && _localEid.nodeNbr != 0))
    {
        return RouteDecision::DELIVER_LOCAL;
    }

    // 2. Query node routing table
    return evaluateNode(header.destination.nodeNbr, outLinkId);
}

RouteDecision StaticRoutingEngine::evaluateNode(uint32_t destinationNode, uint8_t& outLinkId) {
    MUON_LOG_STR("[Routing] Evaluating route for Dest Node ");
    MUON_LOG_U32(destinationNode);
    MUON_LOG_STR(" (Local Node: ");
    MUON_LOG_U32(_localEid.nodeNbr);
    MUON_LOG_LN(")...");

    // Local destination check
    if (destinationNode == _localEid.nodeNbr && _localEid.nodeNbr != 0) {
        MUON_LOG_LN("[Routing] -> Destination matches local node: DELIVER_LOCAL");
        return RouteDecision::DELIVER_LOCAL;
    }

    // Pass 1: Search exact routes (minNode == maxNode == destinationNode)
    for (size_t i = 0; i < MAX_ROUTES; ++i) {
        if (_routes[i].isActive &&
            _routes[i].minNode == destinationNode &&
            _routes[i].maxNode == destinationNode)
        {
            outLinkId = _routes[i].targetLinkId;
            MUON_LOG_STR("[Routing] -> Matched exact route: Dest Node ");
            MUON_LOG_U32(destinationNode);
            MUON_LOG_STR(" -> Link ID ");
            MUON_LOG_U32(outLinkId);
            MUON_LOG_LN(" (FORWARD_DIRECT)");
            return RouteDecision::FORWARD_DIRECT;
        }
    }

    // Pass 2: Search range routes (minNode <= destinationNode <= maxNode)
    for (size_t i = 0; i < MAX_ROUTES; ++i) {
        if (_routes[i].isActive &&
            destinationNode >= _routes[i].minNode &&
            destinationNode <= _routes[i].maxNode)
        {
            outLinkId = _routes[i].targetLinkId;
            MUON_LOG_STR("[Routing] -> Matched range route [");
            MUON_LOG_U32(_routes[i].minNode);
            MUON_LOG_STR("-");
            MUON_LOG_U32(_routes[i].maxNode);
            MUON_LOG_STR("]: Dest Node ");
            MUON_LOG_U32(destinationNode);
            MUON_LOG_STR(" -> Link ID ");
            MUON_LOG_U32(outLinkId);
            MUON_LOG_LN(" (FORWARD_DIRECT)");
            return RouteDecision::FORWARD_DIRECT;
        }
    }

    // Fallback to default route if configured
    if (_hasDefaultRoute) {
        outLinkId = _defaultRouteLinkId;
        MUON_LOG_STR("[Routing] -> Default route fallback: Link ID ");
        MUON_LOG_U32(outLinkId);
        MUON_LOG_LN(" (FORWARD_DIRECT)");
        return RouteDecision::FORWARD_DIRECT;
    }

    // No route found: store in custody for opportunistic forwarding
    MUON_LOG_STR("[Routing] -> No route found for Node ");
    MUON_LOG_U32(destinationNode);
    MUON_LOG_LN(": STORE_FOR_LATER");
    return RouteDecision::STORE_FOR_LATER;
}

} // namespace routing
} // namespace muon
