/**
 * @file TcpServer.h
 * @brief Zero-malloc non-blocking TCP server listener wrapper.
 *
 * @author Alberto Soncini <alberto.soncini3@studio.unibo.it>
 * @author Supervisor: Carlo Caini <carlo.caini@unibo.it>
 * @copyright Copyright (c) 2026 Alma Mater Studiorum, University of Bologna.
 */

#ifndef MUON_NET_TCP_SERVER_H
#define MUON_NET_TCP_SERVER_H

#include <muon/net/SocketCommon.h>
#include <muon/net/TcpSocket.h>

namespace muon {
namespace net {

class TcpServer {
private:
    socket_handle_t _listenSock;
    uint16_t _listenPort;
    bool _isNonBlocking;

public:
    TcpServer();
    ~TcpServer();

    /**
     * @brief Opens a listening socket on the specified port.
     * @param port TCP port to bind and listen on.
     * @param backlog Maximum pending connection queue depth.
     * @param nonBlocking If true, accept() will return immediately without blocking.
     * @return true if socket was created, bound, and placed in listen mode.
     */
    bool listen(uint16_t port, int backlog = 2, bool nonBlocking = true);

    /**
     * @brief Accepts an incoming client connection.
     * @param outClientSocket Attached with the accepted client connection.
     * @param outClientIp Optional buffer for client IPv4 string.
     * @param maxIpLen Length of outClientIp buffer.
     * @param outClientPort Optional pointer for client source port.
     * @return true if a client was accepted, false if no client is pending (would block) or error.
     */
    bool accept(TcpSocket& outClientSocket,
                char* outClientIp = nullptr,
                size_t maxIpLen = 0,
                uint16_t* outClientPort = nullptr);

    /**
     * @brief Stops listening and closes the socket.
     */
    void close();

    bool isListening() const {
        return (_listenSock != MUON_INVALID_SOCKET);
    }

    uint16_t getListenPort() const {
        return _listenPort;
    }

    socket_handle_t getHandle() const {
        return _listenSock;
    }
};

} // namespace net
} // namespace muon

#endif // MUON_NET_TCP_SERVER_H
