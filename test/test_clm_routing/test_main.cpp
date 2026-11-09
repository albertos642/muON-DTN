/**
 * @file test_main.cpp
 * @brief Unit tests for Convergence Layer Manager and Static Routing Engine.
 *
 * @author Alberto Soncini <alberto.soncini3@studio.unibo.it>
 * @author Supervisor: Carlo Caini <carlo.caini@unibo.it>
 * @copyright Copyright (c) 2026 Alma Mater Studiorum, University of Bologna.
 */

#include <unity.h>
#include <stdint.h>
#include <string.h>

#include <ggg/system/SystemBus.h>
#include <ggg/hal/IStorage.h>
#include <ggg/hal/RamStorage.h>

#include <muon/bpa/BundleTypes.h>
#include <muon/bpa/MuonEvents.h>
#include <muon/bpa/StorageStream.h>
#include <muon/bpa/CBORSerializer.h>

#include <muon/clm/IConvergenceLayer.h>
#include <muon/clm/ConvergenceLayerManager.h>
#include <muon/routing/IRoutingEngine.h>
#include <muon/routing/StaticRoutingEngine.h>
#include <muon/routing/DynamicRoutingEngine.h>

using namespace muon::bpa;
using namespace muon::events;
using namespace muon::clm;
using namespace muon::routing;

// ============================================================================
// Mock Convergence Layer Adapter
// ============================================================================

class MockConvergenceLayer : public IConvergenceLayer {
public:
    uint8_t linkId;
    ggg::hal::StorageHandle_t lastTransmittedHandle;
    uint8_t lastQos;
    size_t transmitCount;
    size_t tickCount;
    uint32_t lastDestNode;
    bool acceptTx;

    explicit MockConvergenceLayer(uint8_t id, bool accept = true)
        : linkId(id),
          lastTransmittedHandle(GGG_INVALID_HANDLE),
          lastQos(0),
          transmitCount(0),
          tickCount(0),
          lastDestNode(0),
          acceptTx(accept)
    {
    }

    uint8_t getLinkId() const override {
        return linkId;
    }

    bool transmitBundle(ggg::hal::StorageHandle_t bundleHandle, uint8_t qos, uint32_t destNode = 0) override {
        if (!acceptTx) {
            return false;
        }
        lastTransmittedHandle = bundleHandle;
        lastQos = qos;
        lastDestNode = destNode;
        transmitCount++;
        return true;
    }

    void tick() override {
        tickCount++;
    }

    void reset() {
        lastTransmittedHandle = GGG_INVALID_HANDLE;
        lastQos = 0;
        transmitCount = 0;
        tickCount = 0;
    }
};

void setUp(void) {}
void tearDown(void) {}

// ============================================================================
// 1. Static Routing Engine Tests
// ============================================================================

void test_static_routing_explicit_and_updates(void) {
    StaticRoutingEngine router;
    router.setLocalEndpoint({ 1, 1 });

    TEST_ASSERT_EQUAL_size_t(0, router.getRouteCount());
    TEST_ASSERT_EQUAL_size_t(StaticRoutingEngine::MAX_ROUTES, router.getCapacity());

    // Add explicit routes
    TEST_ASSERT_TRUE(router.addRoute(10, 1));
    TEST_ASSERT_TRUE(router.addRoute(20, 2));
    TEST_ASSERT_EQUAL_size_t(2, router.getRouteCount());

    uint8_t outLink = 0;
    TEST_ASSERT_EQUAL_INT(static_cast<int>(RouteDecision::FORWARD_DIRECT),
                          static_cast<int>(router.evaluateNode(10, outLink)));
    TEST_ASSERT_EQUAL_UINT8(1, outLink);

    TEST_ASSERT_EQUAL_INT(static_cast<int>(RouteDecision::FORWARD_DIRECT),
                          static_cast<int>(router.evaluateNode(20, outLink)));
    TEST_ASSERT_EQUAL_UINT8(2, outLink);

    // Update existing route (Node 10 -> Link 3)
    TEST_ASSERT_TRUE(router.addRoute(10, 3));
    TEST_ASSERT_EQUAL_size_t(2, router.getRouteCount()); // Count shouldn't increase
    TEST_ASSERT_EQUAL_INT(static_cast<int>(RouteDecision::FORWARD_DIRECT),
                          static_cast<int>(router.evaluateNode(10, outLink)));
    TEST_ASSERT_EQUAL_UINT8(3, outLink);

    // Remove route
    TEST_ASSERT_TRUE(router.removeRoute(10));
    TEST_ASSERT_EQUAL_size_t(1, router.getRouteCount());

    // Unknown route without default -> STORE_FOR_LATER
    TEST_ASSERT_EQUAL_INT(static_cast<int>(RouteDecision::STORE_FOR_LATER),
                          static_cast<int>(router.evaluateNode(10, outLink)));
}

