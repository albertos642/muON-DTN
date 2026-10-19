/**
 * @file TcpSocket.h
 * @brief Zero-malloc TCP socket client supporting non-blocking connect, send, and receive.
 *
 * @author Alberto Soncini <alberto.soncini3@studio.unibo.it>
 * @author Supervisor: Carlo Caini <carlo.caini@unibo.it>
 * @copyright Copyright (c) 2026 Alma Mater Studiorum, University of Bologna.
 */

#ifndef MUON_NET_TCP_SOCKET_H
#define MUON_NET_TCP_SOCKET_H

#include <muon/net/SocketCommon.h>

namespace muon {
namespace net {

class TcpSocket {
public:
    static constexpr int RECV_WOULD_BLOCK = 0;
    static constexpr int RECV_ERROR       = -1;
    static constexpr int RECV_PEER_CLOSED = -2;

private:
    socket_handle_t _sock;
    bool _isConnected;
    bool _isConnecting;
    bool _isNonBlocking;

public:
    TcpSocket();
    ~TcpSocket();

    /**
     * @brief Initiates connection to remote IPv4 host.
     * @param remoteIp Target IPv4 string (e.g. "192.168.1.100").
     * @param remotePort Target TCP port.
     * @param nonBlocking If true, connection is performed asynchronously without blocking.
     * @return true if connected or connect initiated asynchronously.
     */
    bool connect(const char* remoteIp, uint16_t remotePort, bool nonBlocking = true);

    /**
     * @brief Checks if an asynchronous non-blocking connection attempt has completed.
     * @return true if successfully connected, false if still in progress or failed.
     */
    bool checkConnected();

    /**
     * @brief Closes the TCP connection.
     */
    void close();

    bool isConnected() const {
        return _isConnected;
    }

    bool isConnecting() const {
        return _isConnecting;
    }

    socket_handle_t getHandle() const {
        return _sock;
    }

    /**
     * @brief Attaches an existing connected socket (e.g. from TcpServer::accept).
     */
    void attach(socket_handle_t sock, bool nonBlocking = true);

    /**
     * @brief Sends data over the established connection.
     * @return Number of bytes transmitted, 0 if would block, or -1 on error.
     */
    int send(const uint8_t* data, size_t len);

    /**
     * @brief Receives incoming bytes into a preallocated buffer.
     * @return > 0 bytes received, RECV_WOULD_BLOCK (0) if no data available,
     *         RECV_PEER_CLOSED (-2) if peer cleanly disconnected, or RECV_ERROR (-1).
     */
    int recv(uint8_t* buffer, size_t maxLen);
};

} // namespace net
} // namespace muon

#endif // MUON_NET_TCP_SOCKET_H
