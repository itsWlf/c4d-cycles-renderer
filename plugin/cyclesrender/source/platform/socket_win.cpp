// SPDX-License-Identifier: Apache-2.0
// Windows implementation of platform/socket.h. Includes no Cinema 4D headers on purpose.

#ifdef _WIN32

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <winsock2.h>
#include <ws2tcpip.h>

#include "socket.h"

#pragma comment(lib, "ws2_32.lib")

namespace cyclesrender
{
namespace platform
{

// How long one wait lasts before the caller is asked whether to go on.
static const long WAIT_MICROSECONDS = 100000;

// The most bytes handed to one call: the calls take an int, a mesh can be larger.
static const int MAX_CHUNK = 1 << 24;

static bool StartWinsock()
{
	WSADATA data;
	return ::WSAStartup(MAKEWORD(2, 2), &data) == 0;
}

// Once per process. Several threads may open a connection at the same moment: a local static is initialised once.
static bool EnsureWinsock()
{
	static const bool started = StartWinsock();
	return started;
}

// Waits until the socket can send (or receive). False when the caller gives up. An error of the wait counts as
// "can": the call that follows reports it.
static bool WaitUntilReady(SOCKET handle, bool toSend, SocketGoOn goOn, const void* context)
{
	while (!goOn || goOn(context))
	{
		fd_set handles;
		FD_ZERO(&handles);
		FD_SET(handle, &handles);
		timeval timeout;
		timeout.tv_sec = 0;
		timeout.tv_usec = WAIT_MICROSECONDS;
		if (::select(0, toSend ? nullptr : &handles, toSend ? &handles : nullptr, nullptr, &timeout) != 0)
			return true;
	}
	return false;
}

SocketHandle SocketConnectLocal(unsigned short port)
{
	if (!EnsureWinsock())
		return NO_SOCKET;

	const SOCKET handle = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
	if (handle == INVALID_SOCKET)
		return NO_SOCKET;

	sockaddr_in address = {};
	address.sin_family = AF_INET;
	address.sin_port = htons(port);
	address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	if (::connect(handle, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) != 0)
	{
		::closesocket(handle);
		return NO_SOCKET;
	}

	// Requests are small and latency matters more than packet count.
	const BOOL noDelay = TRUE;
	::setsockopt(handle, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&noDelay), sizeof(noDelay));

	// From here on no call blocks: what has to wait does so in WaitUntilReady(), where the caller can give up. A
	// blocking send() to a Blender that hangs would not return.
	u_long nonBlocking = 1;
	if (::ioctlsocket(handle, FIONBIO, &nonBlocking) != 0)
	{
		::closesocket(handle);
		return NO_SOCKET;
	}
	return static_cast<SocketHandle>(handle);
}

bool SocketSend(SocketHandle socket, const void* data, long long size, SocketGoOn goOn, const void* context)
{
	const SOCKET handle = static_cast<SOCKET>(socket);
	const char* position = static_cast<const char*>(data);
	while (size > 0)
	{
		const int chunk = size > MAX_CHUNK ? MAX_CHUNK : static_cast<int>(size);
		const int sent = ::send(handle, position, chunk, 0);
		if (sent > 0)
		{
			position += sent;
			size -= sent;
		}
		else if (sent == 0 || ::WSAGetLastError() != WSAEWOULDBLOCK || !WaitUntilReady(handle, true, goOn, context))
		{
			return false;
		}
	}
	return true;
}

bool SocketReceive(SocketHandle socket, void* data, long long size, SocketGoOn goOn, const void* context)
{
	const SOCKET handle = static_cast<SOCKET>(socket);
	char* position = static_cast<char*>(data);
	while (size > 0)
	{
		const int chunk = size > MAX_CHUNK ? MAX_CHUNK : static_cast<int>(size);
		const int received = ::recv(handle, position, chunk, 0);
		if (received > 0)
		{
			position += received;
			size -= received;
		}
		else if (received == 0 || ::WSAGetLastError() != WSAEWOULDBLOCK || !WaitUntilReady(handle, false, goOn, context))
		{
			// (0: the other side closed the connection.)
			return false;
		}
	}
	return true;
}

void SocketClose(SocketHandle socket)
{
	if (socket == NO_SOCKET)
		return;
	::shutdown(static_cast<SOCKET>(socket), SD_BOTH);
	::closesocket(static_cast<SOCKET>(socket));
}

} // namespace platform
} // namespace cyclesrender

#endif // _WIN32