void test_static_routing_default_fallback(void) {
    StaticRoutingEngine router;
    router.setLocalEndpoint({ 1, 1 });

    router.addRoute(100, 1);

    // No default route initially
    TEST_ASSERT_FALSE(router.hasDefaultRoute());
    uint8_t outLink = 0;
    TEST_ASSERT_EQUAL_INT(static_cast<int>(RouteDecision::STORE_FOR_LATER),
                          static_cast<int>(router.evaluateNode(999, outLink)));

    // Set default route -> Link 5
    router.setDefaultRoute(5);
    TEST_ASSERT_TRUE(router.hasDefaultRoute());
    TEST_ASSERT_EQUAL_UINT8(5, router.getDefaultRoute());

    TEST_ASSERT_EQUAL_INT(static_cast<int>(RouteDecision::FORWARD_DIRECT),
                          static_cast<int>(router.evaluateNode(999, outLink)));
    TEST_ASSERT_EQUAL_UINT8(5, outLink);

    // Explicit route takes precedence over default
    TEST_ASSERT_EQUAL_INT(static_cast<int>(RouteDecision::FORWARD_DIRECT),
                          static_cast<int>(router.evaluateNode(100, outLink)));
    TEST_ASSERT_EQUAL_UINT8(1, outLink);

    // Clear default route
    router.clearDefaultRoute();
    TEST_ASSERT_FALSE(router.hasDefaultRoute());
    TEST_ASSERT_EQUAL_INT(static_cast<int>(RouteDecision::STORE_FOR_LATER),
                          static_cast<int>(router.evaluateNode(999, outLink)));
}

void test_static_routing_local_delivery(void) {
    StaticRoutingEngine router;
    router.setLocalEndpoint({ 1, 1 });

    // Header addressed to this node
    BundleHeader localHeader;
    localHeader.destination = { 1, 1 };
    uint8_t outLink = 0;

    TEST_ASSERT_EQUAL_INT(static_cast<int>(RouteDecision::DELIVER_LOCAL),
                          static_cast<int>(router.evaluate(localHeader, outLink)));

    // Node 1 evaluateNode directly
    TEST_ASSERT_EQUAL_INT(static_cast<int>(RouteDecision::DELIVER_LOCAL),
                          static_cast<int>(router.evaluateNode(1, outLink)));
}

// ============================================================================
// 2. Convergence Layer Manager (CLM) Tests
// ============================================================================

void test_clm_adapter_registration(void) {
    ConvergenceLayerManager clm;
    TEST_ASSERT_EQUAL_size_t(0, clm.getAdapterCount());
    TEST_ASSERT_EQUAL_size_t(ConvergenceLayerManager::MAX_ADAPTERS, clm.getCapacity());

    MockConvergenceLayer cla1(1);
    MockConvergenceLayer cla2(2);

    // Register adapter 1 and 2
    TEST_ASSERT_TRUE(clm.registerAdapter(&cla1));
    TEST_ASSERT_TRUE(clm.registerAdapter(&cla2));
    TEST_ASSERT_EQUAL_size_t(2, clm.getAdapterCount());

    TEST_ASSERT_EQUAL_PTR(&cla1, clm.getAdapter(1));
    TEST_ASSERT_EQUAL_PTR(&cla2, clm.getAdapter(2));
    TEST_ASSERT_NULL(clm.getAdapter(3));

    // Reject duplicate link ID
    MockConvergenceLayer duplicateCla(1);
    TEST_ASSERT_FALSE(clm.registerAdapter(&duplicateCla));

    // Unregister
    TEST_ASSERT_TRUE(clm.unregisterAdapter(1));
    TEST_ASSERT_EQUAL_size_t(1, clm.getAdapterCount());
    TEST_ASSERT_NULL(clm.getAdapter(1));
    TEST_ASSERT_EQUAL_PTR(&cla2, clm.getAdapter(2));
}

