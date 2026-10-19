/**
 * @file UdpclAutoNegotiator.h
 * @brief Dynamic runtime dialect autonegotiator for UDP Convergence Layer.
 *
 * @author Alberto Soncini <alberto.soncini3@studio.unibo.it>
 * @author Supervisor: Carlo Caini <carlo.caini@unibo.it>
 * @copyright Copyright (c) 2026 Alma Mater Studiorum, University of Bologna.
 */

#ifndef MUON_UDPCL_AUTO_NEGOTIATOR_H
#define MUON_UDPCL_AUTO_NEGOTIATOR_H

#include <muon/udpcl/IUdpDialect.h>
#include <muon/udpcl/Rfc7122Dialect.h>
#include <muon/udpcl/Draft04Dialect.h>

namespace muon {
namespace udpcl {

/**
 * @brief Dynamic autonegotiator for UDPCL.
 * Inspects incoming datagram headers to seamlessly distinguish between
 * standard RFC 7122 datagrams and framed draft-04 datagrams.
 */
class UdpclAutoNegotiator : public IUdpDialect {
private:
    Rfc7122Dialect _rfcDialect;
    Draft04Dialect _draftDialect;
    IUdpDialect*   _activeDialect;

public:
    UdpclAutoNegotiator();

    UdpDialectType getType() const override {
        return _activeDialect ? _activeDialect->getType() : UdpDialectType::RFC7122;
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

    IUdpDialect* getActiveDialect() const { return _activeDialect; }
};

} // namespace udpcl
} // namespace muon

#endif // MUON_UDPCL_AUTO_NEGOTIATOR_H
