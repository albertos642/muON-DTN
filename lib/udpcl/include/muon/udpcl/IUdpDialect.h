/**
 * @file IUdpDialect.h
 * @brief Polymorphic strategy interface for UDP Convergence Layer dialects.
 *
 * @author Alberto Soncini <alberto.soncini3@studio.unibo.it>
 * @author Supervisor: Carlo Caini <carlo.caini@unibo.it>
 * @copyright Copyright (c) 2026 Alma Mater Studiorum, University of Bologna.
 */

#ifndef MUON_UDPCL_I_UDP_DIALECT_H
#define MUON_UDPCL_I_UDP_DIALECT_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#include <ggg/hal/IStorage.h>

namespace muon {
namespace udpcl {

enum class UdpDialectType : uint8_t {
    RFC7122   = 0, // Standard IETF RFC 7122 (1 bundle/datagram, 4-byte 0x00 keepalive)
    DRAFT_04  = 1  // Experimental draft-ietf-dtn-udpcl-04 (CBOR/TLV headers)
};

/**
 * @brief Abstract dialect strategy for formatting and parsing UDP datagrams.
 */
class IUdpDialect {
public:
    virtual ~IUdpDialect() = default;

    virtual UdpDialectType getType() const = 0;

    /**
     * @brief Determines whether a received datagram is a keep-alive packet.
     */
    virtual bool isKeepalive(const uint8_t* data, size_t len) const = 0;

    /**
     * @brief Generates a keep-alive datagram payload.
     * @param buffer Output buffer.
     * @param maxLen Buffer capacity.
     * @return Number of octets written.
     */
    virtual size_t makeKeepalive(uint8_t* buffer, size_t maxLen) const = 0;

    /**
     * @brief Encapsulates a bundle from storage into an outgoing UDP datagram.
     * @param storage Storage subsystem reference.
     * @param handle Storage handle of serialized bundle.
     * @param txBuffer Output datagram buffer.
     * @param maxLen Buffer capacity.
     * @return Total datagram length to transmit, or -1 on error.
     */
    virtual int formatBundle(ggg::hal::IStorage* storage,
                             ggg::hal::StorageHandle_t handle,
                             uint8_t* txBuffer,
                             size_t maxLen) = 0;

    /**
     * @brief Extracts a bundle from a received UDP datagram into storage.
     * @param rxData Received datagram payload.
     * @param len Datagram byte length.
     * @param storage Storage subsystem reference.
     * @param outHandle Set to the newly committed storage handle.
     * @return Extracted bundle length, or -1 on error.
     */
    virtual int parseBundle(const uint8_t* rxData,
                            size_t len,
                            ggg::hal::IStorage* storage,
                            ggg::hal::StorageHandle_t& outHandle) = 0;
};

} // namespace udpcl
} // namespace muon

#endif // MUON_UDPCL_I_UDP_DIALECT_H