void test_clm_direct_transmit(void) {
    ConvergenceLayerManager clm;
    MockConvergenceLayer cla(3);
    TEST_ASSERT_TRUE(clm.registerAdapter(&cla));

    ggg::hal::StorageHandle_t testHandle = 0x0123;
    uint8_t testQos = 1;

    // Successful transmit
    TEST_ASSERT_TRUE(clm.transmit(3, testHandle, testQos));
    TEST_ASSERT_EQUAL_size_t(1, cla.transmitCount);
    TEST_ASSERT_EQUAL_UINT16(testHandle, cla.lastTransmittedHandle);
    TEST_ASSERT_EQUAL_UINT8(testQos, cla.lastQos);

    // Transmit on non-existent link
    TEST_ASSERT_FALSE(clm.transmit(99, testHandle, testQos));

    // Transmit invalid handle
    TEST_ASSERT_FALSE(clm.transmit(3, GGG_INVALID_HANDLE, testQos));
}

void test_clm_tick_all(void) {
    ConvergenceLayerManager clm;
    MockConvergenceLayer cla1(1);
    MockConvergenceLayer cla2(2);

    TEST_ASSERT_TRUE(clm.registerAdapter(&cla1));
    TEST_ASSERT_TRUE(clm.registerAdapter(&cla2));

    TEST_ASSERT_EQUAL_size_t(0, cla1.tickCount);
    TEST_ASSERT_EQUAL_size_t(0, cla2.tickCount);

    clm.tickAll();

    TEST_ASSERT_EQUAL_size_t(1, cla1.tickCount);
    TEST_ASSERT_EQUAL_size_t(1, cla2.tickCount);

    clm.tickAll();

    TEST_ASSERT_EQUAL_size_t(2, cla1.tickCount);
    TEST_ASSERT_EQUAL_size_t(2, cla2.tickCount);
}

// ============================================================================
// 3. SystemBus Event-Driven Routing & Transmission Integration Tests
// ============================================================================

void test_clm_route_req_event_routing(void) {
    ggg::system::SystemBus& bus = ggg::system::SystemBus::getInstance();
    bus.reset();

    ggg::hal::RamStorage storage;
    StaticRoutingEngine router;
    router.setLocalEndpoint({ 1, 1 });
    router.addRoute(42, 2); // Destination Node 42 routes to Link 2

    ConvergenceLayerManager clm(&router, &storage);
    TEST_ASSERT_TRUE(clm.init()); // Subscribe to SystemBus

    MockConvergenceLayer cla1(1);
    MockConvergenceLayer cla2(2);
    TEST_ASSERT_TRUE(clm.registerAdapter(&cla1));
    TEST_ASSERT_TRUE(clm.registerAdapter(&cla2));

    // Create a bundle in storage addressed to node 42
    BundleHeader header;
    header.version = 7;
    header.destination = { 42, 1 };
    header.source = { 1, 1 };
    header.reportTo = { 1, 1 };
    header.creationTimestamp = 5000;
    header.lifetime = 600;
    header.setPriority(2); // QoS 2

    const char* payload = "ROUTED_BUNDLE";
    size_t payloadLen = strlen(payload);

    StorageOutputStream outStream(storage, payloadLen + 64);
    TEST_ASSERT_TRUE(CBORSerializer::serializeBundle(header, (const uint8_t*)payload, payloadLen, outStream));
    ggg::hal::StorageHandle_t bundleHandle = outStream.commit();
    TEST_ASSERT_NOT_EQUAL(GGG_INVALID_HANDLE, bundleHandle);

    // Publish MUON_EVT_ROUTE_REQ from BPA
    ggg::system::SystemEvent routeEv = {};
    routeEv.type = MUON_EVT_ROUTE_REQ;
    routeEv.priority = 2;
    routeEv.payload.u32[0] = bundleHandle;
    routeEv.payload.u32[1] = 0; // Trigger routing engine lookup

    TEST_ASSERT_TRUE(bus.publish(routeEv));
    TEST_ASSERT_EQUAL_size_t(1, bus.getPendingCount());

    // Dispatch event to CLM
    TEST_ASSERT_TRUE(bus.dispatchOne());

    // Verify Link 2 received the bundle, while Link 1 did not
    TEST_ASSERT_EQUAL_size_t(0, cla1.transmitCount);
    TEST_ASSERT_EQUAL_size_t(1, cla2.transmitCount);
    TEST_ASSERT_EQUAL_UINT16(bundleHandle, cla2.lastTransmittedHandle);
    TEST_ASSERT_EQUAL_UINT8(2, cla2.lastQos);

    TEST_ASSERT_TRUE(storage.deleteRecord(bundleHandle));
}

