/**
 * @file TcpclAutoNegotiator.cpp
 * @brief Dynamic runtime dialect autonegotiator for TCP Convergence Layer.
 *
 * @author Alberto Soncini <alberto.soncini3@studio.unibo.it>
 * @author Supervisor: Carlo Caini <carlo.caini@unibo.it>
 * @copyright Copyright (c) 2026 Alma Mater Studiorum, University of Bologna.
 */

#include <muon/tcpcl/TcpclAutoNegotiator.h>
#include <string.h>

namespace muon {
namespace tcpcl {

TcpclAutoNegotiator::TcpclAutoNegotiator(const char* localNodeId, uint16_t keepaliveSec)
    : _v4Dialect(localNodeId, keepaliveSec),
      _v3Dialect(localNodeId, keepaliveSec),
      _mtcpDialect(false, keepaliveSec),
      _activeDialect(nullptr),
      _negotiated(false),
      _isActiveRole(false),
      _probeLen(0) {
    memset(_probeBuf, 0, sizeof(_probeBuf));
}

void TcpclAutoNegotiator::reset() {
    _v4Dialect.reset();
    _v3Dialect.reset();
    _mtcpDialect.reset();
    _activeDialect = nullptr;
    _negotiated = false;
    _probeLen = 0;
    memset(_probeBuf, 0, sizeof(_probeBuf));
}

void TcpclAutoNegotiator::onConnected(bool isActive, uint8_t* txBuf, size_t maxTxLen, size_t& txLen) {
    reset();
    _isActiveRole = isActive;
    txLen = 0;

    if (_isActiveRole) {
        // Active role sends TCPCLv4 Contact Header as initial probe
        _v4Dialect.onConnected(true, txBuf, maxTxLen, txLen);
        _activeDialect = &_v4Dialect;
        _negotiated = false;
    } else {
        // Passive role waits for peer's initial handshake bytes
        _activeDialect = nullptr;
        _negotiated = false;
    }
}

bool TcpclAutoNegotiator::processRxBytes(const uint8_t* rxData,
                                         size_t rxLen,
                                         ggg::hal::IStorage* storage,
                                         uint8_t* txBuf,
                                         size_t maxTxLen,
                                         size_t& txLen,
                                         ggg::hal::StorageHandle_t& completedBundle) {
    txLen = 0;
    completedBundle = GGG_INVALID_HANDLE;
    if (!rxData || rxLen == 0) return true;

    size_t offset = 0;

    if (!_negotiated) {
        while (_probeLen < 5 && offset < rxLen) {
            _probeBuf[_probeLen++] = rxData[offset++];
        }

        if (_probeLen >= 5) {
            if (memcmp(_probeBuf, TCPCL_MAGIC, 4) == 0) {
                uint8_t version = _probeBuf[4];
                if (version == TCPCL_VERSION_4) {
                    _activeDialect = &_v4Dialect;
                    _negotiated = true;
                    if (!_isActiveRole) {
                        size_t dTx = 0;
                        _v4Dialect.onConnected(false, nullptr, 0, dTx);
                    }
                } else if (version == TCPCL_VERSION_3) {
                    _activeDialect = &_v3Dialect;
                    _negotiated = true;
                    size_t dTx = 0;
                    _v3Dialect.onConnected(_isActiveRole, nullptr, 0, dTx);
                } else {
                    _activeDialect = &_v4Dialect;
                    _negotiated = true;
                }
            } else {
                // Non-magic prefix -> mTCPCL
                _activeDialect = &_mtcpDialect;
                _negotiated = true;
                size_t dTx = 0;
                _mtcpDialect.onConnected(_isActiveRole, nullptr, 0, dTx);
            }

            // Feed accumulated probe bytes into chosen dialect
            size_t pTxLen = 0;
            bool ok = _activeDialect->processRxBytes(_probeBuf, _probeLen, storage,
                                                    txBuf, maxTxLen, pTxLen, completedBundle);
            txLen += pTxLen;
            if (!ok) return false;
        }
    }

    if (_negotiated && _activeDialect && offset < rxLen) {
        size_t remTxLen = 0;
        uint8_t* subBuf = (txBuf && maxTxLen > txLen) ? (txBuf + txLen) : nullptr;
        size_t subCap = (maxTxLen > txLen) ? (maxTxLen - txLen) : 0;
        ggg::hal::StorageHandle_t subBundle = 0;

        bool ok = _activeDialect->processRxBytes(rxData + offset, rxLen - offset, storage,
                                                subBuf, subCap, remTxLen, subBundle);
        txLen += remTxLen;
        if (subBundle != 0) {
            completedBundle = subBundle;
        }
        return ok;
    }

    return true;
}

bool TcpclAutoNegotiator::startBundleTransfer(ggg::hal::IStorage* storage,
                                              ggg::hal::StorageHandle_t handle) {
    if (_activeDialect) {
        return _activeDialect->startBundleTransfer(storage, handle);
    }
    return false;
}

bool TcpclAutoNegotiator::getNextSegment(ggg::hal::IStorage* storage,
                                         uint8_t* txBuf,
                                         size_t maxTxLen,
                                         size_t& segmentLen,
                                         bool& isLastSegment) {
    if (_activeDialect) {
        return _activeDialect->getNextSegment(storage, txBuf, maxTxLen, segmentLen, isLastSegment);
    }
    segmentLen = 0;
    isLastSegment = false;
    return false;
}

void TcpclAutoNegotiator::checkKeepalive(uint32_t nowMs, uint8_t* txBuf, size_t maxTxLen, size_t& txLen) {
    if (_activeDialect) {
        _activeDialect->checkKeepalive(nowMs, txBuf, maxTxLen, txLen);
    } else {
        txLen = 0;
    }
}

void TcpclAutoNegotiator::terminate(SessTermReason reason, uint8_t* txBuf, size_t maxTxLen, size_t& txLen) {
    if (_activeDialect) {
        _activeDialect->terminate(reason, txBuf, maxTxLen, txLen);
    } else {
        txLen = 0;
    }
}

} // namespace tcpcl
} // namespace muon
