#include "Networking/WinNetworkOutput.h"
#include <WS2tcpip.h>
#include <iphlpapi.h>
#pragma comment(lib, "iphlpapi.lib")

#include <algorithm>

#include <RetroGBm/Logger.h>
#include <RetroGBm/CgbEmulator.h>

namespace
{
	// How often blocking waits check whether the session was stopped
	constexpr int PollMilliseconds = 250;

	constexpr int JoinTimeoutMilliseconds = 5000;

	timeval PollInterval()
	{
		return timeval{ 0, PollMilliseconds * 1000 };
	}
}

WinNetworkOutput::~WinNetworkOutput()
{
	// The main window may already be gone
	this->SetNotifyWindow(NULL);
	this->Disconnect();
}

void WinNetworkOutput::SendData(uint8_t data)
{
	std::lock_guard lock(m_Mutex);
	if (m_PeerSocket == INVALID_SOCKET)
	{
		return;
	}

	const uint8_t message[2] = { 0xFF, data };
	if (send(m_PeerSocket, reinterpret_cast<const char*>(message), sizeof(message), 0) == sizeof(message))
	{
		m_BytesExchanged++;
	}
}

void WinNetworkOutput::SetNotifyWindow(HWND hwnd)
{
	std::lock_guard lock(m_Mutex);
	m_NotifyHwnd = hwnd;
}

bool WinNetworkOutput::Host()
{
	this->Disconnect();

	{
		std::lock_guard lock(m_Mutex);
		m_Status = LinkStatus();
		m_Status.is_host = true;
	}

	SOCKET listen_socket = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
	if (listen_socket == INVALID_SOCKET)
	{
		Logger::Error("Failed to create socket: " + std::to_string(WSAGetLastError()));
		SetState(LinkState::Failed, "Could not open a network socket.");
		return false;
	}

	// Stop another program from taking the port while we listen on it
	BOOL exclusive = TRUE;
	setsockopt(listen_socket, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*>(&exclusive), sizeof(exclusive));

	sockaddr_in addr = {};
	addr.sin_family = AF_INET;
	addr.sin_port = htons(Port);
	addr.sin_addr.s_addr = INADDR_ANY;

	if (bind(listen_socket, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == SOCKET_ERROR || listen(listen_socket, 1) == SOCKET_ERROR)
	{
		int error = WSAGetLastError();
		Logger::Error("Failed to listen on port " + std::to_string(Port) + ": " + std::to_string(error));
		closesocket(listen_socket);

		if (error == WSAEADDRINUSE || error == WSAEACCES)
		{
			SetState(LinkState::Failed, "Port " + std::to_string(Port) + " is already in use. Another copy of RetroGBm may be hosting.");
		}
		else
		{
			SetState(LinkState::Failed, "Could not open port " + std::to_string(Port) + ".");
		}

		return false;
	}

	{
		std::lock_guard lock(m_Mutex);
		m_ListenSocket = listen_socket;
	}

	Logger::Info("Listening on port " + std::to_string(Port));

	m_Stop = false;
	m_BytesExchanged = 0;
	SetState(LinkState::Hosting);
	m_Thread = std::thread(&WinNetworkOutput::Run, this, true, std::string());

	return true;
}

void WinNetworkOutput::Join(const std::string& address)
{
	this->Disconnect();

	{
		std::lock_guard lock(m_Mutex);
		m_Status = LinkStatus();
		m_Status.peer_address = address;
	}

	m_Stop = false;
	m_BytesExchanged = 0;
	SetState(LinkState::Joining);
	m_Thread = std::thread(&WinNetworkOutput::Run, this, false, address);
}

void WinNetworkOutput::Disconnect()
{
	StopThread();

	{
		std::lock_guard lock(m_Mutex);

		// Only left open if the session thread never ran
		if (m_ListenSocket != INVALID_SOCKET)
		{
			closesocket(m_ListenSocket);
			m_ListenSocket = INVALID_SOCKET;
		}

		bool was_idle = m_Status.state == LinkState::None;
		m_Status = LinkStatus();
		if (was_idle)
		{
			return;
		}
	}

	SetState(LinkState::None);
}

LinkStatus WinNetworkOutput::GetStatus()
{
	std::lock_guard lock(m_Mutex);
	LinkStatus status = m_Status;
	status.bytes_exchanged = m_BytesExchanged;
	return status;
}

std::vector<LocalAddress> WinNetworkOutput::GetLocalAddresses()
{
	const ULONG flags = GAA_FLAG_INCLUDE_GATEWAYS | GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER;

	ULONG size = 16 * 1024;
	std::vector<uint8_t> buffer(size);
	ULONG result = GetAdaptersAddresses(AF_INET, flags, nullptr, reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buffer.data()), &size);
	if (result == ERROR_BUFFER_OVERFLOW)
	{
		buffer.resize(size);
		result = GetAdaptersAddresses(AF_INET, flags, nullptr, reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buffer.data()), &size);
	}

	if (result != NO_ERROR)
	{
		return {};
	}

	struct Ranked
	{
		int rank;
		LocalAddress address;
	};

	std::vector<Ranked> ranked;
	for (auto adapter = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buffer.data()); adapter != nullptr; adapter = adapter->Next)
	{
		if (adapter->OperStatus != IfOperStatusUp || adapter->IfType == IF_TYPE_SOFTWARE_LOOPBACK)
		{
			continue;
		}

		// Virtual adapters (WSL, Hyper-V, VPNs) usually have no gateway, so rank them last
		int rank = 0;
		if (adapter->FirstGatewayAddress == nullptr) rank += 10;
		if (adapter->IfType == IF_TYPE_ETHERNET_CSMACD) rank += 1;
		else if (adapter->IfType != IF_TYPE_IEEE80211) rank += 2;

		for (auto unicast = adapter->FirstUnicastAddress; unicast != nullptr; unicast = unicast->Next)
		{
			auto addr = reinterpret_cast<sockaddr_in*>(unicast->Address.lpSockaddr);
			char text[INET_ADDRSTRLEN] = {};
			inet_ntop(AF_INET, &addr->sin_addr, text, sizeof(text));

			// Skip link-local addresses Windows assigns when there is no DHCP
			if (std::string(text).starts_with("169.254."))
			{
				continue;
			}

			ranked.push_back({ rank, { text, adapter->FriendlyName } });
		}
	}

	std::stable_sort(ranked.begin(), ranked.end(), [](const Ranked& a, const Ranked& b) { return a.rank < b.rank; });

	std::vector<LocalAddress> addresses;
	for (const auto& item : ranked)
	{
		addresses.push_back(item.address);
	}

	return addresses;
}

