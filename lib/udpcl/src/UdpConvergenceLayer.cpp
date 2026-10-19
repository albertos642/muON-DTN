/**
 * @file UdpConvergenceLayer.cpp
 * @brief Implementation of RFC 7122 UDP Convergence Layer.
 *
 * @author Alberto Soncini <alberto.soncini3@studio.unibo.it>
 * @author Supervisor: Carlo Caini <carlo.caini@unibo.it>
 * @copyright Copyright (c) 2026 Alma Mater Studiorum, University of Bologna.
 */

#include <muon/udpcl/UdpConvergenceLayer.h>
#include <muon/common/Logger.h>

namespace muon {
namespace udpcl {

using namespace muon::events;

UdpConvergenceLayer::UdpConvergenceLayer(uint8_t linkId,
                                         ggg::hal::IStorage* storage,
                                         net::UdpSocket* customSocket,
                                         IUdpDialect* customDialect)
    : _linkId(linkId),
      _storage(storage),
      _socket(customSocket ? customSocket : &_internalSocket),
      _dialect(customDialect ? customDialect : &_defaultDialect),
      _remotePort(CONFIG_MUON_UDPCL_PORT),
      _autoPeerDiscovery(true),
      _keepaliveIntervalMs(CONFIG_MUON_UDPCL_KEEPALIVE_INTERVAL_SEC * 1000UL),
      _lastTxTimeMs(0),
      _timeProvider(nullptr),
      _internalTickMs(0)
{
    _remoteIp[0] = '\0';
}

uint32_t UdpConvergenceLayer::getNowMs() {
    if (_timeProvider) {
        return _timeProvider();
    }
    return _internalTickMs;
}

bool UdpConvergenceLayer::begin(uint16_t localPort, const char* remoteIp, uint16_t remotePort) {
    if (remoteIp && remoteIp[0] != '\0') {
        setRemotePeer(remoteIp, remotePort);
        _autoPeerDiscovery = false;
    }

    if (!_socket->open(localPort, true)) {
        MUON_LOG_STR("[UDPCL] Failed to open UDP socket on port ");
        MUON_LOG_U32(localPort);
        MUON_LOG_LN("");
        return false;
    }

    _lastTxTimeMs = getNowMs();
    MUON_LOG_STR("[UDPCL] Link ");
    MUON_LOG_U32(_linkId);
    MUON_LOG_STR(" listening on port ");
    MUON_LOG_U32(localPort);
    MUON_LOG_LN("");
    return true;
}

void UdpConvergenceLayer::close() {
    if (_socket) {
        _socket->close();
    }
}

void UdpConvergenceLayer::setRemotePeer(const char* remoteIp, uint16_t remotePort) {
    if (remoteIp) {
        strncpy(_remoteIp, remoteIp, sizeof(_remoteIp) - 1);
        _remoteIp[sizeof(_remoteIp) - 1] = '\0';
    } else {
        _remoteIp[0] = '\0';
    }
    _remotePort = remotePort;
}

void UdpConvergenceLayer::setKeepaliveIntervalSec(uint32_t seconds) {
    if (seconds < 15) {
        seconds = 15; // RFC 7122 Section 3.4: MUST NOT be shorter than 15 seconds
    }
    _keepaliveIntervalMs = seconds * 1000UL;
}

void UdpConvergenceLayer::setDialect(IUdpDialect* dialect) {
    _dialect = dialect ? dialect : &_defaultDialect;
}

bool UdpConvergenceLayer::transmitBundle(ggg::hal::StorageHandle_t bundleHandle, uint8_t qos) {
    (void)qos;
    if (!_socket || !_socket->isOpen() || bundleHandle == GGG_INVALID_HANDLE || _remoteIp[0] == '\0') {
        ggg::system::SystemEvent failEvt = {};
        failEvt.type = MUON_EVT_TX_FAILURE;
        failEvt.source = _linkId;
        failEvt.payload.u32[0] = bundleHandle;
        ggg::system::SystemBus::getInstance().publish(failEvt);
        return false;
    }

    int datagramLen = _dialect->formatBundle(_storage, bundleHandle, _txBuffer, sizeof(_txBuffer));
    if (datagramLen <= 0) {
        MUON_LOG_LN("[UDPCL] formatBundle failed");
        ggg::system::SystemEvent failEvt = {};
        failEvt.type = MUON_EVT_TX_FAILURE;
        failEvt.source = _linkId;
        failEvt.payload.u32[0] = bundleHandle;
        ggg::system::SystemBus::getInstance().publish(failEvt);
        return false;
    }

    int sent = _socket->sendTo(_txBuffer, static_cast<size_t>(datagramLen), _remoteIp, _remotePort);
    if (sent != datagramLen) {
        MUON_LOG_LN("[UDPCL] sendTo failed");
        ggg::system::SystemEvent failEvt = {};
        failEvt.type = MUON_EVT_TX_FAILURE;
        failEvt.source = _linkId;
        failEvt.payload.u32[0] = bundleHandle;
        ggg::system::SystemBus::getInstance().publish(failEvt);
        return false;
    }

    _lastTxTimeMs = getNowMs();

    // Signal successful physical transmission
    ggg::system::SystemEvent succEvt = {};
    succEvt.type = MUON_EVT_TX_SUCCESS;
    succEvt.source = _linkId;
    succEvt.payload.u32[0] = bundleHandle;
    ggg::system::SystemBus::getInstance().publish(succEvt);
    return true;
}

void UdpConvergenceLayer::sendKeepalive() {
    if (!_socket || !_socket->isOpen() || _remoteIp[0] == '\0') {
        return;
    }

    size_t kaLen = _dialect->makeKeepalive(_txBuffer, sizeof(_txBuffer));
    if (kaLen > 0) {
        _socket->sendTo(_txBuffer, kaLen, _remoteIp, _remotePort);
        _lastTxTimeMs = getNowMs();
    }
}

void UdpConvergenceLayer::tick() {
    _internalTickMs += 10;
    uint32_t now = getNowMs();

    if (!_socket || !_socket->isOpen()) {
        return;
    }

    // 1. Check for incoming datagrams
    char senderIp[32] = {};
    uint16_t senderPort = 0;

    int received = _socket->recvFrom(_rxBuffer, sizeof(_rxBuffer), senderIp, sizeof(senderIp), &senderPort);
    if (received > 0) {
        // Check if received packet is a keep-alive
        if (_dialect->isKeepalive(_rxBuffer, static_cast<size_t>(received))) {
            // RFC 7122: Discard keep-alive silently
            if (_autoPeerDiscovery && senderIp[0] != '\0') {
                setRemotePeer(senderIp, senderPort);
            }
        } else {
            // Process data bundle
            ggg::hal::StorageHandle_t rxHandle = GGG_INVALID_HANDLE;
            int parsedLen = _dialect->parseBundle(_rxBuffer, static_cast<size_t>(received), _storage, rxHandle);
            if (parsedLen > 0 && rxHandle != GGG_INVALID_HANDLE) {
                if (_autoPeerDiscovery && senderIp[0] != '\0') {
                    setRemotePeer(senderIp, senderPort);
                }

                // Notify BPA
                ggg::system::SystemEvent rxEvt = {};
                rxEvt.type = MUON_EVT_RX_READY;
                rxEvt.source = _linkId;
                rxEvt.payload.u32[0] = rxHandle;
                ggg::system::SystemBus::getInstance().publish(rxEvt);
            }
        }
    }

    // 2. Keep-Alive upkeep
    if (_keepaliveIntervalMs > 0 && (now - _lastTxTimeMs >= _keepaliveIntervalMs)) {
        sendKeepalive();
    }
}

} // namespace udpcl
} // namespace muon
