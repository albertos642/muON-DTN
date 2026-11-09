/**
 * @file test_main.cpp
 * @brief Unit tests for TCPCLv4 (RFC 9174) and polymorphic TCP dialect architecture.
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
#include <muon/net/TcpSocket.h>
#include <muon/net/TcpServer.h>
#include <muon/tcpcl/TcpclFraming.h>
#include <muon/tcpcl/ITcpDialect.h>
#include <muon/tcpcl/TcpclV4Dialect.h>
#include <muon/tcpcl/TcpclV3Dialect.h>
#include <muon/tcpcl/MtcpDialect.h>
#include <muon/tcpcl/TcpclAutoNegotiator.h>
#include <muon/tcpcl/TcpConvergenceLayer.h>

using namespace ggg::system;
using namespace ggg::hal;
using namespace muon::bpa;
using namespace muon::events;
using namespace muon::clm;
using namespace muon::routing;
using namespace muon::net;
using namespace muon::tcpcl;

static RamStorage s_storageClient;
static RamStorage s_storageServer;

static uint32_t s_mockTimeMs = 1000;
static uint32_t getMockTime() {
    return s_mockTimeMs;
}

static bool s_seenRxReady = false;
static StorageHandle_t s_lastRxHandle = GGG_INVALID_HANDLE;
static uint8_t s_lastRxLink = 0;
static bool s_seenTxSuccess = false;

class TestEventListener : public IEventListener {
public:
    void onEvent(const SystemEvent& event) override {
        if (event.type == MUON_EVT_RX_READY) {
            s_seenRxReady = true;
            s_lastRxHandle = static_cast<StorageHandle_t>(event.payload.u32[0]);
            s_lastRxLink = event.source;
        } else if (event.type == MUON_EVT_TX_SUCCESS) {
            s_seenTxSuccess = true;
        }
    }
};

static TestEventListener s_listener;

static void resetEventTracker() {
    s_seenRxReady = false;
    s_lastRxHandle = GGG_INVALID_HANDLE;
    s_lastRxLink = 0;
    s_seenTxSuccess = false;
}

static void dispatchAllEvents() {
    while (SystemBus::getInstance().dispatchOne()) {}
}

void setUp(void) {
    initNetworkSubsystem();
    SystemBus::getInstance().reset();
    SystemBus::getInstance().subscribe(&s_listener);
    s_storageClient.clear();
    s_storageServer.clear();
    s_mockTimeMs = 1000;
    resetEventTracker();
}

void tearDown(void) {
}

/**
 * @brief Test Contact Header generation and validation.
 */
void test_tcpclv4_contact_header(void) {
    TcpclV4Dialect dialectClient("ipn:1.1");
    TcpclV4Dialect dialectServer("ipn:2.1");

    uint8_t txBuf[64];
    size_t txLen = 0;

    // Active client generates 6-byte contact header on connect
    dialectClient.onConnected(true, txBuf, sizeof(txBuf), txLen);
    TEST_ASSERT_EQUAL(6, txLen);
    TEST_ASSERT_EQUAL_UINT8('d', txBuf[0]);
    TEST_ASSERT_EQUAL_UINT8('t', txBuf[1]);
    TEST_ASSERT_EQUAL_UINT8('n', txBuf[2]);
    TEST_ASSERT_EQUAL_UINT8('!', txBuf[3]);
    TEST_ASSERT_EQUAL_UINT8(4, txBuf[4]); // TCPCL Version 4
    TEST_ASSERT_EQUAL_UINT8(0, txBuf[5]); // CAN_TLS = 0

    // Passive server waits for contact header
    dialectServer.onConnected(false, txBuf, sizeof(txBuf), txLen);
    TEST_ASSERT_EQUAL(0, txLen);
}

/**
 * @brief Test SESS_INIT serialization and dialect negotiation.
 */
