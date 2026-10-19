/**
 * @file TlsConfig.h
 * @brief Configuration parameters for TLS 1.3, DTLS, and mutual authentication (mTLS).
 *
 * @author Alberto Soncini <alberto.soncini3@studio.unibo.it>
 * @author Supervisor: Carlo Caini <carlo.caini@unibo.it>
 * @copyright Copyright (c) 2026 Alma Mater Studiorum, University of Bologna.
 */

#ifndef MUON_SECURITY_TLS_CONFIG_H
#define MUON_SECURITY_TLS_CONFIG_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

namespace muon {
namespace security {

enum class TlsRole : uint8_t {
    CLIENT = 0,
    SERVER = 1
};

enum class TlsVerifyMode : uint8_t {
    NONE = 0,             // No peer certificate verification
    VERIFY_PEER = 1,      // Verify peer certificate against CA
    MUTUAL_TLS = 2        // Enforce mTLS: peer MUST provide a valid certificate
};

struct TlsConfig {
    TlsRole role;
    TlsVerifyMode verifyMode;
    const char* caCertPem;      // CA certificate PEM string or file path
    const char* clientCertPem;  // Client / Server certificate PEM string or file path
    const char* privateKeyPem;  // Private key PEM string or file path
    const char* sniHostname;    // SNI hostname for client handshake (optional)

    TlsConfig()
        : role(TlsRole::CLIENT),
          verifyMode(TlsVerifyMode::NONE),
          caCertPem(nullptr),
          clientCertPem(nullptr),
          privateKeyPem(nullptr),
          sniHostname(nullptr) {}
};

} // namespace security
} // namespace muon

#endif // MUON_SECURITY_TLS_CONFIG_H
