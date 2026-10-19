/**
 * @file TcpclAutoNegotiator.h
 * @brief Dynamic runtime dialect autonegotiator for TCP Convergence Layer.
 *
 * @author Alberto Soncini <alberto.soncini3@studio.unibo.it>
 * @author Supervisor: Carlo Caini <carlo.caini@unibo.it>
 * @copyright Copyright (c) 2026 Alma Mater Studiorum, University of Bologna.
 */

#ifndef MUON_TCPCL_AUTO_NEGOTIATOR_H
#define MUON_TCPCL_AUTO_NEGOTIATOR_H

#include <stdint.h>
#include <stddef.h>

#include <muon/tcpcl/ITcpDialect.h>
#include <muon/tcpcl/TcpclV4Dialect.h>
#include <muon/tcpcl/TcpclV3Dialect.h>
#include <muon/tcpcl/MtcpDialect.h>

namespace muon {
namespace tcpcl {

/**
 * @brief Polymorphic dialect wrapper that dynamically probes and negotiates
 * protocol version (TCPCLv4, TCPCLv3, mTCPCL) upon connection establishment.
 */
class TcpclAutoNegotiator : public ITcpDialect {
private:
    TcpclV4Dialect _v4Dialect;
    TcpclV3Dialect _v3Dialect;
    MtcpDialect    _mtcpDialect;

    ITcpDialect* _activeDialect;
    bool _negotiated;
    bool _isActiveRole;

    uint8_t _probeBuf[8];
    size_t _probeLen;

public:
    TcpclAutoNegotiator(const char* localNodeId = "ipn:0.0",
                        uint16_t keepaliveSec = 30);

    TcpDialectType getType() const override {
        if (_activeDialect) return _activeDialect->getType();
        return TcpDialectType::AUTO;
    }

    void reset() override;

    void onConnected(bool isActive, uint8_t* txBuf, size_t maxTxLen, size_t& txLen) override;

    bool processRxBytes(const uint8_t* rxData,
                        size_t rxLen,
                        ggg::hal::IStorage* storage,
                        uint8_t* txBuf,
                        size_t maxTxLen,
                        size_t& txLen,
                        ggg::hal::StorageHandle_t& completedBundle) override;

    bool startBundleTransfer(ggg::hal::IStorage* storage,
                             ggg::hal::StorageHandle_t handle) override;

    bool getNextSegment(ggg::hal::IStorage* storage,
                        uint8_t* txBuf,
                        size_t maxTxLen,
                        size_t& segmentLen,
                        bool& isLastSegment) override;

    void checkKeepalive(uint32_t nowMs, uint8_t* txBuf, size_t maxTxLen, size_t& txLen) override;

    void terminate(SessTermReason reason, uint8_t* txBuf, size_t maxTxLen, size_t& txLen) override;

    bool isEstablished() const override {
        return _activeDialect ? _activeDialect->isEstablished() : false;
    }

    bool isEnding() const override {
        return _activeDialect ? _activeDialect->isEnding() : false;
    }

    bool isClosed() const override {
        return _activeDialect ? _activeDialect->isClosed() : (_probeLen == 0 && !_negotiated);
    }

    bool isTransferInProgress() const override {
        return _activeDialect ? _activeDialect->isTransferInProgress() : false;
    }

    ITcpDialect* getActiveDialect() const { return _activeDialect; }
    bool isNegotiated() const { return _negotiated; }
};

} // namespace tcpcl
} // namespace muon

#endif // MUON_TCPCL_AUTO_NEGOTIATOR_H
