#pragma once

#include <RetroGBm/INetworkOutput.h>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#define WIN32_LEAN_AND_MEAN
#include <WinSock2.h>

// Posted to the notify window whenever the link state changes. Call GetStatus to read it.
constexpr UINT WM_APP_LINK_CHANGED = WM_APP + 1;

enum class LinkState
{
	None,     // Not hosting or joining
	Hosting,  // Waiting for a player to join
	Joining,  // Connecting to a host
	Linked,   // Exchanging data with the other player
	Lost,     // Was linked, then the other player left
	Failed,   // Hosting or joining could not start
};

struct LinkStatus
{
	LinkState state = LinkState::None;
	bool is_host = false;
	std::string peer_address;
	std::string message;
	std::chrono::steady_clock::time_point linked_since;
	uint64_t bytes_exchanged = 0;
};

struct LocalAddress
{
	std::string address;
	std::wstring network; // Adapter name, such as Wi-Fi or Ethernet
};

// Link cable over TCP. Each serial byte is sent as two bytes, 0xFF then the data byte,
// the same framing as the Android build, so either side can host.
class WinNetworkOutput : public INetworkOutput
{
public:
	static constexpr int Port = 54000;

	WinNetworkOutput() = default;
	virtual ~WinNetworkOutput();

	void SendData(uint8_t data) override;

	// Window that receives WM_APP_LINK_CHANGED
	void SetNotifyWindow(HWND hwnd);

	// Starts listening for one player. Returns false and sets Failed if the port can't be opened.
	bool Host();

	// Connects in the background. The result arrives as a state change.
	void Join(const std::string& address);

	// Ends any session and returns to None
	void Disconnect();

	LinkStatus GetStatus();

	// IPv4 addresses another device can join on, best first: adapters with a gateway, then Wi-Fi, then Ethernet
	static std::vector<LocalAddress> GetLocalAddresses();

private:
	void Run(bool host, std::string address);
	SOCKET AcceptPeer();
	SOCKET ConnectPeer(const std::string& address);
	void ReceiveLoop(SOCKET peer);

	void SetState(LinkState state, const std::string& message = "");
	void StopThread();

	std::mutex m_Mutex;
	LinkStatus m_Status;
	HWND m_NotifyHwnd = NULL;

	SOCKET m_ListenSocket = INVALID_SOCKET;
	SOCKET m_PeerSocket = INVALID_SOCKET;

	std::atomic_bool m_Stop = false;
	std::atomic<uint64_t> m_BytesExchanged = 0;
	std::thread m_Thread;
};
