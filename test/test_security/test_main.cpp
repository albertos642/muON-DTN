/**
 * @file test_main.cpp
 * @brief Unit tests for TLS 1.3 / DTLS / mTLS security extensions in muON-DTN.
 *
 * @author Alberto Soncini <alberto.soncini3@studio.unibo.it>
 * @author Supervisor: Carlo Caini <carlo.caini@unibo.it>
 * @copyright Copyright (c) 2026 Alma Mater Studiorum, University of Bologna.
 */

#include <unity.h>
#include <string>
#include <string.h>

#include <muon/net/SocketCommon.h>
#include <muon/net/TcpSocket.h>
#include <muon/net/TcpServer.h>
#include <muon/security/TlsConfig.h>
#include <muon/security/TlsSocket.h>

#include <openssl/ssl.h>
#include <openssl/evp.h>
#include <openssl/rsa.h>
#include <openssl/x509.h>
#include <openssl/pem.h>

using namespace muon::net;
using namespace muon::security;

void setUp(void) {}
void tearDown(void) {}

static std::string s_certPem;
static std::string s_keyPem;

static bool generateSelfSignedCredentials() {
    EVP_PKEY_CTX* ctx = EVP_PKEY_CTX_new_id(EVP_PKEY_RSA, nullptr);
    if (!ctx) return false;
    if (EVP_PKEY_keygen_init(ctx) <= 0) {
        EVP_PKEY_CTX_free(ctx);
        return false;
    }
    if (EVP_PKEY_CTX_set_rsa_keygen_bits(ctx, 2048) <= 0) {
        EVP_PKEY_CTX_free(ctx);
        return false;
    }
    EVP_PKEY* pkey = nullptr;
    if (EVP_PKEY_keygen(ctx, &pkey) <= 0) {
        EVP_PKEY_CTX_free(ctx);
        return false;
    }
    EVP_PKEY_CTX_free(ctx);

    X509* x509 = X509_new();
    ASN1_INTEGER_set(X509_get_serialNumber(x509), 1);
    X509_gmtime_adj(X509_get_notBefore(x509), 0);
    X509_gmtime_adj(X509_get_notAfter(x509), 31536000L);
    X509_set_pubkey(x509, pkey);

    X509_NAME* name = X509_get_subject_name(x509);
    X509_NAME_add_entry_by_txt(name, "C", MBSTRING_ASC, (const unsigned char*)"IT", -1, -1, 0);
    X509_NAME_add_entry_by_txt(name, "O", MBSTRING_ASC, (const unsigned char*)"muON-DTN", -1, -1, 0);
    X509_NAME_add_entry_by_txt(name, "CN", MBSTRING_ASC, (const unsigned char*)"127.0.0.1", -1, -1, 0);
    X509_set_issuer_name(x509, name);

    X509_sign(x509, pkey, EVP_sha256());

    BIO* bioCert = BIO_new(BIO_s_mem());
    PEM_write_bio_X509(bioCert, x509);
    char* certData;
    long certLen = BIO_get_mem_data(bioCert, &certData);
    s_certPem.assign(certData, certLen);
    BIO_free(bioCert);

    BIO* bioKey = BIO_new(BIO_s_mem());
    PEM_write_bio_PrivateKey(bioKey, pkey, nullptr, nullptr, 0, nullptr, nullptr);
    char* keyData;
    long keyLen = BIO_get_mem_data(bioKey, &keyData);
    s_keyPem.assign(keyData, keyLen);
    BIO_free(bioKey);

    X509_free(x509);
    EVP_PKEY_free(pkey);
    return true;
}

void test_tls_config_init(void) {
    TlsConfig clientCfg;
    clientCfg.role = TlsRole::CLIENT;
    clientCfg.verifyMode = TlsVerifyMode::NONE;

    TlsSocket clientTls;
    TEST_ASSERT_TRUE(clientTls.init(clientCfg));

    TlsConfig serverCfg;
    serverCfg.role = TlsRole::SERVER;
    serverCfg.verifyMode = TlsVerifyMode::NONE;
    serverCfg.clientCertPem = s_certPem.c_str();
    serverCfg.privateKeyPem = s_keyPem.c_str();

    TlsSocket serverTls;
    TEST_ASSERT_TRUE(serverTls.init(serverCfg));
}