void test_clm_route_req_explicit_link(void) {
    ggg::system::SystemBus& bus = ggg::system::SystemBus::getInstance();
    bus.reset();

    ConvergenceLayerManager clm(nullptr, nullptr);
    TEST_ASSERT_TRUE(clm.init());

    MockConvergenceLayer cla1(1);
    MockConvergenceLayer cla2(2);
    TEST_ASSERT_TRUE(clm.registerAdapter(&cla1));
    TEST_ASSERT_TRUE(clm.registerAdapter(&cla2));

    ggg::hal::StorageHandle_t handle = 0xABCD;

    // Publish MUON_EVT_ROUTE_REQ with explicit link ID = 1 in payload.u32[1]
    ggg::system::SystemEvent ev = {};
    ev.type = MUON_EVT_ROUTE_REQ;
    ev.priority = 1;
    ev.payload.u32[0] = handle;
    ev.payload.u32[1] = 1; // Explicit linkId = 1

    TEST_ASSERT_TRUE(bus.publish(ev));
    TEST_ASSERT_TRUE(bus.dispatchOne());

    TEST_ASSERT_EQUAL_size_t(1, cla1.transmitCount);
    TEST_ASSERT_EQUAL_UINT16(handle, cla1.lastTransmittedHandle);
    TEST_ASSERT_EQUAL_size_t(0, cla2.transmitCount);
}

// ============================================================================
// 3. Static Range Routing & Kconfig Pre-Configuration Tests
// ============================================================================