void WinNetworkOutput::Run(bool host, std::string address)
{
	SOCKET peer = host ? AcceptPeer() : ConnectPeer(address);
	if (peer == INVALID_SOCKET)
	{
		return;
	}

	// Link bytes are tiny and latency matters more than throughput
	BOOL no_delay = TRUE;
	setsockopt(peer, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&no_delay), sizeof(no_delay));

	{
		std::lock_guard lock(m_Mutex);
		if (m_Stop)
		{
			closesocket(peer);
			return;
		}

		m_PeerSocket = peer;
		m_Status.linked_since = std::chrono::steady_clock::now();
	}

	Logger::Info("Linked with " + GetStatus().peer_address);
	SetState(LinkState::Linked);

	ReceiveLoop(peer);

	{
		std::lock_guard lock(m_Mutex);
		m_PeerSocket = INVALID_SOCKET;
	}
	closesocket(peer);

	if (!m_Stop)
	{
		Logger::Info("Link lost");
		SetState(LinkState::Lost, "The other player left.");
	}
}

SOCKET WinNetworkOutput::AcceptPeer()
{
	SOCKET listen_socket = INVALID_SOCKET;
	{
		std::lock_guard lock(m_Mutex);
		listen_socket = m_ListenSocket;
	}

	SOCKET peer = INVALID_SOCKET;
	while (!m_Stop)
	{
		fd_set readable;
		FD_ZERO(&readable);
		FD_SET(listen_socket, &readable);

		timeval interval = PollInterval();
		int result = select(0, &readable, nullptr, nullptr, &interval);
		if (result == SOCKET_ERROR)
		{
			Logger::Error("Waiting for a player failed: " + std::to_string(WSAGetLastError()));
			SetState(LinkState::Failed, "Hosting stopped unexpectedly.");
			break;
		}

		if (result == 0)
		{
			continue;
		}

		sockaddr_in addr = {};
		int addr_length = sizeof(addr);
		peer = accept(listen_socket, reinterpret_cast<sockaddr*>(&addr), &addr_length);
		if (peer == INVALID_SOCKET)
		{
			continue;
		}

		char text[INET_ADDRSTRLEN] = {};
		inet_ntop(AF_INET, &addr.sin_addr, text, sizeof(text));

		std::lock_guard lock(m_Mutex);
		m_Status.peer_address = text;
		break;
	}

	// Only one player can link, so stop listening
	{
		std::lock_guard lock(m_Mutex);
		closesocket(m_ListenSocket);
		m_ListenSocket = INVALID_SOCKET;
	}

	return peer;
}

