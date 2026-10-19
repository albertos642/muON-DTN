/**
 * @file UdpSocket.h
 * @brief Zero-malloc UDP socket wrapper supporting non-blocking datagram I/O.
 *
 * @author Alberto Soncini <alberto.soncini3@studio.unibo.it>
 * @author Supervisor: Carlo Caini <carlo.caini@unibo.it>
 * @copyright Copyright (c) 2026 Alma Mater Studiorum, University of Bologna.
 */

#ifndef MUON_NET_UDP_SOCKET_H
#define MUON_NET_UDP_SOCKET_H

#include <muon/net/SocketCommon.h>

namespace muon {
namespace net {

class UdpSocket {
private:
    socket_handle_t _sock;
    uint16_t _localPort;
    bool _isNonBlocking;

public:
    UdpSocket();
    ~UdpSocket();

    /**
     * @brief Opens the UDP socket and optionally binds to a local port.
     * @param localPort Port number to bind to (0 for ephemeral).
     * @param nonBlocking If true, configures socket in non-blocking mode.
     * @return true if socket was created and bound successfully.
     */
    bool open(uint16_t localPort = 0, bool nonBlocking = true);

    /**
     * @brief Closes the UDP socket.
     */
    void close();

    bool isOpen() const {
        return (_sock != MUON_INVALID_SOCKET);
    }

    uint16_t getLocalPort() const {
        return _localPort;
    }

    socket_handle_t getHandle() const {
        return _sock;
    }

    /**
     * @brief Transmits a datagram to a specific remote IPv4 destination.
     * @param data Buffer pointer.
     * @param len Number of bytes to transmit.
     * @param remoteIp IPv4 address string (e.g. "192.168.1.100").
     * @param remotePort Destination UDP port.
     * @return Number of bytes transmitted, or -1 on error.
     */
    int sendTo(const uint8_t* data, size_t len, const char* remoteIp, uint16_t remotePort);

    /**
     * @brief Receives a datagram into a preallocated buffer.
     * @param buffer Storage buffer for incoming datagram.
     * @param maxLen Maximum buffer capacity.
     * @param outRemoteIp Optional output buffer for remote sender IPv4 address.
     * @param maxIpLen Capacity of outRemoteIp buffer.
     * @param outRemotePort Optional output pointer for remote sender port.
     * @return Number of bytes received, 0 if would block (no packet available), or -1 on error.
     */
    int recvFrom(uint8_t* buffer,
                 size_t maxLen,
                 char* outRemoteIp = nullptr,
                 size_t maxIpLen = 0,
                 uint16_t* outRemotePort = nullptr);
};

} // namespace net
} // namespace muon

#endif // MUON_NET_UDP_SOCKET_H
