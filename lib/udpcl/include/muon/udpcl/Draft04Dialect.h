/**
 * @file Draft04Dialect.h
 * @brief Experimental draft-ietf-dtn-udpcl-04 implementation (Framed UDP).
 *
 * @author Alberto Soncini <alberto.soncini3@studio.unibo.it>
 * @author Supervisor: Carlo Caini <carlo.caini@unibo.it>
 * @copyright Copyright (c) 2026 Alma Mater Studiorum, University of Bologna.
 */

#ifndef MUON_UDPCL_DRAFT04_DIALECT_H
#define MUON_UDPCL_DRAFT04_DIALECT_H

#include <muon/udpcl/IUdpDialect.h>

namespace muon {
namespace udpcl {

/**
 * @brief Framed UDP Dialect (draft-ietf-dtn-udpcl-04):
 * - Header: [Type (1B) | Flags (1B) | Session/Seq (2B BE)] (4 octets)
 * - Type 0x01 = DATA, 0x02 = ACK, 0x03 = PING (Keepalive), 0x04 = PONG
 */
class Draft04Dialect : public IUdpDialect {
public:
    static constexpr uint8_t TYPE_DATA = 0x01;
    static constexpr uint8_t TYPE_ACK  = 0x02;
    static constexpr uint8_t TYPE_PING = 0x03;
    static constexpr uint8_t TYPE_PONG = 0x04;

    UdpDialectType getType() const override {
        return UdpDialectType::DRAFT_04;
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

#endif // MUON_UDPCL_DRAFT04_DIALECT_H