void test_static_routing_range_and_exact(void) {
    StaticRoutingEngine router;
    router.setLocalEndpoint({ 1, 1 });

    // Add range route [10, 50] -> Link 2
    TEST_ASSERT_TRUE(router.addRangeRoute(10, 50, 2));

    uint8_t outLink = 0;
    // Boundary and internal checks
    TEST_ASSERT_EQUAL_INT(static_cast<int>(RouteDecision::FORWARD_DIRECT),
                          static_cast<int>(router.evaluateNode(10, outLink)));
    TEST_ASSERT_EQUAL_UINT8(2, outLink);

    TEST_ASSERT_EQUAL_INT(static_cast<int>(RouteDecision::FORWARD_DIRECT),
                          static_cast<int>(router.evaluateNode(25, outLink)));
    TEST_ASSERT_EQUAL_UINT8(2, outLink);

    TEST_ASSERT_EQUAL_INT(static_cast<int>(RouteDecision::FORWARD_DIRECT),
                          static_cast<int>(router.evaluateNode(50, outLink)));
    TEST_ASSERT_EQUAL_UINT8(2, outLink);

    // Outside bounds -> STORE_FOR_LATER
    TEST_ASSERT_EQUAL_INT(static_cast<int>(RouteDecision::STORE_FOR_LATER),
                          static_cast<int>(router.evaluateNode(9, outLink)));
    TEST_ASSERT_EQUAL_INT(static_cast<int>(RouteDecision::STORE_FOR_LATER),
                          static_cast<int>(router.evaluateNode(51, outLink)));

    // Specific exact route override (Node 25 -> Link 3)
    TEST_ASSERT_TRUE(router.addRoute(25, 3));
    TEST_ASSERT_EQUAL_INT(static_cast<int>(RouteDecision::FORWARD_DIRECT),
                          static_cast<int>(router.evaluateNode(25, outLink)));
    TEST_ASSERT_EQUAL_UINT8(3, outLink); // Exact match must take precedence!

    // Other nodes in the range still route to Link 2
    TEST_ASSERT_EQUAL_INT(static_cast<int>(RouteDecision::FORWARD_DIRECT),
                          static_cast<int>(router.evaluateNode(24, outLink)));
    TEST_ASSERT_EQUAL_UINT8(2, outLink);

    // Remove range route
    TEST_ASSERT_TRUE(router.removeRangeRoute(10, 50));
    TEST_ASSERT_EQUAL_INT(static_cast<int>(RouteDecision::STORE_FOR_LATER),
                          static_cast<int>(router.evaluateNode(24, outLink)));
    // Exact route to 25 still exists
    TEST_ASSERT_EQUAL_INT(static_cast<int>(RouteDecision::FORWARD_DIRECT),
                          static_cast<int>(router.evaluateNode(25, outLink)));
    TEST_ASSERT_EQUAL_UINT8(3, outLink);
}

void test_static_routing_kconfig_init(void) {
    StaticRoutingEngine router;
    size_t loaded = router.initFromKconfig();
    // Default Kconfig has at least default route or routes
    if (router.hasDefaultRoute()) {
        uint8_t outLink = 0;
        TEST_ASSERT_EQUAL_INT(static_cast<int>(RouteDecision::FORWARD_DIRECT),
                              static_cast<int>(router.evaluateNode(99999, outLink)));
        TEST_ASSERT_EQUAL_UINT8(router.getDefaultRoute(), outLink);
    }
    (void)loaded;
}

// ============================================================================
// 4. Dynamic Routing Engine Tests
// ============================================================================

static uint32_t s_mockTimeMs = 1000;
static uint32_t mockTimeProvider() {
    return s_mockTimeMs;
}

void test_dynamic_routing_opportunistic(void) {
    s_mockTimeMs = 1000;
    DynamicRoutingEngine dynamicRouter(nullptr, mockTimeProvider);
    dynamicRouter.setLocalEndpoint({ 2, 1 });

    uint8_t outLink = 0;
    // Before learning: no route
    TEST_ASSERT_EQUAL_INT(static_cast<int>(RouteDecision::STORE_FOR_LATER),
                          static_cast<int>(dynamicRouter.evaluateNode(100, outLink)));

    // Learn route to Node 100 via Link 1 with TTL = 5000 ms
    TEST_ASSERT_TRUE(dynamicRouter.learnRoute(100, 1, "192.168.1.50", 4556, ClaProtocolType::UDP, 5000));
    TEST_ASSERT_EQUAL_size_t(1, dynamicRouter.getOpportunisticRouteCount());

    OpportunisticRouteEntry entry = {};
    TEST_ASSERT_TRUE(dynamicRouter.getOpportunisticRoute(100, entry));
    TEST_ASSERT_EQUAL_UINT32(100, entry.destinationNode);
    TEST_ASSERT_EQUAL_UINT8(1, entry.targetLinkId);
    TEST_ASSERT_EQUAL_STRING("192.168.1.50", entry.peerAddress);
    TEST_ASSERT_EQUAL_UINT16(4556, entry.peerPort);
    TEST_ASSERT_EQUAL_INT(static_cast<int>(ClaProtocolType::UDP), static_cast<int>(entry.protocol));

    // Evaluate: must forward to Link 1
    TEST_ASSERT_EQUAL_INT(static_cast<int>(RouteDecision::FORWARD_DIRECT),
                          static_cast<int>(dynamicRouter.evaluateNode(100, outLink)));
    TEST_ASSERT_EQUAL_UINT8(1, outLink);

    // Advance time past TTL (now = 7000ms > 1000 + 5000)
    s_mockTimeMs = 7000;
    dynamicRouter.tick(s_mockTimeMs);

    TEST_ASSERT_EQUAL_size_t(0, dynamicRouter.getOpportunisticRouteCount());
    TEST_ASSERT_EQUAL_INT(static_cast<int>(RouteDecision::STORE_FOR_LATER),
                          static_cast<int>(dynamicRouter.evaluateNode(100, outLink)));

    // Test feature toggle disable
    s_mockTimeMs = 8000;
    TEST_ASSERT_TRUE(dynamicRouter.learnRoute(100, 1, nullptr, 0, ClaProtocolType::UNKNOWN, 5000));
    dynamicRouter.setOpportunisticEnabled(false);
    TEST_ASSERT_EQUAL_INT(static_cast<int>(RouteDecision::STORE_FOR_LATER),
                          static_cast<int>(dynamicRouter.evaluateNode(100, outLink)));
}

