/**
 * @file TcpServer.cpp
 * @brief Implementation of cross-platform zero-malloc TCP server listener.
 *
 * @author Alberto Soncini <alberto.soncini3@studio.unibo.it>
 * @author Supervisor: Carlo Caini <carlo.caini@unibo.it>
 * @copyright Copyright (c) 2026 Alma Mater Studiorum, University of Bologna.
 */

#include <muon/net/TcpServer.h>
#include <string.h>

namespace muon {
namespace net {

TcpServer::TcpServer()
    : _listenSock(MUON_INVALID_SOCKET),
      _listenPort(0),
      _isNonBlocking(false)
{
}

TcpServer::~TcpServer() {
    close();
}

bool TcpServer::listen(uint16_t port, int backlog, bool nonBlocking) {
    if (!initNetworkSubsystem()) {
        return false;
    }

    close();

    _listenSock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (_listenSock == MUON_INVALID_SOCKET) {
        return false;
    }

    int reuse = 1;
    setsockopt(_listenSock, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&reuse), sizeof(reuse));

    struct sockaddr_in addr = {};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons(port);

    if (bind(_listenSock, reinterpret_cast<struct sockaddr*>(&addr), sizeof(addr)) == MUON_SOCKET_ERROR) {
        close();
        return false;
    }

    if (::listen(_listenSock, backlog) == MUON_SOCKET_ERROR) {
        close();
        return false;
    }

    if (port == 0) {
        struct sockaddr_in boundAddr = {};
        socklen_t addrLen = sizeof(boundAddr);
        if (getsockname(_listenSock, reinterpret_cast<struct sockaddr*>(&boundAddr), &addrLen) == 0) {
            _listenPort = ntohs(boundAddr.sin_port);
        }
    } else {
        _listenPort = port;
    }

    if (nonBlocking) {
        if (!setSocketNonBlocking(_listenSock, true)) {
            close();
            return false;
        }
    }

    _isNonBlocking = nonBlocking;
    return true;
}

bool TcpServer::accept(TcpSocket& outClientSocket,
                      char* outClientIp,
                      size_t maxIpLen,
                      uint16_t* outClientPort)
{
    if (_listenSock == MUON_INVALID_SOCKET) {
        return false;
    }

    struct sockaddr_in clientAddr = {};
    socklen_t clientLen = sizeof(clientAddr);

    socket_handle_t clientSock = ::accept(_listenSock,
                                          reinterpret_cast<struct sockaddr*>(&clientAddr),
                                          &clientLen);

    if (clientSock == MUON_INVALID_SOCKET) {
        return false; // In non-blocking mode, returns false if no client is pending
    }

    outClientSocket.attach(clientSock, _isNonBlocking);

    if (outClientIp && maxIpLen > 0) {
        inet_ntop(AF_INET, &clientAddr.sin_addr, outClientIp, static_cast<socklen_t>(maxIpLen));
    }
    if (outClientPort) {
        *outClientPort = ntohs(clientAddr.sin_port);
    }

    return true;
}

void TcpServer::close() {
    if (_listenSock != MUON_INVALID_SOCKET) {
        closeSocketHandle(_listenSock);
        _listenSock = MUON_INVALID_SOCKET;
    }
    _listenPort = 0;
    _isNonBlocking = false;
}

} // namespace net
} // namespace muon
