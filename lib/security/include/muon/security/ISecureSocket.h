/**
 * @file ISecureSocket.h
 * @brief Abstract transport interface for secure TLS / DTLS sockets.
 *
 * @author Alberto Soncini <alberto.soncini3@studio.unibo.it>
 * @author Supervisor: Carlo Caini <carlo.caini@unibo.it>
 * @copyright Copyright (c) 2026 Alma Mater Studiorum, University of Bologna.
 */

#ifndef MUON_SECURITY_I_SECURE_SOCKET_H
#define MUON_SECURITY_I_SECURE_SOCKET_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include <muon/security/TlsConfig.h>

namespace muon {
namespace security {

class ISecureSocket {
public:
    virtual ~ISecureSocket() = default;

    virtual bool init(const TlsConfig& config) = 0;
    virtual bool attachSocket(intptr_t socketHandle, bool isServer) = 0;
    
    // Handshake step: returns 1 if complete, 0 if would block (in-progress), -1 on error
    virtual int performHandshake() = 0;
    virtual bool isHandshakeComplete() const = 0;

    virtual int writeData(const uint8_t* data, size_t len) = 0;
    virtual int readData(uint8_t* dest, size_t maxLen) = 0;
    
    virtual void close() = 0;
    virtual const char* getPeerCipher() const = 0;
};

} // namespace security
} // namespace muon

#endif // MUON_SECURITY_I_SECURE_SOCKET_H
