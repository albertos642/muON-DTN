/**
 * @file test_main.cpp
 * @brief Unit tests for UDPCL (RFC 7122) and polymorphic UDP dialect architecture.
 *
 * @author Alberto Soncini <alberto.soncini3@studio.unibo.it>
 * @author Supervisor: Carlo Caini <carlo.caini@unibo.it>
 * @copyright Copyright (c) 2026 Alma Mater Studiorum, University of Bologna.
 */

#include <unity.h>
#include <string.h>

#include <ggg/system/SystemBus.h>
#include <ggg/hal/RamStorage.h>

#include <muon/bpa/MuonEvents.h>
#include <muon/bpa/BundleAgent.h>
#include <muon/bpa/BundleMetadataTable.h>
#include <muon/bpa/CBORSerializer.h>
#include <muon/clm/ConvergenceLayerManager.h>
#include <muon/routing/StaticRoutingEngine.h>

#include <muon/net/SocketCommon.h>
#include <muon/net/UdpSocket.h>
#include <muon/udpcl/IUdpDialect.h>
#include <muon/udpcl/Rfc7122Dialect.h>
#include <muon/udpcl/UdpConvergenceLayer.h>

using namespace ggg::system;
using namespace ggg::hal;
using namespace muon::bpa;
using namespace muon::events;
using namespace muon::clm;
using namespace muon::routing;
using namespace muon::net;
using namespace muon::udpcl;

static RamStorage s_storageA;
static RamStorage s_storageB;

static uint32_t s_mockTimeMs = 1000;
static uint32_t getMockTime() {
    return s_mockTimeMs;
}

// Global Event Tracking for tests
static bool s_seenRxReady = false;
static StorageHandle_t s_lastRxHandle = GGG_INVALID_HANDLE;
static uint8_t s_lastRxLink = 0;
static bool s_seenTxSuccess = false;
static StorageHandle_t s_lastTxSuccessHandle = GGG_INVALID_HANDLE;
static bool s_seenTxFailure = false;

class TestEventListener : public IEventListener {
public:
    void onEvent(const SystemEvent& event) override {
        if (event.type == MUON_EVT_RX_READY) {
            s_seenRxReady = true;
            s_lastRxHandle = static_cast<StorageHandle_t>(event.payload.u32[0]);
            s_lastRxLink = event.source;
        } else if (event.type == MUON_EVT_TX_SUCCESS) {
            s_seenTxSuccess = true;
            s_lastTxSuccessHandle = static_cast<StorageHandle_t>(event.payload.u32[0]);
        } else if (event.type == MUON_EVT_TX_FAILURE) {
            s_seenTxFailure = true;
        }
    }
};

static TestEventListener s_listener;

static void resetEventTracker() {
    s_seenRxReady = false;
    s_lastRxHandle = GGG_INVALID_HANDLE;
    s_lastRxLink = 0;
    s_seenTxSuccess = false;
    s_lastTxSuccessHandle = GGG_INVALID_HANDLE;
    s_seenTxFailure = false;
}

static void dispatchAllEvents() {
    while (SystemBus::getInstance().dispatchOne()) {}
}

void setUp(void) {
    initNetworkSubsystem();
    SystemBus::getInstance().reset();
    SystemBus::getInstance().subscribe(&s_listener);
    s_storageA.clear();
    s_storageB.clear();
    s_mockTimeMs = 1000;
    resetEventTracker();
}

void tearDown(void) {
}

/**
 * @brief Test RFC 7122 Dialect keep-alive generation and detection.
 */
void test_rfc7122_keepalive(void) {
    Rfc7122Dialect dialect;
    TEST_ASSERT_EQUAL(UdpDialectType::RFC7122, dialect.getType());

    uint8_t buffer[16] = { 0xFF };
    size_t written = dialect.makeKeepalive(buffer, sizeof(buffer));
    TEST_ASSERT_EQUAL(4, written);

    // Verify exactly 4 octets of zero (RFC 7122 Section 3.4)
    TEST_ASSERT_EQUAL_UINT8(0x00, buffer[0]);
    TEST_ASSERT_EQUAL_UINT8(0x00, buffer[1]);
    TEST_ASSERT_EQUAL_UINT8(0x00, buffer[2]);
    TEST_ASSERT_EQUAL_UINT8(0x00, buffer[3]);

    // Test keep-alive detection
    TEST_ASSERT_TRUE(dialect.isKeepalive(buffer, 4));

    // Non-keepalive packets
    uint8_t notKa1[4] = { 0x00, 0x01, 0x00, 0x00 };
    TEST_ASSERT_FALSE(dialect.isKeepalive(notKa1, 4));

    uint8_t notKa2[3] = { 0x00, 0x00, 0x00 };
    TEST_ASSERT_FALSE(dialect.isKeepalive(notKa2, 3));

    uint8_t notKa3[5] = { 0x00, 0x00, 0x00, 0x00, 0x00 };
    TEST_ASSERT_FALSE(dialect.isKeepalive(notKa3, 5));
}