void test_tcpclv4_sess_init_handshake(void) {
    TcpclV4Dialect client("ipn:1.1", 30, 2048, 65536);
    TcpclV4Dialect server("ipn:2.1", 15, 1024, 32768);

    uint8_t bufClient[128];
    uint8_t bufServer[128];
    size_t lenClient = 0;
    size_t lenServer = 0;
    StorageHandle_t completedBundle = GGG_INVALID_HANDLE;

    // Step 1: Client connects, sends Contact Header
    client.onConnected(true, bufClient, sizeof(bufClient), lenClient);
    TEST_ASSERT_EQUAL(6, lenClient);

    server.onConnected(false, bufServer, sizeof(bufServer), lenServer);
    TEST_ASSERT_EQUAL(0, lenServer);

    // Step 2: Server receives client Contact Header -> sends Server CH + Server SESS_INIT
    bool ok = server.processRxBytes(bufClient, lenClient, &s_storageServer,
                                    bufServer, sizeof(bufServer), lenServer, completedBundle);
    TEST_ASSERT_TRUE(ok);
    TEST_ASSERT_TRUE(lenServer > 6); // CH (6) + SESS_INIT (25 + 7 = 32) = 38 bytes

    // Step 3: Client receives Server CH + SESS_INIT -> sends Client SESS_INIT
    ok = client.processRxBytes(bufServer, lenServer, &s_storageClient,
                               bufClient, sizeof(bufClient), lenClient, completedBundle);
    TEST_ASSERT_TRUE(ok);
    TEST_ASSERT_TRUE(lenClient > 0); // Client SESS_INIT

    // Step 4: Server receives Client SESS_INIT -> established!
    ok = server.processRxBytes(bufClient, lenClient, &s_storageServer,
                               bufServer, sizeof(bufServer), lenServer, completedBundle);
    TEST_ASSERT_TRUE(ok);

    // Both sessions should now be ESTABLISHED!
    TEST_ASSERT_TRUE(client.isEstablished());
    TEST_ASSERT_TRUE(server.isEstablished());

    // Verify negotiated parameters
    TEST_ASSERT_EQUAL_STRING("ipn:2.1", client.getPeerNodeId());
    TEST_ASSERT_EQUAL_STRING("ipn:1.1", server.getPeerNodeId());
    TEST_ASSERT_EQUAL_UINT16(15, client.getNegotiatedKeepalive()); // min(30, 15) = 15
    TEST_ASSERT_EQUAL_UINT16(15, server.getNegotiatedKeepalive());
}

static void performDialectHandshake(TcpclV4Dialect& client, TcpclV4Dialect& server,
                                    ggg::hal::IStorage* storageClient, ggg::hal::IStorage* storageServer)
{
    uint8_t bufClient[256];
    uint8_t bufServer[256];
    size_t lenClient = 0;
    size_t lenServer = 0;
    ggg::hal::StorageHandle_t compBdl = GGG_INVALID_HANDLE;

    client.onConnected(true, bufClient, sizeof(bufClient), lenClient);
    server.onConnected(false, bufServer, sizeof(bufServer), lenServer);
    server.processRxBytes(bufClient, lenClient, storageServer, bufServer, sizeof(bufServer), lenServer, compBdl);
    client.processRxBytes(bufServer, lenServer, storageClient, bufClient, sizeof(bufClient), lenClient, compBdl);
    server.processRxBytes(bufClient, lenClient, storageServer, bufServer, sizeof(bufServer), lenServer, compBdl);
}

/**
 * @brief Test single-segment bundle transfer with XFER_SEGMENT and XFER_ACK.
 */
