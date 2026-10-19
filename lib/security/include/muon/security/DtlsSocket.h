/**
 * @file DtlsSocket.h
 * @brief High-performance DTLS secure datagram socket for DTN (UDPCL).
 *
 * @author Alberto Soncini <alberto.soncini3@studio.unibo.it>
 * @author Supervisor: Carlo Caini <carlo.caini@unibo.it>
 * @copyright Copyright (c) 2026 Alma Mater Studiorum, University of Bologna.
 */

#ifndef MUON_SECURITY_DTLS_SOCKET_H
#define MUON_SECURITY_DTLS_SOCKET_H

#include <muon/security/ISecureSocket.h>

namespace muon {
namespace security {

class DtlsSocket : public ISecureSocket {
private:
    void* _sslCtx;
    void* _ssl;
    void* _bio;
    intptr_t _rawFd;
    bool _isServer;
    bool _handshakeDone;
    char _cipherName[64];

public:
    DtlsSocket();
    ~DtlsSocket() override;

    bool init(const TlsConfig& config) override;
    bool attachSocket(intptr_t socketHandle, bool isServer) override;
    
    int performHandshake() override;
    bool isHandshakeComplete() const override { return _handshakeDone; }

    int writeData(const uint8_t* data, size_t len) override;
    int readData(uint8_t* dest, size_t maxLen) override;
    
    void close() override;
    const char* getPeerCipher() const override { return _cipherName; }
};

} // namespace security
} // namespace muon

#endif // MUON_SECURITY_DTLS_SOCKET_H