/**
 * @brief Test RFC 7122 bundle serialization and parsing directly with dialect.
 */
void test_rfc7122_bundle_format_and_parse(void) {
    Rfc7122Dialect dialect;

    // Create a mock bundle in storage A
    const char* sampleBundle = "\x9F\x07\x00\x01\x82\x01\x01\xFF"; // sample bytes
    size_t bundleLen = strlen(sampleBundle);

    StorageHandle_t hA = s_storageA.beginWrite();
    TEST_ASSERT_NOT_EQUAL(GGG_INVALID_HANDLE, hA);
    TEST_ASSERT_EQUAL(bundleLen, s_storageA.writeData(hA, (const uint8_t*)sampleBundle, bundleLen));
    TEST_ASSERT_TRUE(s_storageA.commitWrite(hA));

    // Format bundle for datagram transmission
    uint8_t txBuf[256];
    int txLen = dialect.formatBundle(&s_storageA, hA, txBuf, sizeof(txBuf));
    TEST_ASSERT_EQUAL(bundleLen, txLen);
    TEST_ASSERT_EQUAL_MEMORY(sampleBundle, txBuf, bundleLen);

    // Parse bundle into storage B
    StorageHandle_t hB = GGG_INVALID_HANDLE;
    int rxLen = dialect.parseBundle(txBuf, txLen, &s_storageB, hB);
    TEST_ASSERT_EQUAL(bundleLen, rxLen);
    TEST_ASSERT_NOT_EQUAL(GGG_INVALID_HANDLE, hB);

    uint8_t readBack[256];
    TEST_ASSERT_EQUAL(bundleLen, s_storageB.readData(hB, 0, readBack, bundleLen));
    TEST_ASSERT_EQUAL_MEMORY(sampleBundle, readBack, bundleLen);
}

/**
 * @brief Test UDPCL transmission and reception over loopback socket.
 */
void test_udpcl_loopback_transmission(void) {
    UdpConvergenceLayer clA(1, &s_storageA);
    UdpConvergenceLayer clB(2, &s_storageB);

    clA.setTimeProvider(getMockTime);
    clB.setTimeProvider(getMockTime);

    // CL A listens on 24556, sends to 127.0.0.1:24557
    TEST_ASSERT_TRUE(clA.begin(24556, "127.0.0.1", 24557));
    // CL B listens on 24557, sends to 127.0.0.1:24556
    TEST_ASSERT_TRUE(clB.begin(24557, "127.0.0.1", 24556));

    // Prepare a mock bundle on Node A
    const uint8_t mockPayload[] = { 0x9F, 0x07, 0x01, 0x44, 0x54, 0x45, 0x53, 0x54, 0xFF };
    StorageHandle_t hTx = s_storageA.beginWrite();
    s_storageA.writeData(hTx, mockPayload, sizeof(mockPayload));
    s_storageA.commitWrite(hTx);

    resetEventTracker();

    // Transmit bundle from A to B
    TEST_ASSERT_TRUE(clA.transmitBundle(hTx, 0));
    dispatchAllEvents();
    TEST_ASSERT_TRUE(s_seenTxSuccess);
    TEST_ASSERT_EQUAL(hTx, s_lastTxSuccessHandle);

    // Tick Node B to receive socket datagram
    clB.tick();
    dispatchAllEvents();

    TEST_ASSERT_TRUE(s_seenRxReady);
    TEST_ASSERT_NOT_EQUAL(GGG_INVALID_HANDLE, s_lastRxHandle);
    TEST_ASSERT_EQUAL(2, s_lastRxLink);

    // Check payload in storage B
    uint8_t rxCheck[sizeof(mockPayload)];
    TEST_ASSERT_EQUAL(sizeof(mockPayload), s_storageB.readData(s_lastRxHandle, 0, rxCheck, sizeof(mockPayload)));
    TEST_ASSERT_EQUAL_MEMORY(mockPayload, rxCheck, sizeof(mockPayload));

    clA.close();
    clB.close();
}