void test_tcpclv4_bundle_transfer(void) {
    TcpclV4Dialect client("ipn:1.1", 30, 2048, 65536);
    TcpclV4Dialect server("ipn:2.1", 15, 2048, 65536);

    performDialectHandshake(client, server, &s_storageClient, &s_storageServer);

    TEST_ASSERT_TRUE(client.isEstablished());
    TEST_ASSERT_TRUE(server.isEstablished());

    // Create bundle in client storage
    const uint8_t sampleData[] = "DTN-RFC9174-TEST-PAYLOAD-OK";
    size_t dataLen = sizeof(sampleData);

    StorageHandle_t hTx = s_storageClient.beginWrite();
    s_storageClient.writeData(hTx, sampleData, dataLen);
    s_storageClient.commitWrite(hTx);

    // Start transfer on client
    TEST_ASSERT_TRUE(client.startBundleTransfer(&s_storageClient, hTx));
    TEST_ASSERT_TRUE(client.isTransferInProgress());

    // Get segment from client
    size_t segLen = 0;
    bool isLast = false;
    uint8_t segBuf[256];
    TEST_ASSERT_TRUE(client.getNextSegment(&s_storageClient, segBuf, sizeof(segBuf), segLen, isLast));
    TEST_ASSERT_TRUE(isLast);
    TEST_ASSERT_TRUE(segLen > dataLen);

    // Verify XFER_SEGMENT header format:
    // Byte 0: 0x01 (XFER_SEGMENT)
    // Byte 1: flags (START | END = 0x03)
    TEST_ASSERT_EQUAL_HEX8(0x01, segBuf[0]);
    TEST_ASSERT_EQUAL_HEX8(0x03, segBuf[1]);

    // Feed segment into server
    uint8_t ackBuf[64];
    size_t ackLen = 0;
    StorageHandle_t compBdl = GGG_INVALID_HANDLE;
    bool ok = server.processRxBytes(segBuf, segLen, &s_storageServer,
                                    ackBuf, sizeof(ackBuf), ackLen, compBdl);
    TEST_ASSERT_TRUE(ok);
    TEST_ASSERT_NOT_EQUAL(GGG_INVALID_HANDLE, compBdl);

    // Server should generate XFER_ACK (18 bytes)
    TEST_ASSERT_EQUAL(18, ackLen);
    TEST_ASSERT_EQUAL_HEX8(0x02, ackBuf[0]); // XFER_ACK
    TEST_ASSERT_EQUAL_HEX8(0x03, ackBuf[1]); // Matching flags (START | END)

    // Verify server storage content
    TEST_ASSERT_EQUAL_UINT32(dataLen, s_storageServer.getSize(compBdl));
    uint8_t readBack[64];
    s_storageServer.readData(compBdl, 0, readBack, dataLen);
    TEST_ASSERT_EQUAL_MEMORY(sampleData, readBack, dataLen);

    // Feed XFER_ACK back to client
    uint8_t wire[64];
    size_t wireLen = 0;
    ok = client.processRxBytes(ackBuf, ackLen, &s_storageClient, wire, sizeof(wire), wireLen, compBdl);
    TEST_ASSERT_TRUE(ok);
    TEST_ASSERT_FALSE(client.isTransferInProgress()); // Transfer finished!
}

/**
 * @brief Test multi-segment bundle streaming (segmentation and reassembly).
 */
