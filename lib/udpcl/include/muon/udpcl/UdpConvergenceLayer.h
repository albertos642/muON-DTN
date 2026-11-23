/**
 * @file UdpConvergenceLayer.h
 * @brief UDP Convergence Layer implementing RFC 7122 with polymorphic dialect support.
 *
 * @author Alberto Soncini <alberto.soncini3@studio.unibo.it>
 * @author Supervisor: Carlo Caini <carlo.caini@unibo.it>
 * @copyright Copyright (c) 2026 Alma Mater Studiorum, University of Bologna.
 */

#ifndef MUON_UDPCL_UDP_CONVERGENCE_LAYER_H
#define MUON_UDPCL_UDP_CONVERGENCE_LAYER_H

#include <stdint.h>
#include <stddef.h>
#include <string.h>

#include <muon/clm/IConvergenceLayer.h>
#include <muon/bpa/MuonEvents.h>
#include <muon/bpa/CBORSerializer.h>
#include <muon/bpa/StorageStream.h>
#include <ggg/system/SystemBus.h>
#include <ggg/hal/IStorage.h>

#include <muon/net/UdpSocket.h>
#include <muon/udpcl/IUdpDialect.h>
#include <muon/udpcl/Rfc7122Dialect.h>
#include <muon/udpcl/Draft04Dialect.h>
#include <muon/udpcl/UdpclAutoNegotiator.h>

#if defined(__has_include)
#if __has_include("autoconf.h")
#include "autoconf.h"
#endif
#endif

#ifndef CONFIG_MUON_UDPCL_PORT
#define CONFIG_MUON_UDPCL_PORT 4556
#endif

#ifndef CONFIG_MUON_UDPCL_KEEPALIVE_INTERVAL_SEC
#define CONFIG_MUON_UDPCL_KEEPALIVE_INTERVAL_SEC 15
#endif

namespace muon {
namespace udpcl {

typedef uint32_t (*UdpTimeProviderFn)();

struct UdpPeerEntry {
    uint64_t minNode;
    uint64_t maxNode;
    char ip[32];
    uint16_t port;
    UdpDialectType dialect;
    bool active;
};

/**
 * @brief UDP Convergence Layer Adapter.
 * Encapsulates BPv7 bundles in UDP datagrams per RFC 7122 / Draft-04.
 * Zero-malloc, non-blocking I/O, polymorphic dialect architecture with multi-peer destination routing.
 */
class UdpConvergenceLayer : public clm::IConvergenceLayer {
public:
    static constexpr size_t MTU_BUFFER_SIZE = 1500;
    static constexpr size_t MAX_PEERS = 8;

private:
    uint8_t _linkId;
    ggg::hal::IStorage* _storage;

    net::UdpSocket _internalSocket;
    net::UdpSocket* _socket;

    UdpclAutoNegotiator _defaultDialect;
    IUdpDialect* _dialect;
    Rfc7122Dialect _rfc7122Dialect;
    Draft04Dialect _draft04Dialect;

    char _remoteIp[32];
    uint16_t _remotePort;
    bool _autoPeerDiscovery;

    UdpPeerEntry _peerTable[MAX_PEERS];
    size_t _peerCount;

    uint32_t _keepaliveIntervalMs;
    uint32_t _lastTxTimeMs;

    UdpTimeProviderFn _timeProvider;
    uint32_t _internalTickMs;

    uint8_t _txBuffer[MTU_BUFFER_SIZE];
    uint8_t _rxBuffer[MTU_BUFFER_SIZE];
    bool _linkAvailable;

    uint32_t getNowMs();
    void sendKeepalive();

public:
    UdpConvergenceLayer(uint8_t linkId,
                        ggg::hal::IStorage* storage,
                        net::UdpSocket* customSocket = nullptr,
                        IUdpDialect* customDialect = nullptr);

    uint8_t getLinkId() const override {
        return _linkId;
    }

    bool begin(uint16_t localPort = CONFIG_MUON_UDPCL_PORT,
               const char* remoteIp = nullptr,
               uint16_t remotePort = CONFIG_MUON_UDPCL_PORT);

    void close();

    void setRemotePeer(const char* remoteIp, uint16_t remotePort);
    const char* getRemoteIp() const { return _remoteIp; }
    uint16_t getRemotePort() const { return _remotePort; }

    bool addPeer(uint64_t minNode, uint64_t maxNode, const char* ip, uint16_t port, UdpDialectType dialect = UdpDialectType::RFC7122);
    const UdpPeerEntry* findPeer(uint64_t destNode) const;
    void clearPeers();
    size_t initFromKconfig();
    size_t getPeerCount() const { return _peerCount; }
    const UdpPeerEntry* getPeerByIndex(size_t idx) const;

    void setKeepaliveIntervalSec(uint32_t seconds);
    void setAutoPeerDiscovery(bool enabled) { _autoPeerDiscovery = enabled; }
    void setTimeProvider(UdpTimeProviderFn fn) { _timeProvider = fn; }
    void setDialect(IUdpDialect* dialect);
    void setLinkAvailable(bool available) { _linkAvailable = available; }

    bool requiresIpNetwork() const override { return true; }
    bool isLinkAvailable() const override;
    bool transmitBundle(ggg::hal::StorageHandle_t bundleHandle, uint8_t qos, uint32_t destNode = 0) override;
    void tick() override;
};

} // namespace udpcl
} // namespace muon

#endif // MUON_UDPCL_UDP_CONVERGENCE_LAYER_H