void test_dynamic_routing_peer_discovery(void) {
    s_mockTimeMs = 1000;
    DynamicRoutingEngine dynamicRouter(nullptr, mockTimeProvider);
    dynamicRouter.setLocalEndpoint({ 2, 1 });

    // Discover peer Node 200 on Link 2
    TEST_ASSERT_TRUE(dynamicRouter.updatePeer(200, 2, "10.0.0.1", 4556, ClaProtocolType::TCP_V4, s_mockTimeMs));
    TEST_ASSERT_EQUAL_size_t(1, dynamicRouter.getActivePeerCount());

    PeerDiscoveryEntry peer = {};
    TEST_ASSERT_TRUE(dynamicRouter.getPeer(200, peer));
    TEST_ASSERT_EQUAL_UINT32(200, peer.nodeId);
    TEST_ASSERT_EQUAL_UINT8(2, peer.linkId);
    TEST_ASSERT_EQUAL_STRING("10.0.0.1", peer.peerAddress);

    uint8_t outLink = 0;
    TEST_ASSERT_EQUAL_INT(static_cast<int>(RouteDecision::FORWARD_DIRECT),
                          static_cast<int>(dynamicRouter.evaluateNode(200, outLink)));
    TEST_ASSERT_EQUAL_UINT8(2, outLink);

    // Advance time past default peer discovery timeout (60 seconds)
    s_mockTimeMs += 65000;
    dynamicRouter.tick(s_mockTimeMs);

    TEST_ASSERT_EQUAL_size_t(0, dynamicRouter.getActivePeerCount());
    TEST_ASSERT_EQUAL_INT(static_cast<int>(RouteDecision::STORE_FOR_LATER),
                          static_cast<int>(dynamicRouter.evaluateNode(200, outLink)));
}