void test_tcpclv4_multisegment_transfer(void) {
    TcpclV4Dialect client("ipn:1.1", 30, 2048, 65536);
    // Server has a small segment MRU of 16 bytes!
    TcpclV4Dialect server("ipn:2.1", 30, 16, 65536);

    performDialectHandshake(client, server, &s_storageClient, &s_storageServer);

    TEST_ASSERT_EQUAL_UINT64(16, client.getPeerSegmentMru());

    // 40 bytes bundle -> split into 16 + 16 + 8 bytes (3 segments)
    uint8_t payload[40];
    for (size_t i = 0; i < sizeof(payload); i++) {
        payload[i] = static_cast<uint8_t>(i + 1);
    }

    StorageHandle_t hTx = s_storageClient.beginWrite();
    s_storageClient.writeData(hTx, payload, sizeof(payload));
    s_storageClient.commitWrite(hTx);

    TEST_ASSERT_TRUE(client.startBundleTransfer(&s_storageClient, hTx));

    // Segment 1 (START): 16 bytes payload
    size_t segLen = 0;
    bool isLast = false;
    uint8_t segBuf[128];
    TEST_ASSERT_TRUE(client.getNextSegment(&s_storageClient, segBuf, sizeof(segBuf), segLen, isLast));
    TEST_ASSERT_FALSE(isLast);
    TEST_ASSERT_EQUAL_HEX8(0x02, segBuf[1]); // START flag only

    uint8_t ackBuf[64];
    size_t ackLen = 0;
    StorageHandle_t compBdl = GGG_INVALID_HANDLE;
    TEST_ASSERT_TRUE(server.processRxBytes(segBuf, segLen, &s_storageServer, ackBuf, sizeof(ackBuf), ackLen, compBdl));
    TEST_ASSERT_EQUAL(GGG_INVALID_HANDLE, compBdl); // Incomplete bundle

    // Segment 2: 16 bytes payload
    TEST_ASSERT_TRUE(client.getNextSegment(&s_storageClient, segBuf, sizeof(segBuf), segLen, isLast));
    TEST_ASSERT_FALSE(isLast);
    TEST_ASSERT_EQUAL_HEX8(0x00, segBuf[1]); // Neither START nor END
    TEST_ASSERT_TRUE(server.processRxBytes(segBuf, segLen, &s_storageServer, ackBuf, sizeof(ackBuf), ackLen, compBdl));
    TEST_ASSERT_EQUAL(GGG_INVALID_HANDLE, compBdl);

    // Segment 3 (END): 8 bytes payload
    TEST_ASSERT_TRUE(client.getNextSegment(&s_storageClient, segBuf, sizeof(segBuf), segLen, isLast));
    TEST_ASSERT_TRUE(isLast);
    TEST_ASSERT_EQUAL_HEX8(0x01, segBuf[1]); // END flag
    TEST_ASSERT_TRUE(server.processRxBytes(segBuf, segLen, &s_storageServer, ackBuf, sizeof(ackBuf), ackLen, compBdl));
    TEST_ASSERT_NOT_EQUAL(GGG_INVALID_HANDLE, compBdl); // Fully reassembled!

    // Verify reassembled data in server storage
    TEST_ASSERT_EQUAL_UINT32(sizeof(payload), s_storageServer.getSize(compBdl));
    uint8_t reassembled[sizeof(payload)];
    s_storageServer.readData(compBdl, 0, reassembled, sizeof(payload));
    TEST_ASSERT_EQUAL_MEMORY(payload, reassembled, sizeof(payload));
}

/**
 * @brief Test loopback TCPCL communication over BSD/Winsock socket.
 */
void test_tcpcl_loopback_socket_e2e(void) {
    TcpConvergenceLayer clServer(1, &s_storageServer, "ipn:2.0");
    TcpConvergenceLayer clClient(2, &s_storageClient, "ipn:1.0");

    clServer.setTimeProvider(getMockTime);
    clClient.setTimeProvider(getMockTime);

    // Server listens on TCP port 24570
    TEST_ASSERT_TRUE(clServer.begin(24570, nullptr, 0));

    // Client connects to 127.0.0.1:24570
    clClient.setRemotePeer("127.0.0.1", 24570);

    // Prepare bundle on client
    const uint8_t mockBundle[] = { 0x9F, 0x07, 0x00, 0x54, 0x43, 0x50, 0x43, 0x4C, 0xFF };
    StorageHandle_t hTx = s_storageClient.beginWrite();
    s_storageClient.writeData(hTx, mockBundle, sizeof(mockBundle));
    s_storageClient.commitWrite(hTx);

    // Transmit bundle: initiates connection and sends Contact Header
    TEST_ASSERT_TRUE(clClient.transmitBundle(hTx, 0));

    // Tick both nodes through the handshake
    for (int i = 0; i < 50; i++) {
#if !defined(_WIN32)
        usleep(1000); // 1ms for socket kernel roundtrip on Linux
#endif
        clServer.tick();
        clClient.tick();
        dispatchAllEvents();
        if (s_seenRxReady) {
            break;
        }
    }

    // Server should have received the bundle and emitted RX_READY!
    TEST_ASSERT_TRUE(s_seenRxReady);
    TEST_ASSERT_NOT_EQUAL(GGG_INVALID_HANDLE, s_lastRxHandle);
    TEST_ASSERT_EQUAL(1, s_lastRxLink);

    // Verify storage
    uint8_t rxCheck[sizeof(mockBundle)];
    TEST_ASSERT_EQUAL(sizeof(mockBundle), s_storageServer.readData(s_lastRxHandle, 0, rxCheck, sizeof(mockBundle)));
    TEST_ASSERT_EQUAL_MEMORY(mockBundle, rxCheck, sizeof(mockBundle));

    clServer.close();
    clClient.close();
}

