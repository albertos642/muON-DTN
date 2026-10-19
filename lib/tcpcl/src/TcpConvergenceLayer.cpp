/**
 * @file TcpConvergenceLayer.cpp
 * @brief Implementation of RFC 9174 TCP Convergence Layer.
 *
 * @author Alberto Soncini <alberto.soncini3@studio.unibo.it>
 * @author Supervisor: Carlo Caini <carlo.caini@unibo.it>
 * @copyright Copyright (c) 2026 Alma Mater Studiorum, University of Bologna.
 */

#include <muon/tcpcl/TcpConvergenceLayer.h>
#include <muon/common/Logger.h>

namespace muon {
namespace tcpcl {

using namespace muon::events;

TcpConvergenceLayer::TcpConvergenceLayer(uint8_t linkId,
                                         ggg::hal::IStorage* storage,
                                         const char* localNodeId,
                                         ITcpDialect* customServerDialect,
                                         ITcpDialect* customClientDialect)
    : _linkId(linkId),
      _storage(storage),
      _defaultServerDialect(localNodeId),
      _defaultClientDialect(localNodeId),
      _serverDialect(customServerDialect ? customServerDialect : &_defaultServerDialect),
      _clientDialect(customClientDialect ? customClientDialect : &_defaultClientDialect),
      _remotePort(CONFIG_MUON_TCPCL_PORT),
      _timeProvider(nullptr),
      _internalTickMs(0),
      _pendingTxBundleHandle(GGG_INVALID_HANDLE)
{
    _remoteIp[0] = '\0';
}

uint32_t TcpConvergenceLayer::getNowMs() {
    if (_timeProvider) {
        return _timeProvider();
    }
    return _internalTickMs;
}

bool TcpConvergenceLayer::begin(uint16_t localPort, const char* remoteIp, uint16_t remotePort) {
    if (remoteIp) {
        setRemotePeer(remoteIp, remotePort);
    }

    if (localPort > 0) {
        if (!_server.listen(localPort, 2, true)) {
            MUON_LOG_STR("[TCPCL] Failed to listen on port ");
            MUON_LOG_U32(localPort);
            MUON_LOG_LN("");
            return false;
        }
        MUON_LOG_STR("[TCPCL] Link ");
        MUON_LOG_U32(_linkId);
        MUON_LOG_STR(" listening on TCP port ");
        MUON_LOG_U32(localPort);
        MUON_LOG_LN("");
    }

    return true;
}

void TcpConvergenceLayer::close() {
    _server.close();
    _serverClient.close();
    _outboundClient.close();
    _serverDialect->reset();
    _clientDialect->reset();
    _pendingTxBundleHandle = GGG_INVALID_HANDLE;
}

void TcpConvergenceLayer::setRemotePeer(const char* remoteIp, uint16_t remotePort) {
    if (remoteIp) {
        strncpy(_remoteIp, remoteIp, sizeof(_remoteIp) - 1);
        _remoteIp[sizeof(_remoteIp) - 1] = '\0';
    } else {
        _remoteIp[0] = '\0';
    }
    _remotePort = remotePort;
}

bool TcpConvergenceLayer::transmitBundle(ggg::hal::StorageHandle_t bundleHandle, uint8_t qos) {
    (void)qos;
    if (_remoteIp[0] == '\0' || bundleHandle == GGG_INVALID_HANDLE || !_storage) {
        ggg::system::SystemEvent failEvt = {};
        failEvt.type = MUON_EVT_TX_FAILURE;
        failEvt.source = _linkId;
        failEvt.payload.u32[0] = bundleHandle;
        ggg::system::SystemBus::getInstance().publish(failEvt);
        return false;
    }

    _pendingTxBundleHandle = bundleHandle;

    // Connect outbound socket if not connected
    if (!_outboundClient.isConnected() && !_outboundClient.isConnecting()) {
        if (_outboundClient.connect(_remoteIp, _remotePort, true)) {
            if (_outboundClient.isConnected()) {
                size_t initTxLen = 0;
                _clientDialect->onConnected(true, _txBuffer, sizeof(_txBuffer), initTxLen);
                if (initTxLen > 0) {
                    _outboundClient.send(_txBuffer, initTxLen);
                }
            }
        }
    } else if (_clientDialect->isEstablished() && !_clientDialect->isTransferInProgress()) {
        _clientDialect->startBundleTransfer(_storage, _pendingTxBundleHandle);
        _pendingTxBundleHandle = GGG_INVALID_HANDLE;
    }

    return true;
}

void TcpConvergenceLayer::serviceInboundConnection() {
    // 1. Accept new client if currently idle
    if (!_serverClient.isConnected() && _server.isListening()) {
        char clientIp[32] = {};
        uint16_t clientPort = 0;
        if (_server.accept(_serverClient, clientIp, sizeof(clientIp), &clientPort)) {
            size_t txLen = 0;
            _serverDialect->onConnected(false, _txBuffer, sizeof(_txBuffer), txLen);
            if (txLen > 0) {
                _serverClient.send(_txBuffer, txLen);
            }
        }
    }

    // 2. Service active inbound client
    if (_serverClient.isConnected()) {
        int received = _serverClient.recv(_rxBuffer, sizeof(_rxBuffer));
        if (received > 0) {
            size_t txLen = 0;
            ggg::hal::StorageHandle_t completedBundle = GGG_INVALID_HANDLE;
            bool ok = _serverDialect->processRxBytes(_rxBuffer, static_cast<size_t>(received),
                                                     _storage, _txBuffer, sizeof(_txBuffer),
                                                     txLen, completedBundle);
            if (!ok) {
                _serverClient.close();
                _serverDialect->reset();
                return;
            }

            if (txLen > 0) {
                _serverClient.send(_txBuffer, txLen);
            }

            if (completedBundle != GGG_INVALID_HANDLE) {
                // Bundle reception complete -> publish RX_READY
                ggg::system::SystemEvent rxEvt = {};
                rxEvt.type = MUON_EVT_RX_READY;
                rxEvt.source = _linkId;
                rxEvt.payload.u32[0] = completedBundle;
                ggg::system::SystemBus::getInstance().publish(rxEvt);
            }
        } else if (received == net::TcpSocket::RECV_PEER_CLOSED || received == net::TcpSocket::RECV_ERROR) {
            // Client closed connection or error
            _serverClient.close();
            _serverDialect->reset();
        }

        // Keepalive upkeep on server connection
        size_t kaLen = 0;
        _serverDialect->checkKeepalive(getNowMs(), _txBuffer, sizeof(_txBuffer), kaLen);
        if (kaLen > 0) {
            _serverClient.send(_txBuffer, kaLen);
        }
    }
}

void TcpConvergenceLayer::serviceOutboundConnection() {
    if (!_outboundClient.isConnected()) {
        if (_outboundClient.isConnecting()) {
            if (_outboundClient.checkConnected()) {
                size_t initTxLen = 0;
                _clientDialect->onConnected(true, _txBuffer, sizeof(_txBuffer), initTxLen);
                if (initTxLen > 0) {
                    _outboundClient.send(_txBuffer, initTxLen);
                }
            }
        }
        return;
    }

    // 1. Receive incoming responses (Contact Header reply, SESS_INIT, XFER_ACK)
    int received = _outboundClient.recv(_rxBuffer, sizeof(_rxBuffer));
    if (received > 0) {
        size_t txLen = 0;
        ggg::hal::StorageHandle_t completedBundle = GGG_INVALID_HANDLE;
        bool ok = _clientDialect->processRxBytes(_rxBuffer, static_cast<size_t>(received),
                                                 _storage, _txBuffer, sizeof(_txBuffer),
                                                 txLen, completedBundle);
        if (!ok) {
            _outboundClient.close();
            _clientDialect->reset();
            return;
        }

        if (txLen > 0) {
            _outboundClient.send(_txBuffer, txLen);
        }

        if (completedBundle != GGG_INVALID_HANDLE) {
            ggg::system::SystemEvent rxEvt = {};
            rxEvt.type = MUON_EVT_RX_READY;
            rxEvt.source = _linkId;
            rxEvt.payload.u32[0] = completedBundle;
            ggg::system::SystemBus::getInstance().publish(rxEvt);
        }
    } else if (received == net::TcpSocket::RECV_PEER_CLOSED || received == net::TcpSocket::RECV_ERROR) {
        // Peer disconnected
        _outboundClient.close();
        _clientDialect->reset();
        return;
    }

    // 2. If session established and transfer in progress, stream next segment
    if (_clientDialect->isEstablished()) {
        if (_pendingTxBundleHandle != GGG_INVALID_HANDLE && !_clientDialect->isTransferInProgress()) {
            _clientDialect->startBundleTransfer(_storage, _pendingTxBundleHandle);
            _pendingTxBundleHandle = GGG_INVALID_HANDLE;
        }

        if (_clientDialect->isTransferInProgress()) {
            size_t segLen = 0;
            bool isLast = false;
            if (_clientDialect->getNextSegment(_storage, _txBuffer, sizeof(_txBuffer), segLen, isLast)) {
                if (segLen > 0) {
                    int sent = _outboundClient.send(_txBuffer, segLen);
                    if (sent != static_cast<int>(segLen)) {
                        MUON_LOG_LN("[TCPCL] Failed to send segment");
                    }
                }

                if (isLast) {
                    // Signal transmission success
                    ggg::system::SystemEvent succEvt = {};
                    succEvt.type = MUON_EVT_TX_SUCCESS;
                    succEvt.source = _linkId;
                    ggg::system::SystemBus::getInstance().publish(succEvt);
                }
            }
        }
    }

    // 3. Keepalive upkeep on outbound connection
    size_t kaLen = 0;
    _clientDialect->checkKeepalive(getNowMs(), _txBuffer, sizeof(_txBuffer), kaLen);
    if (kaLen > 0) {
        _outboundClient.send(_txBuffer, kaLen);
    }
}

void TcpConvergenceLayer::tick() {
    _internalTickMs += 10;
    serviceInboundConnection();
    serviceOutboundConnection();
}

} // namespace tcpcl
} // namespace muon