void test_dynamic_routing_name_resolution(void) {
    DynamicRoutingEngine dynamicRouter;

    // Add local name bindings
    TEST_ASSERT_TRUE(dynamicRouter.addNameBinding("sensor-bme280", 1, 1, "192.168.1.10", 4556, ClaProtocolType::UDP));
    TEST_ASSERT_TRUE(dynamicRouter.addNameBinding("actuator-led", 1, 2, "192.168.1.10", 4556, ClaProtocolType::UDP));

    NameResolutionResult res = {};
    TEST_ASSERT_TRUE(dynamicRouter.resolveName("sensor-bme280", res));
    TEST_ASSERT_EQUAL_UINT32(1, res.ipnNode);
    TEST_ASSERT_EQUAL_UINT32(1, res.ipnService);
    TEST_ASSERT_EQUAL_STRING("192.168.1.10", res.peerAddress);

    // Endpoint parsing tests
    IpnEndpointId eid = {};
    TEST_ASSERT_TRUE(dynamicRouter.resolveEndpoint("ipn:3.1", eid));
    TEST_ASSERT_EQUAL_UINT32(3, eid.nodeNbr);
    TEST_ASSERT_EQUAL_UINT32(1, eid.serviceNbr);

    TEST_ASSERT_TRUE(dynamicRouter.resolveEndpoint("sensor-bme280", eid));
    TEST_ASSERT_EQUAL_UINT32(1, eid.nodeNbr);
    TEST_ASSERT_EQUAL_UINT32(1, eid.serviceNbr);

    // External name server query callback
    dynamicRouter.setNameServerQueryCallback([](const char* name, NameResolutionResult& out) -> bool {
        if (strcmp(name, "remote-pwg") == 0) {
            out.ipnNode = 268484800;
            out.ipnService = 1;
            strncpy(out.peerAddress, "dtn.ipnsig.org", sizeof(out.peerAddress) - 1);
            out.peerPort = 4556;
            out.protocol = ClaProtocolType::TCP_V4;
            return true;
        }
        return false;
    });

    TEST_ASSERT_TRUE(dynamicRouter.resolveName("remote-pwg", res));
    TEST_ASSERT_EQUAL_UINT32(268484800, res.ipnNode);
    TEST_ASSERT_EQUAL_STRING("dtn.ipnsig.org", res.peerAddress);
}

void test_dynamic_routing_hierarchy(void) {
    s_mockTimeMs = 1000;
    StaticRoutingEngine staticRouter;
    staticRouter.setLocalEndpoint({ 2, 1 });
    staticRouter.addRoute(300, 1); // Static route: 300 -> Link 1

    DynamicRoutingEngine dynamicRouter(&staticRouter, mockTimeProvider);
    dynamicRouter.setLocalEndpoint({ 2, 1 });
    dynamicRouter.setDefaultRoute(5); // Default route -> Link 5

    uint8_t outLink = 0;

    // 1. Static fallback test
    TEST_ASSERT_EQUAL_INT(static_cast<int>(RouteDecision::FORWARD_DIRECT),
                          static_cast<int>(dynamicRouter.evaluateNode(300, outLink)));
    TEST_ASSERT_EQUAL_UINT8(1, outLink); // Matches static router

    // 2. Opportunistic route priority over static router
    dynamicRouter.learnRoute(300, 2, "10.0.0.5", 4556, ClaProtocolType::TCP_V4, 5000);
    TEST_ASSERT_EQUAL_INT(static_cast<int>(RouteDecision::FORWARD_DIRECT),
                          static_cast<int>(dynamicRouter.evaluateNode(300, outLink)));
    TEST_ASSERT_EQUAL_UINT8(2, outLink); // Opportunistic takes precedence over static!

    // 3. Fallback to default route for unrouted node
    TEST_ASSERT_EQUAL_INT(static_cast<int>(RouteDecision::FORWARD_DIRECT),
                          static_cast<int>(dynamicRouter.evaluateNode(999, outLink)));
    TEST_ASSERT_EQUAL_UINT8(5, outLink); // Default route
}

// ============================================================================
// Main Unity Test Runner
// ============================================================================

int main(int argc, char **argv) {
    (void)argc;
    (void)argv;
    UNITY_BEGIN();

    RUN_TEST(test_static_routing_explicit_and_updates);
    RUN_TEST(test_static_routing_default_fallback);
    RUN_TEST(test_static_routing_local_delivery);
    RUN_TEST(test_clm_adapter_registration);
    RUN_TEST(test_clm_direct_transmit);
    RUN_TEST(test_clm_tick_all);
    RUN_TEST(test_clm_route_req_event_routing);
    RUN_TEST(test_clm_route_req_explicit_link);
    RUN_TEST(test_static_routing_range_and_exact);
    RUN_TEST(test_static_routing_kconfig_init);
    RUN_TEST(test_dynamic_routing_opportunistic);
    RUN_TEST(test_dynamic_routing_peer_discovery);
    RUN_TEST(test_dynamic_routing_name_resolution);
    RUN_TEST(test_dynamic_routing_hierarchy);

    return UNITY_END();
}
