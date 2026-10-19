/**
 * @file Rfc7122Dialect.h
 * @brief Standard IETF RFC 7122 implementation of the UDP Convergence Layer dialect.
 *
 * @author Alberto Soncini <alberto.soncini3@studio.unibo.it>
 * @author Supervisor: Carlo Caini <carlo.caini@unibo.it>
 * @copyright Copyright (c) 2026 Alma Mater Studiorum, University of Bologna.
 */

#ifndef MUON_UDPCL_RFC7122_DIALECT_H
#define MUON_UDPCL_RFC7122_DIALECT_H

#include <muon/udpcl/IUdpDialect.h>

namespace muon {
namespace udpcl {

/**
 * @brief Standard RFC 7122 Dialect:
 * - Each datagram contains exactly 1 raw BPv7 bundle.
 * - Keep-alive datagram is exactly 4 octets of zero (0x00 0x00 0x00 0x00).
 * - Zero convergence layer overhead.
 */
class Rfc7122Dialect : public IUdpDialect {
public:
    UdpDialectType getType() const override {
        return UdpDialectType::RFC7122;
    }

    bool isKeepalive(const uint8_t* data, size_t len) const override;
    size_t makeKeepalive(uint8_t* buffer, size_t maxLen) const override;

    int formatBundle(ggg::hal::IStorage* storage,
                     ggg::hal::StorageHandle_t handle,
                     uint8_t* txBuffer,
                     size_t maxLen) override;

    int parseBundle(const uint8_t* rxData,
                    size_t len,
                    ggg::hal::IStorage* storage,
                    ggg::hal::StorageHandle_t& outHandle) override;
};

} // namespace udpcl
} // namespace muon

#endif // MUON_UDPCL_RFC7122_DIALECT_H
