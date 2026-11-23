/**
 * @file TcpConvergenceLayer.h
 * @brief TCP Convergence Layer implementing RFC 9174 / RFC 7242 with polymorphic dialect and multi-peer support.
 *
 * @author Alberto Soncini <alberto.soncini3@studio.unibo.it>
 * @author Supervisor: Carlo Caini <carlo.caini@unibo.it>
 * @copyright Copyright (c) 2026 Alma Mater Studiorum, University of Bologna.
 */

#ifndef MUON_TCPCL_TCP_CONVERGENCE_LAYER_H
#define MUON_TCPCL_TCP_CONVERGENCE_LAYER_H

#include <stdint.h>
#include <stddef.h>
#include <string.h>

#include <muon/clm/IConvergenceLayer.h>
#include <muon/bpa/MuonEvents.h>
#include <muon/bpa/CBORSerializer.h>
#include <muon/bpa/StorageStream.h>
#include <ggg/system/SystemBus.h>
#include <ggg/hal/IStorage.h>

#include <muon/net/TcpSocket.h>
#include <muon/net/TcpServer.h>
#include <muon/tcpcl/ITcpDialect.h>
#include <muon/tcpcl/TcpclV4Dialect.h>
#include <muon/tcpcl/TcpclV3Dialect.h>
#include <muon/tcpcl/MtcpDialect.h>
#include <muon/tcpcl/TcpclAutoNegotiator.h>

#if defined(__has_include)
#if __has_include("autoconf.h")
#include "autoconf.h"
#endif
#endif

#ifndef CONFIG_MUON_TCPCL_PORT
#define CONFIG_MUON_TCPCL_PORT 4556
#endif

namespace muon {
namespace tcpcl {

typedef uint32_t (*TcpTimeProviderFn)();

enum class TcpclDialectType : uint8_t {
    AUTO = 0,
    TCPCL_V4 = 1,
    TCPCL_V3 = 2,
    MTCP = 3
};

struct TcpPeerEntry {
    uint64_t minNode;
    uint64_t maxNode;
    char ip[32];
    uint16_t port;
    TcpclDialectType dialect;
    bool active;
};

/**
 * @brief Full TCP Convergence Layer Adapter.
 * Provides simultaneous passive server listening and active outbound client session.
 * Zero-malloc, stream-to-storage architecture with dynamic autonegotiation and multi-peer routing.
 */
class TcpConvergenceLayer : public clm::IConvergenceLayer {
public:
    static constexpr size_t IO_BUFFER_SIZE = 2048;
    static constexpr size_t MAX_PEERS = 8;
    static constexpr uint32_t CONNECT_TIMEOUT_MS = 5000;

private:
    uint8_t _linkId;
    ggg::hal::IStorage* _storage;

    net::TcpServer _server;
    net::TcpSocket _serverClient;
    net::TcpSocket _outboundClient;

    TcpclAutoNegotiator _defaultServerDialect;
    TcpclAutoNegotiator _defaultClientDialect;
    TcpclV3Dialect _internalV3Dialect;
    MtcpDialect _internalMtcpDialect;

    ITcpDialect* _customServerDialect;
    ITcpDialect* _customClientDialect;

    ITcpDialect* _serverDialect;
    ITcpDialect* _clientDialect;

    char _remoteIp[32];
    uint16_t _remotePort;

    TcpPeerEntry _peerTable[MAX_PEERS];
    size_t _peerCount;

    char _connectedIp[32];
    uint16_t _connectedPort;

    uint8_t _rxBuffer[IO_BUFFER_SIZE];
    uint8_t _txBuffer[IO_BUFFER_SIZE];

    TcpTimeProviderFn _timeProvider;
    uint32_t _internalTickMs;
    uint32_t _connectStartMs;
    bool _linkAvailable;
    ggg::hal::StorageHandle_t _pendingTxBundleHandle;
    ggg::hal::StorageHandle_t _activeTxBundleHandle;

    uint32_t getNowMs();
    void publishTxFailure(ggg::hal::StorageHandle_t bundleHandle, uint32_t reason);
    void failAllPendingTx(uint32_t reason);
    void serviceInboundConnection();
    void serviceOutboundConnection();

public:
    TcpConvergenceLayer(uint8_t linkId,
                        ggg::hal::IStorage* storage,
                        const char* localNodeId = "ipn:2.0",
                        ITcpDialect* customServerDialect = nullptr,
                        ITcpDialect* customClientDialect = nullptr);

    uint8_t getLinkId() const override {
        return _linkId;
    }

    bool begin(uint16_t localPort = CONFIG_MUON_TCPCL_PORT,
               const char* remoteIp = nullptr,
               uint16_t remotePort = CONFIG_MUON_TCPCL_PORT);

    void close();

    void setRemotePeer(const char* remoteIp, uint16_t remotePort);
    const char* getRemoteIp() const { return _remoteIp; }
    uint16_t getRemotePort() const { return _remotePort; }

    bool addPeer(uint64_t minNode, uint64_t maxNode, const char* ip, uint16_t port, TcpclDialectType dialect = TcpclDialectType::AUTO);
    const TcpPeerEntry* findPeer(uint64_t destNode) const;
    void clearPeers();
    size_t initFromKconfig();
    size_t getPeerCount() const { return _peerCount; }
    const TcpPeerEntry* getPeerByIndex(size_t idx) const;

    void setTimeProvider(TcpTimeProviderFn fn) { _timeProvider = fn; }
    void setLinkAvailable(bool available) { _linkAvailable = available; }

    ITcpDialect* getClientDialect() { return _clientDialect; }
    ITcpDialect* getServerDialect() { return _serverDialect; }

    bool requiresIpNetwork() const override { return true; }
    bool isLinkAvailable() const override;
    bool transmitBundle(ggg::hal::StorageHandle_t bundleHandle, uint8_t qos, uint32_t destNode = 0) override;
    void tick() override;
};

} // namespace tcpcl
} // namespace muon

#endif // MUON_TCPCL_TCP_CONVERGENCE_LAYER_H