/**
 * @brief Test RFC 7122 keep-alive timing and silent discard behavior.
 */
void test_udpcl_keepalive_timing_and_discard(void) {
    UdpConvergenceLayer clA(1, &s_storageA);
    UdpConvergenceLayer clB(2, &s_storageB);

    clA.setTimeProvider(getMockTime);
    clB.setTimeProvider(getMockTime);

    TEST_ASSERT_TRUE(clA.begin(24558, "127.0.0.1", 24559));
    TEST_ASSERT_TRUE(clB.begin(24559, "127.0.0.1", 24558));

    clA.setKeepaliveIntervalSec(15); // 15 seconds
    resetEventTracker();

    // Advance time by 5 seconds: no keepalive should be sent
    s_mockTimeMs += 5000;
    clA.tick();
    clB.tick();
    dispatchAllEvents();
    TEST_ASSERT_FALSE(s_seenRxReady);

    // Advance time by 11 seconds (total 16s > 15s): keep-alive sent
    s_mockTimeMs += 11000;
    clA.tick(); // sends keepalive
    clB.tick(); // receives keepalive and silently discards it!
    dispatchAllEvents();

    // RFC 7122: MUST silently discard keep-alives; no RX_READY event
    TEST_ASSERT_FALSE(s_seenRxReady);

    clA.close();
    clB.close();
}

/**
 * @brief Test UDPCL auto-peer discovery from incoming packet.
 */
void test_udpcl_auto_peer_discovery(void) {
    UdpConvergenceLayer clSender(1, &s_storageA);
    UdpConvergenceLayer clReceiver(2, &s_storageB);

    clSender.setTimeProvider(getMockTime);
    clReceiver.setTimeProvider(getMockTime);

    // clSender knows peer is 127.0.0.1:24561
    TEST_ASSERT_TRUE(clSender.begin(24560, "127.0.0.1", 24561));

    // clReceiver DOES NOT know remote peer initially (null IP)
    TEST_ASSERT_TRUE(clReceiver.begin(24561, nullptr, 0));
    TEST_ASSERT_EQUAL_STRING("", clReceiver.getRemoteIp());

    // Sender sends bundle
    const uint8_t sample[] = { 0x01, 0x02, 0x03 };
    StorageHandle_t hTx = s_storageA.beginWrite();
    s_storageA.writeData(hTx, sample, sizeof(sample));
    s_storageA.commitWrite(hTx);

    TEST_ASSERT_TRUE(clSender.transmitBundle(hTx, 0));
    dispatchAllEvents();

    // Receiver ticks and receives
    clReceiver.tick();
    dispatchAllEvents();

    // Receiver should have discovered sender's address (127.0.0.1:24560)
    TEST_ASSERT_EQUAL_STRING("127.0.0.1", clReceiver.getRemoteIp());
    TEST_ASSERT_EQUAL(24560, clReceiver.getRemotePort());

    // Now receiver can reply back without prior configuration!
    resetEventTracker();
    StorageHandle_t hReply = s_storageB.beginWrite();
    const uint8_t replyPayload[] = { 0xAA, 0xBB };
    s_storageB.writeData(hReply, replyPayload, sizeof(replyPayload));
    s_storageB.commitWrite(hReply);

    TEST_ASSERT_TRUE(clReceiver.transmitBundle(hReply, 0));
    dispatchAllEvents();
    TEST_ASSERT_TRUE(s_seenTxSuccess);

    // Sender ticks and receives reply
    clSender.tick();
    dispatchAllEvents();
    TEST_ASSERT_TRUE(s_seenRxReady);
    TEST_ASSERT_EQUAL(1, s_lastRxLink);

    clSender.close();
    clReceiver.close();
}

int main(void) {
    UNITY_BEGIN();

    RUN_TEST(test_rfc7122_keepalive);
    RUN_TEST(test_rfc7122_bundle_format_and_parse);
    RUN_TEST(test_udpcl_loopback_transmission);
    RUN_TEST(test_udpcl_keepalive_timing_and_discard);
    RUN_TEST(test_udpcl_auto_peer_discovery);

    return UNITY_END();
}
