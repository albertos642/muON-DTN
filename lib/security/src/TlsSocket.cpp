/**
 * @file TlsSocket.cpp
 * @brief Implementation of high-performance TLS 1.3 / mTLS secure stream socket.
 *
 * @author Alberto Soncini <alberto.soncini3@studio.unibo.it>
 * @author Supervisor: Carlo Caini <carlo.caini@unibo.it>
 * @copyright Copyright (c) 2026 Alma Mater Studiorum, University of Bologna.
 */

#include <muon/security/TlsSocket.h>
#include <muon/net/SocketCommon.h>
#include <string.h>

#if defined(TARGET_NATIVE) || defined(GGG_TARGET_NATIVE) || defined(MUON_USE_OPENSSL)

#include <openssl/ssl.h>
#include <openssl/err.h>
#include <openssl/bio.h>
#include <openssl/x509.h>

namespace muon {
namespace security {

TlsSocket::TlsSocket()
    : _sslCtx(nullptr),
      _ssl(nullptr),
      _rawFd(-1),
      _isServer(false),
      _handshakeDone(false) {
    _cipherName[0] = '\0';
}

TlsSocket::~TlsSocket() {
    close();
}

bool TlsSocket::init(const TlsConfig& config) {
    close();

    _isServer = (config.role == TlsRole::SERVER);
    const SSL_METHOD* method = _isServer ? TLS_server_method() : TLS_client_method();
    if (!method) {
        return false;
    }

    SSL_CTX* ctx = SSL_CTX_new(method);
    if (!ctx) {
        return false;
    }

    // Enforce TLS 1.2 / TLS 1.3 (RFC 9174 Section 5.1 mandates TLS 1.3 minimum for TCPCLv4)
    SSL_CTX_set_min_proto_version(ctx, TLS1_2_VERSION);

    // Verification configuration
    int mode = SSL_VERIFY_NONE;
    if (config.verifyMode == TlsVerifyMode::VERIFY_PEER) {
        mode = SSL_VERIFY_PEER;
    } else if (config.verifyMode == TlsVerifyMode::MUTUAL_TLS) {
        mode = SSL_VERIFY_PEER | SSL_VERIFY_FAIL_IF_NO_PEER_CERT;
    }
    SSL_CTX_set_verify(ctx, mode, nullptr);

    // CA Certificate loading
    if (config.caCertPem && config.caCertPem[0] != '\0') {
        if (strncmp(config.caCertPem, "-----BEGIN", 10) == 0) {
            BIO* bio = BIO_new_mem_buf(config.caCertPem, -1);
            if (bio) {
                X509* cert = PEM_read_bio_X509(bio, nullptr, nullptr, nullptr);
                if (cert) {
                    X509_STORE_add_cert(SSL_CTX_get_cert_store(ctx), cert);
                    X509_free(cert);
                }
                BIO_free(bio);
            }
        } else {
            SSL_CTX_load_verify_locations(ctx, config.caCertPem, nullptr);
        }
    }

    // Entity Certificate loading
    if (config.clientCertPem && config.clientCertPem[0] != '\0') {
        if (strncmp(config.clientCertPem, "-----BEGIN", 10) == 0) {
            BIO* bio = BIO_new_mem_buf(config.clientCertPem, -1);
            if (bio) {
                X509* cert = PEM_read_bio_X509(bio, nullptr, nullptr, nullptr);
                if (cert) {
                    SSL_CTX_use_certificate(ctx, cert);
                    X509_free(cert);
                }
                BIO_free(bio);
            }
        } else {
            SSL_CTX_use_certificate_file(ctx, config.clientCertPem, SSL_FILETYPE_PEM);
        }
    }

    // Private key loading
    if (config.privateKeyPem && config.privateKeyPem[0] != '\0') {
        if (strncmp(config.privateKeyPem, "-----BEGIN", 10) == 0) {
            BIO* bio = BIO_new_mem_buf(config.privateKeyPem, -1);
            if (bio) {
                EVP_PKEY* pkey = PEM_read_bio_PrivateKey(bio, nullptr, nullptr, nullptr);
                if (pkey) {
                    SSL_CTX_use_PrivateKey(ctx, pkey);
                    EVP_PKEY_free(pkey);
                }
                BIO_free(bio);
            }
        } else {
            SSL_CTX_use_PrivateKey_file(ctx, config.privateKeyPem, SSL_FILETYPE_PEM);
        }
    }

    _sslCtx = ctx;
    return true;
}

bool TlsSocket::attachSocket(intptr_t socketHandle, bool isServer) {
    if (!_sslCtx || socketHandle == -1) {
        return false;
    }

    _rawFd = socketHandle;
    _isServer = isServer;
    _handshakeDone = false;

    muon::net::setSocketNonBlocking((socket_handle_t)socketHandle, true);

    SSL* ssl = SSL_new((SSL_CTX*)_sslCtx);
    if (!ssl) {
        return false;
    }

    SSL_set_fd(ssl, (int)socketHandle);
    if (_isServer) {
        SSL_set_accept_state(ssl);
    } else {
        SSL_set_connect_state(ssl);
    }

    _ssl = ssl;
    return true;
}

int TlsSocket::performHandshake() {
    if (!_ssl) {
        return -1;
    }
    if (_handshakeDone) {
        return 1;
    }

    int ret = SSL_do_handshake((SSL*)_ssl);
    if (ret == 1) {
        _handshakeDone = true;
        const char* c = SSL_get_cipher_name((SSL*)_ssl);
        if (c) {
            strncpy(_cipherName, c, sizeof(_cipherName) - 1);
            _cipherName[sizeof(_cipherName) - 1] = '\0';
        }
        return 1;
    }

    int err = SSL_get_error((SSL*)_ssl, ret);
    if (err == SSL_ERROR_WANT_READ || err == SSL_ERROR_WANT_WRITE) {
        return 0; // In progress (non-blocking)
    }

    return -1; // Fatal handshake failure
}

int TlsSocket::writeData(const uint8_t* data, size_t len) {
    if (!_ssl || !_handshakeDone || !data || len == 0) {
        return -1;
    }

    int written = SSL_write((SSL*)_ssl, data, (int)len);
    if (written > 0) {
        return written;
    }

    int err = SSL_get_error((SSL*)_ssl, written);
    if (err == SSL_ERROR_WANT_WRITE || err == SSL_ERROR_WANT_READ) {
        return 0; // Would block
    }

    return -1;
}

int TlsSocket::readData(uint8_t* dest, size_t maxLen) {
    if (!_ssl || !_handshakeDone || !dest || maxLen == 0) {
        return -1;
    }

    int bytesRead = SSL_read((SSL*)_ssl, dest, (int)maxLen);
    if (bytesRead > 0) {
        return bytesRead;
    }

    if (bytesRead == 0) {
        return -2; // Peer cleanly closed
    }

    int err = SSL_get_error((SSL*)_ssl, bytesRead);
    if (err == SSL_ERROR_WANT_READ || err == SSL_ERROR_WANT_WRITE) {
        return 0; // Would block
    }

    return -1;
}

void TlsSocket::close() {
    if (_ssl) {
        SSL_shutdown((SSL*)_ssl);
        SSL_free((SSL*)_ssl);
        _ssl = nullptr;
    }
    if (_sslCtx) {
        SSL_CTX_free((SSL_CTX*)_sslCtx);
        _sslCtx = nullptr;
    }
    _rawFd = -1;
    _handshakeDone = false;
    _cipherName[0] = '\0';
}

} // namespace security
} // namespace muon

#else

namespace muon {
namespace security {

TlsSocket::TlsSocket() : _sslCtx(nullptr), _ssl(nullptr), _rawFd(-1), _isServer(false), _handshakeDone(false) { _cipherName[0] = '\0'; }
TlsSocket::~TlsSocket() { close(); }
bool TlsSocket::init(const TlsConfig&) { return false; }
bool TlsSocket::attachSocket(intptr_t, bool) { return false; }
int TlsSocket::performHandshake() { return -1; }
int TlsSocket::writeData(const uint8_t*, size_t) { return -1; }
int TlsSocket::readData(uint8_t*, size_t) { return -1; }
void TlsSocket::close() {}

} // namespace security
} // namespace muon

#endif
