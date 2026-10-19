/**
 * @file TcpSocket.cpp
 * @brief Implementation of cross-platform zero-malloc TCP socket client.
 *
 * @author Alberto Soncini <alberto.soncini3@studio.unibo.it>
 * @author Supervisor: Carlo Caini <carlo.caini@unibo.it>
 * @copyright Copyright (c) 2026 Alma Mater Studiorum, University of Bologna.
 */

#include <muon/net/TcpSocket.h>
#include <string.h>

namespace muon {
namespace net {

TcpSocket::TcpSocket()
    : _sock(MUON_INVALID_SOCKET),
      _isConnected(false),
      _isConnecting(false),
      _isNonBlocking(false)
{
}

TcpSocket::~TcpSocket() {
    close();
}

bool TcpSocket::connect(const char* remoteIp, uint16_t remotePort, bool nonBlocking) {
    if (!initNetworkSubsystem()) {
        return false;
    }

    close();

    _sock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (_sock == MUON_INVALID_SOCKET) {
        return false;
    }

    if (nonBlocking) {
        if (!setSocketNonBlocking(_sock, true)) {
            close();
            return false;
        }
    }

    _isNonBlocking = nonBlocking;

    struct sockaddr_in dest = {};
    dest.sin_family = AF_INET;
    dest.sin_port = htons(remotePort);
    if (inet_pton(AF_INET, remoteIp, &dest.sin_addr) <= 0) {
        close();
        return false;
    }

    int res = ::connect(_sock, reinterpret_cast<struct sockaddr*>(&dest), sizeof(dest));
    if (res == 0) {
        _isConnected = true;
        _isConnecting = false;
        return true;
    }

    if (nonBlocking && isWouldBlock()) {
        _isConnected = false;
        _isConnecting = true;
        return true; // Asynchronous connection initiated
    }

    close();
    return false;
}

bool TcpSocket::checkConnected() {
    if (_isConnected) {
        return true;
    }
    if (!_isConnecting || _sock == MUON_INVALID_SOCKET) {
        return false;
    }

    fd_set writeSet;
    FD_ZERO(&writeSet);
    FD_SET(_sock, &writeSet);

    struct timeval tv = {0, 0}; // Non-blocking poll
    int selRes = select(static_cast<int>(_sock + 1), nullptr, &writeSet, nullptr, &tv);

    if (selRes > 0 && FD_ISSET(_sock, &writeSet)) {
        int so_error = 0;
        socklen_t len = sizeof(so_error);
        if (getsockopt(_sock, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&so_error), &len) == 0) {
            if (so_error == 0) {
                _isConnected = true;
                _isConnecting = false;
                return true;
            }
        }
        // Connection error
        close();
        return false;
    } else if (selRes < 0) {
        close();
        return false;
    }

    return false; // Still connecting
}

void TcpSocket::attach(socket_handle_t sock, bool nonBlocking) {
    close();
    _sock = sock;
    _isConnected = true;
    _isConnecting = false;
    _isNonBlocking = nonBlocking;
    if (nonBlocking && _sock != MUON_INVALID_SOCKET) {
        setSocketNonBlocking(_sock, true);
    }
}

void TcpSocket::close() {
    if (_sock != MUON_INVALID_SOCKET) {
        closeSocketHandle(_sock);
        _sock = MUON_INVALID_SOCKET;
    }
    _isConnected = false;
    _isConnecting = false;
    _isNonBlocking = false;
}

int TcpSocket::send(const uint8_t* data, size_t len) {
    if (_sock == MUON_INVALID_SOCKET || !data || len == 0 || !_isConnected) {
        return -1;
    }

    int sent = ::send(_sock, reinterpret_cast<const char*>(data), static_cast<int>(len), 0);
    if (sent == MUON_SOCKET_ERROR) {
        if (isWouldBlock()) {
            return 0; // Transmit buffer full, try again later
        }
        close();
        return -1;
    }
    return sent;
}

int TcpSocket::recv(uint8_t* buffer, size_t maxLen) {
    if (_sock == MUON_INVALID_SOCKET || !buffer || maxLen == 0 || !_isConnected) {
        return RECV_ERROR;
    }

    int received = ::recv(_sock, reinterpret_cast<char*>(buffer), static_cast<int>(maxLen), 0);
    if (received == 0) {
        // Peer cleanly closed connection
        close();
        return RECV_PEER_CLOSED;
    }

    if (received == MUON_SOCKET_ERROR) {
        if (isWouldBlock()) {
            return RECV_WOULD_BLOCK; // No data available right now
        }
        close();
        return RECV_ERROR;
    }

    return received;
}

} // namespace net
} // namespace muon