/**
 * @brief Test SESS_TERM graceful termination.
 */
void test_tcpclv4_session_termination(void) {
    TcpclV4Dialect dialect("ipn:1.1");
    uint8_t buf[16];
    size_t len = 0;

    dialect.terminate(SessTermReason::IDLE_TIMEOUT, buf, sizeof(buf), len);
    TEST_ASSERT_EQUAL(3, len);
    TEST_ASSERT_EQUAL_HEX8(0x05, buf[0]); // SESS_TERM
    TEST_ASSERT_EQUAL_HEX8(0x00, buf[1]); // Flags: not reply
    TEST_ASSERT_EQUAL_HEX8(0x01, buf[2]); // Reason: Idle timeout
    TEST_ASSERT_TRUE(dialect.isEnding());
}

/**
 * @brief Test TCPCLv3 (RFC 7242) handshake and bundle transmission.
 */
void test_tcpclv3_handshake_and_bundle(void) {
    TcpclV3Dialect client("ipn:1.1");
    TcpclV3Dialect server("ipn:2.1");

    uint8_t clientBuf[256];
    size_t clientLen = 0;
    client.onConnected(true, clientBuf, sizeof(clientBuf), clientLen);
    TEST_ASSERT_TRUE(clientLen > 4);
    TEST_ASSERT_EQUAL_HEX8('d', clientBuf[0]);
    TEST_ASSERT_EQUAL_HEX8('t', clientBuf[1]);
    TEST_ASSERT_EQUAL_HEX8('n', clientBuf[2]);
    TEST_ASSERT_EQUAL_HEX8('!', clientBuf[3]);
    TEST_ASSERT_EQUAL_HEX8(0x03, clientBuf[4]); // RFC 7242 version 3

    // Server connects passively
    uint8_t serverBuf[256];
    size_t serverLen = 0;
    server.onConnected(false, serverBuf, sizeof(serverBuf), serverLen);

    // Feed client contact header to server
    StorageHandle_t rxH = GGG_INVALID_HANDLE;
    uint8_t replyBuf[256];
    size_t replyLen = 0;
    TEST_ASSERT_TRUE(server.processRxBytes(clientBuf, clientLen, &s_storageServer, replyBuf, sizeof(replyBuf), replyLen, rxH));
    TEST_ASSERT_TRUE(server.isEstablished());
    TEST_ASSERT_TRUE(replyLen > 4);
    TEST_ASSERT_EQUAL_HEX8(0x03, replyBuf[4]);

    // Feed server contact header to client
    uint8_t dummyBuf[64];
    size_t dummyLen = 0;
    TEST_ASSERT_TRUE(client.processRxBytes(replyBuf, replyLen, &s_storageClient, dummyBuf, sizeof(dummyBuf), dummyLen, rxH));
    TEST_ASSERT_TRUE(client.isEstablished());

    // Send bundle from client to server
    const uint8_t testPayload[] = { 0xAA, 0xBB, 0xCC, 0xDD, 0xEE };
    StorageHandle_t txH = s_storageClient.beginWrite();
    s_storageClient.writeData(txH, testPayload, sizeof(testPayload));
    s_storageClient.commitWrite(txH);

    TEST_ASSERT_TRUE(client.startBundleTransfer(&s_storageClient, txH));
    uint8_t segBuf[128];
    size_t segLen = 0;
    bool isLast = false;
    TEST_ASSERT_TRUE(client.getNextSegment(&s_storageClient, segBuf, sizeof(segBuf), segLen, isLast));
    TEST_ASSERT_TRUE(isLast);
    TEST_ASSERT_EQUAL_HEX8(0x13, segBuf[0]); // DATA_SEGMENT (0x10) | START (0x02) | END (0x01)

    StorageHandle_t completedH = GGG_INVALID_HANDLE;
    TEST_ASSERT_TRUE(server.processRxBytes(segBuf, segLen, &s_storageServer, dummyBuf, sizeof(dummyBuf), dummyLen, completedH));
    TEST_ASSERT_NOT_EQUAL(GGG_INVALID_HANDLE, completedH);
    TEST_ASSERT_EQUAL(sizeof(testPayload), s_storageServer.getSize(completedH));

    uint8_t readBack[16];
    s_storageServer.readData(completedH, 0, readBack, sizeof(testPayload));
    TEST_ASSERT_EQUAL_MEMORY(testPayload, readBack, sizeof(testPayload));
}

