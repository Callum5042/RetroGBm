#pragma once

#include "Networking/WinNetworkOutput.h"

#define WIN32_LEAN_AND_MEAN
#include <Windows.h>

#include <string>

class Application;

// Options > Link Play. Hosts or joins a link cable session over the network.
// The window doesn't own the session, so closing it keeps the link running.
class LinkPlayWindow
{
	Application* m_Application = nullptr;

public:
	LinkPlayWindow(Application* application);
	virtual ~LinkPlayWindow();

	// Opens the window, or brings it to the front
	void Show();
	void Destroy();

	inline bool IsOpen() const { return m_Hwnd != NULL; }

	// Called by the main window when the link state changes
	void OnLinkChanged();

	// Handles Tab, Enter and Esc for this window. Returns true if the message was consumed.
	bool HandleDialogMessage(MSG* msg);

	LRESULT HandleMessage(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);

private:
	void Create();
	void WindowCreate(int width, int height);
	void PaintBackground(HDC hdc);
	HWND m_Hwnd = NULL;
	std::wstring m_RegisterClassName = L"RetroGBm Link Play";

	// Layout: a grey window with a white, bordered page under the tab strip
	static const int m_ClientWidth = 460;
	static const int m_ClientHeight = 400;
	static const int m_Margin = 12;
	static const int m_ButtonWidth = 100;
	static const int m_ButtonHeight = 26;
	RECT m_Page = {};

	HFONT m_Font = NULL;
	HFONT m_BoldFont = NULL;
	HFONT m_AddressFont = NULL;
	HFONT m_MonoFont = NULL;
	HBRUSH m_BannerBrush = NULL;
	HBRUSH m_AddressBrush = NULL;
	COLORREF m_BannerColour = 0;

	enum class Tab { Host = 0, Join = 1 };
	Tab m_Tab = Tab::Host;

	// Updates every control from the link state
	void Refresh();
	void SelectTab(Tab tab);
	void SetBanner(const std::wstring& text, COLORREF colour);
	void OnAction();
	void CopyAddress();
	void UpdateLinkedDetails(const LinkStatus& status);

	LinkStatus m_Status;

	// This PC's address, as shown on the Host tab
	std::string m_HostIp;

	// Hosting, joining or linked: the other tab is locked
	bool IsActive() const;

	// Tabs
	HWND m_Tabs = NULL;
	static const UINT m_ControlTabsId = 101;

	// Shared
	HWND m_Banner = NULL;

	// Host tab
	HWND m_HostIntro = NULL;
	HWND m_HostAddressLabel = NULL;
	HWND m_HostAddress = NULL;
	HWND m_ButtonCopy = NULL;
	HWND m_HostNetwork = NULL;
	HWND m_HostHint = NULL;
	HWND m_HostFirewall = NULL;
	static const UINT m_ControlCopyId = 102;

	// Join tab
	HWND m_JoinLabel = NULL;
	HWND m_JoinEdit = NULL;
	HWND m_JoinHint = NULL;
	HWND m_JoinStatus = NULL;
	static const UINT m_ControlJoinEditId = 103;

	// Recent hosts, from settings.json. Clicking one fills the address, double-clicking joins.
	HWND m_RecentLabel = NULL;
	HWND m_RecentList = NULL;
	static const UINT m_ControlRecentListId = 105;
	void FillRecent();
	void PickRecent(int row, bool join);

	// Linked
	HWND m_LinkedLabels[4] = {};
	HWND m_LinkedValues[4] = {};
	HWND m_LinkedHint = NULL;
	static const UINT_PTR m_LinkedTimer = 1;

	// Buttons
	HWND m_ButtonAction = NULL;
	HWND m_ButtonClose = NULL;
	static const UINT m_ControlActionId = 104;
};