void test_tls_loopback_handshake_and_crypto(void) {
    uint16_t port = 24789;
    TcpServer server;
    TEST_ASSERT_TRUE(server.listen(port));

    TcpSocket clientSock;
    TEST_ASSERT_TRUE(clientSock.connect("127.0.0.1", port, false));

    TcpSocket srvSock;
    char clientIp[32];
    uint16_t clientPort = 0;
    while (!srvSock.isConnected()) {
        server.accept(srvSock, clientIp, sizeof(clientIp), &clientPort);
    }
    TEST_ASSERT_TRUE(srvSock.isConnected());

    // Setup TLS Server
    TlsConfig serverCfg;
    serverCfg.role = TlsRole::SERVER;
    serverCfg.verifyMode = TlsVerifyMode::NONE;
    serverCfg.clientCertPem = s_certPem.c_str();
    serverCfg.privateKeyPem = s_keyPem.c_str();

    TlsSocket serverTls;
    TEST_ASSERT_TRUE(serverTls.init(serverCfg));
    TEST_ASSERT_TRUE(serverTls.attachSocket(srvSock.getHandle(), true));

    // Setup TLS Client
    TlsConfig clientCfg;
    clientCfg.role = TlsRole::CLIENT;
    clientCfg.verifyMode = TlsVerifyMode::NONE;

    TlsSocket clientTls;
    TEST_ASSERT_TRUE(clientTls.init(clientCfg));
    TEST_ASSERT_TRUE(clientTls.attachSocket(clientSock.getHandle(), false));

    // Drive non-blocking TLS handshake until both complete
    int iter = 0;
    while ((!clientTls.isHandshakeComplete() || !serverTls.isHandshakeComplete()) && iter++ < 100) {
        if (!clientTls.isHandshakeComplete()) {
            clientTls.performHandshake();
        }
        if (!serverTls.isHandshakeComplete()) {
            serverTls.performHandshake();
        }
#if defined(_WIN32)
        Sleep(5);
#else
        usleep(5000);
#endif
    }

    TEST_ASSERT_TRUE(clientTls.isHandshakeComplete());
    TEST_ASSERT_TRUE(serverTls.isHandshakeComplete());
    TEST_ASSERT_NOT_NULL(clientTls.getPeerCipher());
    TEST_ASSERT_TRUE(strlen(clientTls.getPeerCipher()) > 0);

    // Send encrypted message from client to server
    const char* secretMsg = "MUON_DTN_TLS13_ENCRYPTED_BUNDLE_PAYLOAD";
    int sent = clientTls.writeData((const uint8_t*)secretMsg, strlen(secretMsg));
    TEST_ASSERT_EQUAL(strlen(secretMsg), sent);

    uint8_t rxBuf[128];
    memset(rxBuf, 0, sizeof(rxBuf));
    int received = 0;
    iter = 0;
    while (received <= 0 && iter++ < 50) {
        received = serverTls.readData(rxBuf, sizeof(rxBuf) - 1);
#if defined(_WIN32)
        Sleep(5);
#else
        usleep(5000);
#endif
    }
    TEST_ASSERT_EQUAL(strlen(secretMsg), received);
    TEST_ASSERT_EQUAL_STRING(secretMsg, (const char*)rxBuf);

    // Reply from server to client
    const char* replyMsg = "TLS13_ACK_FROM_SERVER";
    sent = serverTls.writeData((const uint8_t*)replyMsg, strlen(replyMsg));
    TEST_ASSERT_EQUAL(strlen(replyMsg), sent);

    memset(rxBuf, 0, sizeof(rxBuf));
    received = 0;
    iter = 0;
    while (received <= 0 && iter++ < 50) {
        received = clientTls.readData(rxBuf, sizeof(rxBuf) - 1);
#if defined(_WIN32)
        Sleep(5);
#else
        usleep(5000);
#endif
    }
    TEST_ASSERT_EQUAL(strlen(replyMsg), received);
    TEST_ASSERT_EQUAL_STRING(replyMsg, (const char*)rxBuf);

    clientTls.close();
    serverTls.close();
    clientSock.close();
    srvSock.close();
    server.close();
}

/**
 * @brief Test that mutual TLS (mTLS) rejects unauthenticated clients.
 */
void test_mtls_mutual_authentication_and_rejection(void) {
    uint16_t port = 24790;
    TcpServer server;
    TEST_ASSERT_TRUE(server.listen(port));

    TcpSocket clientSock;
    TEST_ASSERT_TRUE(clientSock.connect("127.0.0.1", port, false));

    TcpSocket srvSock;
    char clientIp[32];
    uint16_t clientPort = 0;
    while (!srvSock.isConnected()) {
        server.accept(srvSock, clientIp, sizeof(clientIp), &clientPort);
    }

    // Server requires MUTUAL_TLS
    TlsConfig serverCfg;
    serverCfg.role = TlsRole::SERVER;
    serverCfg.verifyMode = TlsVerifyMode::MUTUAL_TLS;
    serverCfg.caCertPem = s_certPem.c_str();
    serverCfg.clientCertPem = s_certPem.c_str();
    serverCfg.privateKeyPem = s_keyPem.c_str();

    TlsSocket serverTls;
    TEST_ASSERT_TRUE(serverTls.init(serverCfg));
    TEST_ASSERT_TRUE(serverTls.attachSocket(srvSock.getHandle(), true));

    // Client without client certificate -> Handshake MUST fail on server or client
    TlsConfig anonClientCfg;
    anonClientCfg.role = TlsRole::CLIENT;
    anonClientCfg.verifyMode = TlsVerifyMode::NONE;

    TlsSocket anonClientTls;
    TEST_ASSERT_TRUE(anonClientTls.init(anonClientCfg));
    TEST_ASSERT_TRUE(anonClientTls.attachSocket(clientSock.getHandle(), false));

    bool failed = false;
    for (int i = 0; i < 50; i++) {
        int rClient = anonClientTls.performHandshake();
        int rServer = serverTls.performHandshake();
        if (rClient == -1 || rServer == -1) {
            failed = true;
            break;
        }
#if defined(_WIN32)
        Sleep(5);
#else
        usleep(5000);
#endif
    }
    TEST_ASSERT_TRUE(failed);

    anonClientTls.close();
    serverTls.close();
    clientSock.close();
    srvSock.close();
    server.close();
}

int main(void) {
    UNITY_BEGIN();

    TEST_ASSERT_TRUE(generateSelfSignedCredentials());

    RUN_TEST(test_tls_config_init);
    RUN_TEST(test_tls_loopback_handshake_and_crypto);
    RUN_TEST(test_mtls_mutual_authentication_and_rejection);

    return UNITY_END();
}