/**
 * @brief Test mTCPCL / STCP length-prefixed bundle transfer.
 */
void test_mtcp_bundle_transfer(void) {
    MtcpDialect client;
    MtcpDialect server;

    uint8_t dummy[64];
    size_t dummyLen = 0;
    client.onConnected(true, dummy, sizeof(dummy), dummyLen);
    server.onConnected(false, dummy, sizeof(dummy), dummyLen);

    TEST_ASSERT_TRUE(client.isEstablished());
    TEST_ASSERT_TRUE(server.isEstablished());

    const uint8_t testPayload[] = { 0x11, 0x22, 0x33, 0x44, 0x55, 0x66 };
    StorageHandle_t txH = s_storageClient.beginWrite();
    s_storageClient.writeData(txH, testPayload, sizeof(testPayload));
    s_storageClient.commitWrite(txH);

    TEST_ASSERT_TRUE(client.startBundleTransfer(&s_storageClient, txH));
    uint8_t segBuf[128];
    size_t segLen = 0;
    bool isLast = false;
    TEST_ASSERT_TRUE(client.getNextSegment(&s_storageClient, segBuf, sizeof(segBuf), segLen, isLast));
    TEST_ASSERT_TRUE(isLast);
    // First 4 bytes must be big-endian 6 (0x00000006)
    TEST_ASSERT_EQUAL_HEX8(0x00, segBuf[0]);
    TEST_ASSERT_EQUAL_HEX8(0x00, segBuf[1]);
    TEST_ASSERT_EQUAL_HEX8(0x00, segBuf[2]);
    TEST_ASSERT_EQUAL_HEX8(0x06, segBuf[3]);
    TEST_ASSERT_EQUAL(4 + sizeof(testPayload), segLen);

    StorageHandle_t completedH = GGG_INVALID_HANDLE;
    TEST_ASSERT_TRUE(server.processRxBytes(segBuf, segLen, &s_storageServer, dummy, sizeof(dummy), dummyLen, completedH));
    TEST_ASSERT_NOT_EQUAL(GGG_INVALID_HANDLE, completedH);
    TEST_ASSERT_EQUAL(sizeof(testPayload), s_storageServer.getSize(completedH));

    uint8_t readBack[16];
    s_storageServer.readData(completedH, 0, readBack, sizeof(testPayload));
    TEST_ASSERT_EQUAL_MEMORY(testPayload, readBack, sizeof(testPayload));
}

/**
 * @brief Test TcpclAutoNegotiator dynamically switching dialects.
 */
void test_tcpcl_autonegotiation(void) {
    // 1. AutoNegotiator adapts to incoming TCPCLv3
    TcpclV3Dialect v3Client("ipn:3.1");
    TcpclAutoNegotiator autoServer("ipn:9.1");

    uint8_t chBuf[128];
    size_t chLen = 0;
    v3Client.onConnected(true, chBuf, sizeof(chBuf), chLen);

    uint8_t srvTx[128];
    size_t srvTxLen = 0;
    StorageHandle_t completedH = GGG_INVALID_HANDLE;
    autoServer.onConnected(false, srvTx, sizeof(srvTx), srvTxLen);

    TEST_ASSERT_TRUE(autoServer.processRxBytes(chBuf, chLen, &s_storageServer, srvTx, sizeof(srvTx), srvTxLen, completedH));
    TEST_ASSERT_EQUAL((int)TcpDialectType::TCPCL_V3, (int)autoServer.getType());
    TEST_ASSERT_TRUE(autoServer.isEstablished());

    // 2. AutoNegotiator adapts to incoming mTCP
    TcpclAutoNegotiator mtcpAutoServer("ipn:9.1");
    mtcpAutoServer.onConnected(false, srvTx, sizeof(srvTx), srvTxLen);

    uint8_t rawMtcpFrame[] = { 0x00, 0x00, 0x00, 0x04, 0xDE, 0xAD, 0xBE, 0xEF };
    TEST_ASSERT_TRUE(mtcpAutoServer.processRxBytes(rawMtcpFrame, sizeof(rawMtcpFrame), &s_storageServer, srvTx, sizeof(srvTx), srvTxLen, completedH));
    TEST_ASSERT_EQUAL((int)TcpDialectType::MTCP, (int)mtcpAutoServer.getType());
    TEST_ASSERT_NOT_EQUAL(GGG_INVALID_HANDLE, completedH);
    TEST_ASSERT_EQUAL(4, s_storageServer.getSize(completedH));
}

