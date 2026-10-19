/**
 * @file ITcpDialect.h
 * @brief Abstract polymorphic strategy interface for TCP Convergence Layer dialects.
 *
 * @author Alberto Soncini <alberto.soncini3@studio.unibo.it>
 * @author Supervisor: Carlo Caini <carlo.caini@unibo.it>
 * @copyright Copyright (c) 2026 Alma Mater Studiorum, University of Bologna.
 */

#ifndef MUON_TCPCL_I_TCP_DIALECT_H
#define MUON_TCPCL_I_TCP_DIALECT_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#include <ggg/hal/IStorage.h>
#include <muon/tcpcl/TcpclFraming.h>

namespace muon {
namespace tcpcl {

enum class TcpDialectType : uint8_t {
    TCPCL_V4 = 0, // IETF RFC 9174
    TCPCL_V3 = 1, // IETF RFC 7242 (SDNV / IONe)
    MTCP     = 2, // Minimal TCP CLA (draft-ietf-dtn-mtcpcl / ud3tn)
    STCP     = 3, // Simple TCP (ION STCP)
    AUTO     = 255 // Dynamic runtime autonegotiation
};

/**
 * @brief Abstract dialect strategy for TCP session management and framing.
 */
class ITcpDialect {
public:
    virtual ~ITcpDialect() = default;

    virtual TcpDialectType getType() const = 0;

    /**
     * @brief Resets session state.
     */
    virtual void reset() = 0;

    /**
     * @brief Called when a TCP connection is established.
     * @param isActive True if active (client outbound), false if passive (server inbound).
     * @param txBuf Output buffer for initial handshake bytes.
     * @param maxTxLen Capacity of txBuf.
     * @param txLen Set to number of bytes to send immediately.
     */
    virtual void onConnected(bool isActive, uint8_t* txBuf, size_t maxTxLen, size_t& txLen) = 0;

    /**
     * @brief Feeds incoming TCP bytes into the dialect state machine.
     * @param rxData Arriving byte stream.
     * @param rxLen Number of bytes received.
     * @param storage Storage engine for stream-to-storage bundle assembly.
     * @param txBuf Output buffer for any immediate responses (e.g. SESS_INIT, XFER_ACK, KEEPALIVE).
     * @param maxTxLen Capacity of txBuf.
     * @param txLen Set to number of response bytes to send.
     * @param completedBundle Set to committed StorageHandle_t if a full bundle has finished arrival.
     * @return True if parsing succeeded without protocol error; false on fatal framing error.
     */
    virtual bool processRxBytes(const uint8_t* rxData,
                                size_t rxLen,
                                ggg::hal::IStorage* storage,
                                uint8_t* txBuf,
                                size_t maxTxLen,
                                size_t& txLen,
                                ggg::hal::StorageHandle_t& completedBundle) = 0;

    /**
     * @brief Prepares an outgoing bundle transfer.
     */
    virtual bool startBundleTransfer(ggg::hal::IStorage* storage,
                                     ggg::hal::StorageHandle_t handle) = 0;

    /**
     * @brief Gets the next XFER_SEGMENT for the current active bundle transfer.
     * @param storage Storage engine reference.
     * @param txBuf Buffer to write segment message into.
     * @param maxTxLen Buffer capacity.
     * @param segmentLen Set to length of segment written.
     * @param isLastSegment Set to true if this segment completes the bundle transfer.
     * @return True if a segment was formatted, false if no transfer is active or buffer too small.
     */
    virtual bool getNextSegment(ggg::hal::IStorage* storage,
                                uint8_t* txBuf,
                                size_t maxTxLen,
                                size_t& segmentLen,
                                bool& isLastSegment) = 0;

    /**
     * @brief Checks periodic keepalive upkeep.
     * @param nowMs Current time in milliseconds.
     * @param txBuf Output buffer.
     * @param maxTxLen Capacity of txBuf.
     * @param txLen Set to number of keepalive bytes to send.
     */
    virtual void checkKeepalive(uint32_t nowMs, uint8_t* txBuf, size_t maxTxLen, size_t& txLen) = 0;

    /**
     * @brief Initiates graceful session termination (SESS_TERM).
     */
    virtual void terminate(SessTermReason reason, uint8_t* txBuf, size_t maxTxLen, size_t& txLen) = 0;

    virtual bool isEstablished() const = 0;
    virtual bool isEnding() const = 0;
    virtual bool isClosed() const = 0;
    virtual bool isTransferInProgress() const = 0;
};

} // namespace tcpcl
} // namespace muon

#endif // MUON_TCPCL_I_TCP_DIALECT_H