SOCKET WinNetworkOutput::ConnectPeer(const std::string& address)
{
	addrinfo hints = {};
	hints.ai_family = AF_INET;
	hints.ai_socktype = SOCK_STREAM;
	hints.ai_protocol = IPPROTO_TCP;

	addrinfo* result = nullptr;
	if (getaddrinfo(address.c_str(), std::to_string(Port).c_str(), &hints, &result) != 0 || result == nullptr)
	{
		if (!m_Stop) SetState(LinkState::Failed, "That isn't a valid IP address.");
		return INVALID_SOCKET;
	}

	sockaddr_in target = *reinterpret_cast<sockaddr_in*>(result->ai_addr);
	freeaddrinfo(result);

	SOCKET peer = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
	if (peer == INVALID_SOCKET)
	{
		if (!m_Stop) SetState(LinkState::Failed, "Could not open a network socket.");
		return INVALID_SOCKET;
	}

	// Connect without blocking so it can time out and be cancelled
	u_long non_blocking = 1;
	ioctlsocket(peer, FIONBIO, &non_blocking);

	Logger::Info("Connecting to " + address + ":" + std::to_string(Port));
	connect(peer, reinterpret_cast<sockaddr*>(&target), sizeof(target));

	std::string failure = "No answer after " + std::to_string(JoinTimeoutMilliseconds / 1000) + " seconds.";
	bool connected = false;

	for (int waited = 0; waited < JoinTimeoutMilliseconds && !m_Stop; waited += PollMilliseconds)
	{
		fd_set writable;
		fd_set failed;
		FD_ZERO(&writable);
		FD_ZERO(&failed);
		FD_SET(peer, &writable);
		FD_SET(peer, &failed);

		timeval interval = PollInterval();
		int ready = select(0, nullptr, &writable, &failed, &interval);
		if (ready == SOCKET_ERROR)
		{
			failure = "Could not connect.";
			break;
		}

		if (FD_ISSET(peer, &failed))
		{
			int error = 0;
			int length = sizeof(error);
			getsockopt(peer, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&error), &length);

			failure = (error == WSAECONNREFUSED)
				? "The address answered, but nothing is hosting there."
				: "Could not connect.";
			break;
		}

		if (FD_ISSET(peer, &writable))
		{
			connected = true;
			break;
		}
	}

	if (!connected)
	{
		closesocket(peer);
		if (!m_Stop)
		{
			Logger::Error("Failed to connect to " + address + ": " + failure);
			SetState(LinkState::Failed, failure);
		}

		return INVALID_SOCKET;
	}

	u_long blocking = 0;
	ioctlsocket(peer, FIONBIO, &blocking);

	return peer;
}

void WinNetworkOutput::ReceiveLoop(SOCKET peer)
{
	uint8_t message[2] = {};
	int received = 0;

	// TCP can split or merge messages, so collect whole 2-byte messages
	while (true)
	{
		int result = recv(peer, reinterpret_cast<char*>(message) + received, sizeof(message) - received, 0);
		if (result <= 0)
		{
			break;
		}

		received += result;
		if (received == sizeof(message))
		{
			received = 0;
			m_BytesExchanged++;

			if (CgbEmulator::Instance != nullptr)
			{
				CgbEmulator::Instance->LinkCableData(message[1]);
			}
		}
	}
}

void WinNetworkOutput::SetState(LinkState state, const std::string& message)
{
	HWND hwnd = NULL;
	{
		std::lock_guard lock(m_Mutex);
		m_Status.state = state;
		m_Status.message = message;
		hwnd = m_NotifyHwnd;
	}

	if (hwnd != NULL)
	{
		PostMessage(hwnd, WM_APP_LINK_CHANGED, 0, 0);
	}
}

void WinNetworkOutput::StopThread()
{
	m_Stop = true;

	// Wakes a blocked recv. Accept and connect check m_Stop between short waits.
	{
		std::lock_guard lock(m_Mutex);
		if (m_PeerSocket != INVALID_SOCKET)
		{
			shutdown(m_PeerSocket, SD_BOTH);
		}
	}

	if (m_Thread.joinable())
	{
		m_Thread.join();
	}
}