/**
 * @brief Test TCPCL multi-peer destination routing table and dialect selection.
 */
void test_tcpcl_multi_peer_table(void) {
    TcpConvergenceLayer cl(2, &s_storageClient, "ipn:2.0");
    cl.clearPeers();
    TEST_ASSERT_EQUAL(0, cl.getPeerCount());

    // Add peer 1: Node 268484800 (IPNSIG) -> 158.174.147.110:4557 (TCPCLv3)
    TEST_ASSERT_TRUE(cl.addPeer(268484800, 268484800, "158.174.147.110", 4557, TcpclDialectType::TCPCL_V3));
    // Add peer 2: Node 3 (Linux PC IONe) -> 10.0.0.30:4556 (TCPCLv4)
    TEST_ASSERT_TRUE(cl.addPeer(3, 3, "10.0.0.30", 4556, TcpclDialectType::TCPCL_V4));
    // Add peer 3: Range 10..50 (mTCP / STCP) -> 10.0.0.50:4556
    TEST_ASSERT_TRUE(cl.addPeer(10, 50, "10.0.0.50", 4556, TcpclDialectType::MTCP));
    TEST_ASSERT_EQUAL(3, cl.getPeerCount());

    // Lookup Node 268484800
    const TcpPeerEntry* p1 = cl.findPeer(268484800);
    TEST_ASSERT_NOT_NULL(p1);
    TEST_ASSERT_EQUAL_STRING("158.174.147.110", p1->ip);
    TEST_ASSERT_EQUAL(4557, p1->port);
    TEST_ASSERT_EQUAL((int)TcpclDialectType::TCPCL_V3, (int)p1->dialect);

    // Lookup Node 3
    const TcpPeerEntry* p2 = cl.findPeer(3);
    TEST_ASSERT_NOT_NULL(p2);
    TEST_ASSERT_EQUAL_STRING("10.0.0.30", p2->ip);
    TEST_ASSERT_EQUAL(4556, p2->port);
    TEST_ASSERT_EQUAL((int)TcpclDialectType::TCPCL_V4, (int)p2->dialect);

    // Lookup Node 25 (inside range 10..50)
    const TcpPeerEntry* p3 = cl.findPeer(25);
    TEST_ASSERT_NOT_NULL(p3);
    TEST_ASSERT_EQUAL_STRING("10.0.0.50", p3->ip);
    TEST_ASSERT_EQUAL((int)TcpclDialectType::MTCP, (int)p3->dialect);

    // Lookup Node 999 (unconfigured)
    TEST_ASSERT_NULL(cl.findPeer(999));

    // Test Kconfig reinitialization
    size_t loaded = cl.initFromKconfig();
    (void)loaded;
}

int main(void) {
    UNITY_BEGIN();

    RUN_TEST(test_tcpclv4_contact_header);
    RUN_TEST(test_tcpclv4_sess_init_handshake);
    RUN_TEST(test_tcpclv4_bundle_transfer);
    RUN_TEST(test_tcpclv4_multisegment_transfer);
    RUN_TEST(test_tcpcl_loopback_socket_e2e);
    RUN_TEST(test_tcpclv4_session_termination);
    RUN_TEST(test_tcpclv3_handshake_and_bundle);
    RUN_TEST(test_mtcp_bundle_transfer);
    RUN_TEST(test_tcpcl_autonegotiation);
    RUN_TEST(test_tcpcl_multi_peer_table);

    return UNITY_END();
}
