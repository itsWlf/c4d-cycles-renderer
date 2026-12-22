// SPDX-License-Identifier: Apache-2.0
// TCP client sockets for talking to the bridge on this machine. Sending and receiving wait until all bytes are through,
// or until the caller's question says to stop.
//
// The implementation is per operating system and includes no Cinema 4D headers, because
// the system headers clash with them. For the same reason this header uses only plain C++ types.

#ifndef CYCLESRENDER_PLATFORM_SOCKET_H__
#define CYCLESRENDER_PLATFORM_SOCKET_H__

namespace cyclesrender
{
namespace platform
{

using SocketHandle = unsigned long long;
static const SocketHandle NO_SOCKET = ~0ull;

/// Asked about ten times a second while a transfer has to wait for the other side: false gives the transfer up. The
/// connection may then be in the middle of a message and is of no more use. @p context is the caller's own.
using SocketGoOn = bool (*)(const void* context);

/// Connects to a TCP port on this machine. Returns NO_SOCKET on failure.
SocketHandle SocketConnectLocal(unsigned short port);

/// Sends all bytes. Returns false when the connection failed or @p goOn gave up. Without @p goOn it waits for as long as
/// the connection stands.
bool SocketSend(SocketHandle socket, const void* data, long long size, SocketGoOn goOn = nullptr, const void* context = nullptr);

/// Receives exactly @p size bytes. Returns false when the connection closed or failed first, or @p goOn gave up. Without
/// @p goOn it waits for as long as the connection stands.
bool SocketReceive(SocketHandle socket, void* data, long long size, SocketGoOn goOn = nullptr, const void* context = nullptr);

/// Closes the socket. Safe to call with NO_SOCKET.
void SocketClose(SocketHandle socket);

} // namespace platform
} // namespace cyclesrender

#endif // CYCLESRENDER_PLATFORM_SOCKET_H__
