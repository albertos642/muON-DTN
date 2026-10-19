/**
 * @file UdpSocket.cpp
 * @brief Implementation of cross-platform zero-malloc UDP socket.
 *
 * @author Alberto Soncini <alberto.soncini3@studio.unibo.it>
 * @author Supervisor: Carlo Caini <carlo.caini@unibo.it>
 * @copyright Copyright (c) 2026 Alma Mater Studiorum, University of Bologna.
 */

#include <muon/net/UdpSocket.h>
#include <string.h>

namespace muon {
namespace net {

UdpSocket::UdpSocket()
    : _sock(MUON_INVALID_SOCKET),
      _localPort(0),
      _isNonBlocking(false)
{
}

UdpSocket::~UdpSocket() {
    close();
}

bool UdpSocket::open(uint16_t localPort, bool nonBlocking) {
    if (!initNetworkSubsystem()) {
        return false;
    }

    close();

    _sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (_sock == MUON_INVALID_SOCKET) {
        return false;
    }

    // Set SO_REUSEADDR
    int reuse = 1;
    setsockopt(_sock, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&reuse), sizeof(reuse));

    // Bind if localPort is specified or 0 (any ephemeral port)
    struct sockaddr_in addr = {};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons(localPort);

    if (bind(_sock, reinterpret_cast<struct sockaddr*>(&addr), sizeof(addr)) == MUON_SOCKET_ERROR) {
        close();
        return false;
    }

    if (localPort == 0) {
        struct sockaddr_in boundAddr = {};
        socklen_t addrLen = sizeof(boundAddr);
        if (getsockname(_sock, reinterpret_cast<struct sockaddr*>(&boundAddr), &addrLen) == 0) {
            _localPort = ntohs(boundAddr.sin_port);
        }
    } else {
        _localPort = localPort;
    }

    if (nonBlocking) {
        if (!setSocketNonBlocking(_sock, true)) {
            close();
            return false;
        }
    }

    _isNonBlocking = nonBlocking;
    return true;
}

void UdpSocket::close() {
    if (_sock != MUON_INVALID_SOCKET) {
        closeSocketHandle(_sock);
        _sock = MUON_INVALID_SOCKET;
    }
    _localPort = 0;
    _isNonBlocking = false;
}

int UdpSocket::sendTo(const uint8_t* data, size_t len, const char* remoteIp, uint16_t remotePort) {
    if (_sock == MUON_INVALID_SOCKET || !data || !remoteIp) {
        return -1;
    }

    struct sockaddr_in dest = {};
    dest.sin_family = AF_INET;
    dest.sin_port = htons(remotePort);
    if (inet_pton(AF_INET, remoteIp, &dest.sin_addr) <= 0) {
        return -1;
    }

    int sent = sendto(_sock,
                      reinterpret_cast<const char*>(data),
                      static_cast<int>(len),
                      0,
                      reinterpret_cast<struct sockaddr*>(&dest),
                      sizeof(dest));
    return sent;
}

int UdpSocket::recvFrom(uint8_t* buffer,
                       size_t maxLen,
                       char* outRemoteIp,
                       size_t maxIpLen,
                       uint16_t* outRemotePort)
{
    if (_sock == MUON_INVALID_SOCKET || !buffer || maxLen == 0) {
        return -1;
    }

    struct sockaddr_in src = {};
    socklen_t srcLen = sizeof(src);

    int received = recvfrom(_sock,
                            reinterpret_cast<char*>(buffer),
                            static_cast<int>(maxLen),
                            0,
                            reinterpret_cast<struct sockaddr*>(&src),
                            &srcLen);

    if (received == MUON_SOCKET_ERROR) {
        if (isWouldBlock()) {
            return 0; // Non-blocking: no packet available right now
        }
        return -1; // Real socket error
    }

    if (received >= 0) {
        if (outRemoteIp && maxIpLen > 0) {
            inet_ntop(AF_INET, &src.sin_addr, outRemoteIp, static_cast<socklen_t>(maxIpLen));
        }
        if (outRemotePort) {
            *outRemotePort = ntohs(src.sin_port);
        }
    }

    return received;
}

} // namespace net
} // namespace muon
