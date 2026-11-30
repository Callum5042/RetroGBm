#include "Windows/LinkPlayWindow.h"
#include "Application.h"
#include "Utilities/Utilities.h"

#include <CommCtrl.h>
#include <uxtheme.h>
#pragma comment(lib, "uxtheme.lib")

#include <chrono>

#include <format>
#include <string>

// Set theme
// https://docs.microsoft.com/en-gb/windows/win32/controls/cookbook-overview?redirectedfrom=MSDN
#pragma comment(linker,"\"/manifestdependency:type='win32' name = 'Microsoft.Windows.Common-Controls' version = '6.0.0.0' processorArchitecture = '*' publicKeyToken = '6595b64144ccf1df' language = '*'\"")

namespace
{
	static LinkPlayWindow* GetWindow(HWND hwnd, UINT uMsg, WPARAM wParam, LPARAM lParam)
	{
		LinkPlayWindow* window = nullptr;
		if (uMsg == WM_NCCREATE)
		{
			CREATESTRUCT* pCreate = reinterpret_cast<CREATESTRUCT*>(lParam);
			window = reinterpret_cast<LinkPlayWindow*>(pCreate->lpCreateParams);
			SetWindowLongPtr(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(window));
		}
		else
		{
			window = reinterpret_cast<LinkPlayWindow*>(GetWindowLongPtr(hwnd, GWLP_USERDATA));
		}

		return window;
	}

	static LRESULT CALLBACK MainWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
	{
		LinkPlayWindow* window = GetWindow(hwnd, msg, wParam, lParam);
		if (window == nullptr)
		{
			return DefWindowProc(hwnd, msg, wParam, lParam);
		}

		return window->HandleMessage(hwnd, msg, wParam, lParam);
	}

	const COLORREF TextGrey = RGB(92, 92, 92);
	const COLORREF PageBorder = RGB(200, 200, 200);
	const COLORREF AddressBackground = RGB(247, 247, 247);
	const COLORREF AddressBorder = RGB(224, 224, 224);

	const COLORREF BannerWaiting = RGB(255, 244, 206);
	const COLORREF BannerBusy = RGB(232, 241, 251);
	const COLORREF BannerLinked = RGB(223, 246, 221);
	const COLORREF BannerError = RGB(253, 231, 233);

	const int BoxPaddingX = 10;
	const int BoxPaddingY = 8;

	HWND CreateLabel(HWND parent, HFONT font, DWORD style, const wchar_t* text = L"")
	{
		HWND label = CreateWindowW(L"STATIC", text, WS_CHILD | SS_NOPREFIX | style, 0, 0, 0, 0, parent, nullptr, nullptr, nullptr);
		SendMessageW(label, WM_SETFONT, (WPARAM)font, TRUE);
		return label;
	}

	HWND CreateButton(HWND parent, HFONT font, const wchar_t* text, DWORD style, UINT id)
	{
		HWND button = CreateWindowW(L"BUTTON", text, WS_CHILD | WS_VISIBLE | WS_TABSTOP | style,
			0, 0, 0, 0, parent, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(id)), nullptr, nullptr);
		SendMessageW(button, WM_SETFONT, (WPARAM)font, TRUE);
		return button;
	}

	void SetVisible(HWND hwnd, bool visible)
	{
		ShowWindow(hwnd, visible ? SW_SHOW : SW_HIDE);
	}

	std::wstring Widen(const std::string& text)
	{
		return Utilities::ConvertToWString(text);
	}

	std::wstring FormatDuration(std::chrono::steady_clock::duration duration)
	{
		const auto minutes = std::chrono::duration_cast<std::chrono::minutes>(duration).count();
		if (minutes < 1)
		{
			return L"Less than a minute";
		}

		if (minutes < 60)
		{
			return std::format(L"{} min", minutes);
		}

		return std::format(L"{} h {} min", minutes / 60, minutes % 60);
	}

	std::wstring FormatCount(uint64_t value)
	{
		std::wstring digits = std::to_wstring(value);
		for (int i = static_cast<int>(digits.size()) - 3; i > 0; i -= 3)
		{
			digits.insert(static_cast<size_t>(i), L",");
		}

		return digits;
	}

	std::wstring GetText(HWND hwnd)
	{
		int length = GetWindowTextLengthW(hwnd);
		std::wstring text(static_cast<size_t>(length) + 1, L'\0');
		GetWindowTextW(hwnd, text.data(), length + 1);
		text.resize(static_cast<size_t>(length));
		return text;
	}

	// "Today", or a short date such as 28 Nov, from a YYYY-MM-DD string
	std::wstring FormatJoined(const std::string& date)
	{
		const auto today = std::chrono::year_month_day(std::chrono::floor<std::chrono::days>(
			std::chrono::current_zone()->to_local(std::chrono::system_clock::now())));

		if (date == std::format("{:%Y-%m-%d}", today))
		{
			return L"Today";
		}

		static const wchar_t* months[] = { L"Jan", L"Feb", L"Mar", L"Apr", L"May", L"Jun", L"Jul", L"Aug", L"Sep", L"Oct", L"Nov", L"Dec" };
		if (date.size() == 10 && date[4] == '-' && date[7] == '-')
		{
			int month = std::atoi(date.substr(5, 2).c_str());
			int day = std::atoi(date.substr(8, 2).c_str());
			if (month >= 1 && month <= 12 && day >= 1)
			{
				std::wstring text = std::format(L"{} {}", day, months[month - 1]);
				if (date.substr(0, 4) != std::format("{:%Y}", today))
				{
					text += L" " + std::wstring(date.begin(), date.begin() + 4);
				}

				return text;
			}
		}

		return L"";
	}

	std::string Trim(const std::wstring& text)
	{
		size_t first = text.find_first_not_of(L" \t");
		if (first == std::wstring::npos)
		{
			return "";
		}

		size_t last = text.find_last_not_of(L" \t");
		std::wstring trimmed = text.substr(first, last - first + 1);
		return std::string(trimmed.begin(), trimmed.end());
	}
}

LinkPlayWindow::LinkPlayWindow(Application* application) : m_Application(application)
{
}

LinkPlayWindow::~LinkPlayWindow()
{
	this->Destroy();
}

void LinkPlayWindow::Show()
{
	if (m_Hwnd == NULL)
	{
		Create();
	}

	OnLinkChanged();
	SetForegroundWindow(m_Hwnd);
}

void LinkPlayWindow::Create()
{
	this->WindowCreate(m_ClientWidth, m_ClientHeight);

	// Use the system message font (Segoe UI 9pt on Windows 10/11)
	{
		NONCLIENTMETRICS metrics = { sizeof(NONCLIENTMETRICS) };
		SystemParametersInfo(SPI_GETNONCLIENTMETRICS, sizeof(metrics), &metrics, 0);
		m_Font = CreateFontIndirect(&metrics.lfMessageFont);

		LOGFONT bold = metrics.lfMessageFont;
		bold.lfWeight = FW_SEMIBOLD;
		m_BoldFont = CreateFontIndirect(&bold);

		LOGFONT mono = metrics.lfMessageFont;
		wcscpy_s(mono.lfFaceName, L"Consolas");
		mono.lfHeight = MulDiv(mono.lfHeight, 7, 6);
		m_MonoFont = CreateFontIndirect(&mono);

		LOGFONT address = mono;
		address.lfHeight = MulDiv(metrics.lfMessageFont.lfHeight, 2, 1);
		m_AddressFont = CreateFontIndirect(&address);
	}

	m_AddressBrush = CreateSolidBrush(AddressBackground);

	INITCOMMONCONTROLSEX icex = { sizeof(INITCOMMONCONTROLSEX), ICC_TAB_CLASSES };
	InitCommonControlsEx(&icex);

	const int buttons_y = m_ClientHeight - m_Margin - m_ButtonHeight;

	// Tab strip only. The page under it is drawn by this window, so it can be white.
	m_Tabs = CreateWindowW(WC_TABCONTROL, L"",
		WS_CHILD | WS_VISIBLE | WS_TABSTOP,
		m_Margin, 10, m_ClientWidth - m_Margin * 2, 40,
		m_Hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(m_ControlTabsId)), nullptr, nullptr);

	SendMessageW(m_Tabs, WM_SETFONT, (WPARAM)m_Font, TRUE);

	TCITEMW tab = { 0 };
	tab.mask = TCIF_TEXT;
	tab.pszText = const_cast<wchar_t*>(L"Host");
	TabCtrl_InsertItem(m_Tabs, 0, &tab);
	tab.pszText = const_cast<wchar_t*>(L"Join");
	TabCtrl_InsertItem(m_Tabs, 1, &tab);

	// Cut the control down to its tabs, overlapping the page's top border
	RECT item;
	TabCtrl_GetItemRect(m_Tabs, 0, &item);
	SetWindowPos(m_Tabs, NULL, 0, 0, m_ClientWidth - m_Margin * 2, item.bottom + 2, SWP_NOMOVE | SWP_NOZORDER);

	m_Page = { m_Margin, 10 + item.bottom, m_ClientWidth - m_Margin, buttons_y - m_Margin };

	const int x = m_Page.left + 16;
	const int width = (m_Page.right - 16) - x;
	const int y = m_Page.top + 16;

	// Banner text sits inside a coloured box painted by this window
	m_Banner = CreateLabel(m_Hwnd, m_BoldFont, SS_LEFT | SS_ENDELLIPSIS);

	// Host tab
	m_HostIntro = CreateLabel(m_Hwnd, m_Font, SS_LEFT, L"Host a game, then give the other player this PC's address so they can join it.");
	MoveWindow(m_HostIntro, x, y, width, 34, FALSE);

	m_HostAddressLabel = CreateLabel(m_Hwnd, m_Font, SS_LEFT, L"The other player joins using this address:");
	MoveWindow(m_HostAddressLabel, x, y + 48, width, 18, FALSE);

	m_HostAddress = CreateLabel(m_Hwnd, m_AddressFont, SS_LEFT | SS_CENTERIMAGE);
	MoveWindow(m_HostAddress, x + BoxPaddingX, y + 71, width - 90 - BoxPaddingX - 1, 34, FALSE);

	m_ButtonCopy = CreateButton(m_Hwnd, m_Font, L"Copy", BS_PUSHBUTTON, m_ControlCopyId);
	MoveWindow(m_ButtonCopy, x + width - 80, y + 70, 80, 36, FALSE);

	m_HostNetwork = CreateLabel(m_Hwnd, m_Font, SS_LEFT);
	MoveWindow(m_HostNetwork, x, y + 114, width, 18, FALSE);

	m_HostHint = CreateLabel(m_Hwnd, m_Font, SS_LEFT, L"Both devices need to be on the same network. On Android, the other player opens Link Play from the game menu and uses Join.");
	MoveWindow(m_HostHint, x, y + 144, width, 34, FALSE);

	m_HostFirewall = CreateLabel(m_Hwnd, m_Font, SS_LEFT, L"If they can't connect, check that Windows Firewall allows RetroGBm on private networks.");
	MoveWindow(m_HostFirewall, x, y + 186, width, 34, FALSE);

	// Join tab
	m_JoinLabel = CreateLabel(m_Hwnd, m_Font, SS_LEFT, L"Host's IP address");
	MoveWindow(m_JoinLabel, x, y, width, 18, FALSE);

	m_JoinEdit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
		WS_CHILD | WS_TABSTOP | ES_AUTOHSCROLL,
		x, y + 22, width, 26,
		m_Hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(m_ControlJoinEditId)), nullptr, nullptr);
	SendMessageW(m_JoinEdit, WM_SETFONT, (WPARAM)m_MonoFont, TRUE);
	SendMessageW(m_JoinEdit, EM_SETLIMITTEXT, 253, 0);
	SendMessageW(m_JoinEdit, EM_SETCUEBANNER, FALSE, reinterpret_cast<LPARAM>(L"For example 192.168.1.20"));

	m_JoinHint = CreateLabel(m_Hwnd, m_Font, SS_LEFT, L"Shown in the host's Link Play window, or under Options on Android.");
	MoveWindow(m_JoinHint, x, y + 54, width, 18, FALSE);

	m_JoinStatus = CreateLabel(m_Hwnd, m_Font, SS_LEFT);

	m_RecentLabel = CreateLabel(m_Hwnd, m_Font, SS_LEFT, L"Recent");
	MoveWindow(m_RecentLabel, x, y + 90, width, 18, FALSE);

	m_RecentList = CreateWindowExW(0, WC_LISTVIEW, L"",
		WS_CHILD | WS_TABSTOP | WS_BORDER | LVS_REPORT | LVS_SINGLESEL | LVS_NOCOLUMNHEADER | LVS_SHOWSELALWAYS,
		x, y + 112, width, 60,
		m_Hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(m_ControlRecentListId)), nullptr, nullptr);

	SendMessageW(m_RecentList, WM_SETFONT, (WPARAM)m_Font, TRUE);
	SetWindowTheme(m_RecentList, L"Explorer", NULL);
	ListView_SetExtendedListViewStyle(m_RecentList, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER);

	{
		RECT list_client;
		GetClientRect(m_RecentList, &list_client);

		LVCOLUMNW column = { 0 };
		column.mask = LVCF_WIDTH | LVCF_FMT;
		column.fmt = LVCFMT_LEFT;
		column.cx = (list_client.right - list_client.left) - 100;
		ListView_InsertColumn(m_RecentList, 0, &column);

		// The date column takes the rest of the width
		column.fmt = LVCFMT_RIGHT;
		column.cx = 100;
		ListView_InsertColumn(m_RecentList, 1, &column);
		ListView_SetColumnWidth(m_RecentList, 1, LVSCW_AUTOSIZE_USEHEADER);
	}

	// Start with the last host joined, ready to join again
	const auto& recent = m_Application->AppSettings.recent_link_addresses;
	if (!recent.empty())
	{
		SetWindowTextW(m_JoinEdit, Widen(recent.front().address).c_str());
	}

	// Linked: two rows of label over value
	const wchar_t* labels[4] = { L"This PC", L"Linked for", L"Address", L"Bytes exchanged" };
	for (int i = 0; i < 4; ++i)
	{
		const int column_x = x + (i % 2) * (width / 2);
		const int row_y = y + 50 + (i / 2) * 48;

		m_LinkedLabels[i] = CreateLabel(m_Hwnd, m_Font, SS_LEFT, labels[i]);
		MoveWindow(m_LinkedLabels[i], column_x, row_y, width / 2 - 8, 18, FALSE);

		m_LinkedValues[i] = CreateLabel(m_Hwnd, i == 2 ? m_MonoFont : m_Font, SS_LEFT | SS_ENDELLIPSIS);
		MoveWindow(m_LinkedValues[i], column_x, row_y + 18, width / 2 - 8, 20, FALSE);
	}

	m_LinkedHint = CreateLabel(m_Hwnd, m_Font, SS_LEFT);
	MoveWindow(m_LinkedHint, x, y + 156, width, 34, FALSE);

	// Buttons on the grey, under the page. Close uses IDCANCEL so Esc shares its path.
	m_ButtonAction = CreateButton(m_Hwnd, m_Font, L"Host", BS_DEFPUSHBUTTON, m_ControlActionId);
	MoveWindow(m_ButtonAction, m_ClientWidth - m_Margin - m_ButtonWidth - 8 - 80, buttons_y, m_ButtonWidth, m_ButtonHeight, FALSE);

	m_ButtonClose = CreateButton(m_Hwnd, m_Font, L"Close", BS_PUSHBUTTON, IDCANCEL);
	MoveWindow(m_ButtonClose, m_ClientWidth - m_Margin - 80, buttons_y, 80, m_ButtonHeight, FALSE);

	m_Tab = Tab::Host;
	SetFocus(m_Tabs);
}

void LinkPlayWindow::Destroy()
{
	// WM_DESTROY clears m_Hwnd
	if (m_Hwnd != NULL)
	{
		DestroyWindow(m_Hwnd);
	}

	HINSTANCE hInstance = GetModuleHandle(NULL);
	UnregisterClass(m_RegisterClassName.c_str(), hInstance);

	for (HFONT* font : { &m_Font, &m_BoldFont, &m_AddressFont, &m_MonoFont })
	{
		if (*font != NULL)
		{
			DeleteObject(*font);
			*font = NULL;
		}
	}

	for (HBRUSH* brush : { &m_BannerBrush, &m_AddressBrush })
	{
		if (*brush != NULL)
		{
			DeleteObject(*brush);
			*brush = NULL;
		}
	}
}

bool LinkPlayWindow::HandleDialogMessage(MSG* msg)
{
	return m_Hwnd != NULL && IsDialogMessage(m_Hwnd, msg);
}

void LinkPlayWindow::OnLinkChanged()
{
	if (m_Hwnd == NULL)
	{
		return;
	}

	m_Status = m_Application->m_NetworkOutput->GetStatus();

	// A session and its result stay on the tab that started it
	if (m_Status.state != LinkState::None)
	{
		m_Tab = m_Status.is_host ? Tab::Host : Tab::Join;
	}

	if (m_Status.state == LinkState::Linked)
	{
		SetTimer(m_Hwnd, m_LinkedTimer, 1000, nullptr);
	}
	else
	{
		KillTimer(m_Hwnd, m_LinkedTimer);
	}

	Refresh();
}

bool LinkPlayWindow::IsActive() const
{
	return m_Status.state == LinkState::Hosting || m_Status.state == LinkState::Joining || m_Status.state == LinkState::Linked;
}

void LinkPlayWindow::SelectTab(Tab tab)
{
	m_Tab = tab;
	Refresh();

	if (m_Tab == Tab::Join && IsWindowEnabled(m_JoinEdit))
	{
		SetFocus(m_JoinEdit);
	}
}

void LinkPlayWindow::SetBanner(const std::wstring& text, COLORREF colour)
{
	SetWindowTextW(m_Banner, text.c_str());

	if (m_BannerBrush == NULL || colour != m_BannerColour)
	{
		if (m_BannerBrush != NULL)
		{
			DeleteObject(m_BannerBrush);
		}

		m_BannerBrush = CreateSolidBrush(colour);
		m_BannerColour = colour;
	}
}

void LinkPlayWindow::Refresh()
{
	const LinkStatus& status = m_Status;
	const LinkState state = status.state;
	const bool host_tab = m_Tab == Tab::Host;
	const bool linked = state == LinkState::Linked;

	// The state belongs to this tab when it came from the role this tab is for
	const bool own_state = state != LinkState::None && status.is_host == host_tab;

	TabCtrl_SetCurSel(m_Tabs, static_cast<int>(m_Tab));

	const int x = m_Page.left + 16;
	const int width = (m_Page.right - 16) - x;
	const int y = m_Page.top + 16;

	// Banner, top of the page
	bool banner = false;
	if (linked)
	{
		SetBanner(L"\x2713 Linked with " + Widen(status.peer_address), BannerLinked);
		banner = true;
	}
	else if (host_tab && own_state)
	{
		if (state == LinkState::Hosting)
		{
			SetBanner(L"Waiting for a player to join", BannerWaiting);
			banner = true;
		}
		else if (state == LinkState::Lost)
		{
			SetBanner(L"Link lost. " + Widen(status.message), BannerError);
			banner = true;
		}
		else if (state == LinkState::Failed)
		{
			SetBanner(Widen(status.message), BannerError);
			banner = true;
		}
	}

	MoveWindow(m_Banner, x + BoxPaddingX, y + BoxPaddingY, width - BoxPaddingX * 2, 18, FALSE);
	SetVisible(m_Banner, banner);

	// Host tab
	const bool host_content = host_tab && !linked;
	if (host_content)
	{
		auto addresses = WinNetworkOutput::GetLocalAddresses();
		if (addresses.empty())
		{
			m_HostIp.clear();
			SetWindowTextW(m_HostAddress, L"No network found");
			SetWindowTextW(m_HostNetwork, L"Connect to Wi-Fi or Ethernet to host.");
		}
		else
		{
			m_HostIp = addresses.front().address;
			SetWindowTextW(m_HostAddress, Widen(m_HostIp).c_str());
			SetWindowTextW(m_HostNetwork, std::format(L"Port {}        Network: {}", WinNetworkOutput::Port, addresses.front().network).c_str());
		}

		EnableWindow(m_ButtonCopy, !m_HostIp.empty());
	}

	SetVisible(m_HostIntro, host_content && !banner);
	for (HWND control : { m_HostAddressLabel, m_HostAddress, m_ButtonCopy, m_HostNetwork, m_HostHint, m_HostFirewall })
	{
		SetVisible(control, host_content);
	}

	// Join tab
	const bool join_content = !host_tab && !linked;
	for (HWND control : { m_JoinLabel, m_JoinEdit, m_JoinHint })
	{
		SetVisible(control, join_content);
	}

	EnableWindow(m_JoinEdit, state != LinkState::Joining);

	std::wstring join_status;
	if (join_content && own_state)
	{
		const std::wstring address = Widen(status.peer_address);
		if (state == LinkState::Joining)
		{
			join_status = L"Connecting to " + address;
			SetBanner(L"", BannerBusy);
		}
		else if (state == LinkState::Failed)
		{
			join_status = L"Couldn't reach " + address + L"\n" + Widen(status.message);
			if (status.message.find("valid") == std::string::npos)
			{
				join_status +=
					L"\n\nCheck that:"
					L"\n\x2022  The other player is hosting and their window says Waiting for a player."
					L"\n\x2022  Both devices are on the same network."
					L"\n\x2022  The address matches the one the host shows.";
			}

			SetBanner(L"", BannerError);
		}
		else if (state == LinkState::Lost)
		{
			join_status = L"Link lost. " + Widen(status.message);
			SetBanner(L"", BannerError);
		}
	}

	if (!join_status.empty())
	{
		SetWindowTextW(m_JoinStatus, join_status.c_str());

		// Size the box to its text
		RECT text = { 0, 0, width - BoxPaddingX * 2, 0 };
		HDC hdc = GetDC(m_Hwnd);
		HGDIOBJ old = SelectObject(hdc, m_Font);
		DrawTextW(hdc, join_status.c_str(), -1, &text, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX);
		SelectObject(hdc, old);
		ReleaseDC(m_Hwnd, hdc);

		MoveWindow(m_JoinStatus, x + BoxPaddingX, y + 90 + BoxPaddingY, width - BoxPaddingX * 2, text.bottom, FALSE);
	}

	SetVisible(m_JoinStatus, !join_status.empty());

	// Recent hosts share the space under the address with the join status
	const bool show_recent = join_content && join_status.empty() && !m_Application->AppSettings.recent_link_addresses.empty();
	if (show_recent)
	{
		FillRecent();
	}

	SetVisible(m_RecentLabel, show_recent);
	SetVisible(m_RecentList, show_recent);

	// Linked
	for (int i = 0; i < 4; ++i)
	{
		SetVisible(m_LinkedLabels[i], linked);
		SetVisible(m_LinkedValues[i], linked);
	}

	SetVisible(m_LinkedHint, linked);
	if (linked)
	{
		UpdateLinkedDetails(status);
	}

	// Buttons
	std::wstring action;
	if (linked)
	{
		action = L"Disconnect";
	}
	else if (host_tab)
	{
		action = (state == LinkState::Hosting) ? L"Stop hosting" : L"Host";
	}
	else if (state == LinkState::Joining)
	{
		action = L"Cancel";
	}
	else
	{
		action = (own_state && state == LinkState::Failed) ? L"Try again" : L"Join";
	}

	SetWindowTextW(m_ButtonAction, action.c_str());

	InvalidateRect(m_Hwnd, NULL, TRUE);
}

void LinkPlayWindow::FillRecent()
{
	const auto& recent = m_Application->AppSettings.recent_link_addresses;

	ListView_DeleteAllItems(m_RecentList);
	for (int i = 0; i < static_cast<int>(recent.size()); ++i)
	{
		std::wstring address = Widen(recent[i].address);
		std::wstring joined = FormatJoined(recent[i].last_joined);

		LVITEMW item = { 0 };
		item.mask = LVIF_TEXT;
		item.iItem = i;
		item.pszText = address.data();
		ListView_InsertItem(m_RecentList, &item);
		ListView_SetItemText(m_RecentList, i, 1, joined.data());
	}

	// Fit the list to its rows
	DWORD size = ListView_ApproximateViewRect(m_RecentList, -1, -1, -1);
	RECT box;
	GetWindowRect(m_RecentList, &box);
	SetWindowPos(m_RecentList, NULL, 0, 0, box.right - box.left, HIWORD(size) + 2, SWP_NOMOVE | SWP_NOZORDER);
}

void LinkPlayWindow::PickRecent(int row, bool join)
{
	const auto& recent = m_Application->AppSettings.recent_link_addresses;
	if (row < 0 || row >= static_cast<int>(recent.size()))
	{
		return;
	}

	SetWindowTextW(m_JoinEdit, Widen(recent[row].address).c_str());
	if (join && !IsActive())
	{
		m_Application->m_NetworkOutput->Join(recent[row].address);
	}
}

void LinkPlayWindow::UpdateLinkedDetails(const LinkStatus& status)
{
	const LinkStatus live = m_Application->m_NetworkOutput->GetStatus();

	SetWindowTextW(m_LinkedValues[0], status.is_host ? L"Hosting" : L"Joined");
	SetWindowTextW(m_LinkedValues[1], FormatDuration(std::chrono::steady_clock::now() - status.linked_since).c_str());

	SetWindowTextW(m_LinkedLabels[2], status.is_host ? L"Address" : L"Host's address");
	const std::string address = status.is_host ? m_HostIp : status.peer_address;
	SetWindowTextW(m_LinkedValues[2], std::format(L"{}:{}", Widen(address), WinNetworkOutput::Port).c_str());

	SetWindowTextW(m_LinkedValues[3], FormatCount(live.bytes_exchanged).c_str());

	SetWindowTextW(m_LinkedHint, status.is_host
		? L"Start the trade or battle from the link menu in both games. The Join tab is locked until you disconnect."
		: L"Start the trade or battle from the link menu in both games. The Host tab is locked until you disconnect.");
}

void LinkPlayWindow::OnAction()
{
	WinNetworkOutput* network = m_Application->m_NetworkOutput.get();

	if (IsActive())
	{
		network->Disconnect();
		return;
	}

	if (m_Tab == Tab::Host)
	{
		network->Host();
		return;
	}

	std::string address = Trim(GetText(m_JoinEdit));
	if (address.empty())
	{
		MessageBeep(MB_ICONWARNING);
		SetFocus(m_JoinEdit);
		return;
	}

	network->Join(address);
}

void LinkPlayWindow::CopyAddress()
{
	if (m_HostIp.empty() || !OpenClipboard(m_Hwnd))
	{
		return;
	}

	EmptyClipboard();

	const std::wstring text = Widen(m_HostIp);
	const size_t bytes = (text.size() + 1) * sizeof(wchar_t);
	HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, bytes);
	if (memory != NULL)
	{
		void* destination = GlobalLock(memory);
		if (destination != nullptr)
		{
			memcpy(destination, text.c_str(), bytes);
			GlobalUnlock(memory);

			if (SetClipboardData(CF_UNICODETEXT, memory) == NULL)
			{
				GlobalFree(memory);
			}
		}
		else
		{
			GlobalFree(memory);
		}
	}

	CloseClipboard();
}

void LinkPlayWindow::PaintBackground(HDC hdc)
{
	RECT client;
	GetClientRect(m_Hwnd, &client);

	// Grey window
	FillRect(hdc, &client, GetSysColorBrush(COLOR_BTNFACE));

	// White page with a 1px border
	SetDCBrushColor(hdc, PageBorder);
	FillRect(hdc, &m_Page, reinterpret_cast<HBRUSH>(GetStockObject(DC_BRUSH)));

	RECT inner = m_Page;
	InflateRect(&inner, -1, -1);
	FillRect(hdc, &inner, GetSysColorBrush(COLOR_WINDOW));

	// Coloured boxes behind the banner and join status
	for (HWND label : { m_Banner, m_JoinStatus })
	{
		if (label != NULL && IsWindowVisible(label) && m_BannerBrush != NULL)
		{
			RECT box;
			GetWindowRect(label, &box);
			MapWindowPoints(HWND_DESKTOP, m_Hwnd, reinterpret_cast<POINT*>(&box), 2);
			InflateRect(&box, BoxPaddingX, BoxPaddingY);
			FillRect(hdc, &box, m_BannerBrush);
		}
	}

	// Grey box behind the host address
	if (m_HostAddress != NULL && IsWindowVisible(m_HostAddress))
	{
		RECT box;
		GetWindowRect(m_HostAddress, &box);
		MapWindowPoints(HWND_DESKTOP, m_Hwnd, reinterpret_cast<POINT*>(&box), 2);
		box.left -= BoxPaddingX;
		InflateRect(&box, 1, 1);

		SetDCBrushColor(hdc, AddressBorder);
		FillRect(hdc, &box, reinterpret_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
		InflateRect(&box, -1, -1);
		FillRect(hdc, &box, m_AddressBrush);
	}
}

void LinkPlayWindow::WindowCreate(int width, int height)
{
	HINSTANCE hInstance = GetModuleHandle(NULL);

	WNDCLASS wc = {};
	wc.style = CS_VREDRAW | CS_HREDRAW;
	wc.lpfnWndProc = MainWndProc;
	wc.hInstance = hInstance;
	wc.hIcon = NULL;
	wc.hCursor = LoadCursor(0, IDC_ARROW);
	wc.lpszClassName = m_RegisterClassName.c_str();
	wc.lpszMenuName = NULL;
	RegisterClass(&wc);

	// Compute window rectangle dimensions based on requested client area dimensions.
	DWORD exStyle = WS_EX_DLGMODALFRAME | WS_EX_CONTROLPARENT;
	DWORD dwStyle = (WS_CAPTION | WS_POPUP | WS_SYSMENU | WS_CLIPCHILDREN);

	RECT window_rect = { 0, 0, width, height };
	AdjustWindowRectEx(&window_rect, dwStyle, FALSE, exStyle);
	int window_width = window_rect.right - window_rect.left;
	int window_height = window_rect.bottom - window_rect.top;

	// Centre over the main window, kept inside the monitor's work area
	HWND parent_window = m_Application->GetMainWindow()->GetHwnd();

	RECT parentRect;
	GetWindowRect(parent_window, &parentRect);

	int x = parentRect.left + ((parentRect.right - parentRect.left) - window_width) / 2;
	int y = parentRect.top + ((parentRect.bottom - parentRect.top) - window_height) / 2;

	MONITORINFO monitor = { sizeof(MONITORINFO) };
	if (GetMonitorInfo(MonitorFromWindow(parent_window, MONITOR_DEFAULTTONEAREST), &monitor))
	{
		if (x + window_width > monitor.rcWork.right) x = monitor.rcWork.right - window_width;
		if (y + window_height > monitor.rcWork.bottom) y = monitor.rcWork.bottom - window_height;
		if (x < monitor.rcWork.left) x = monitor.rcWork.left;
		if (y < monitor.rcWork.top) y = monitor.rcWork.top;
	}

	m_Hwnd = CreateWindowEx(exStyle, wc.lpszClassName, L"Link Play", dwStyle, x, y, window_width, window_height, parent_window, NULL, hInstance, this);
	if (m_Hwnd == NULL)
	{
		throw std::exception("CreateWindow Failed");
	}

	ShowWindow(m_Hwnd, SW_SHOWNORMAL);
}

LRESULT LinkPlayWindow::HandleMessage(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
	switch (msg)
	{
		case WM_CLOSE:
			DestroyWindow(hwnd);
			return 0;

		case WM_DESTROY:
			KillTimer(hwnd, m_LinkedTimer);
			m_Hwnd = NULL;
			return 0;

		case WM_TIMER:
			if (wParam == m_LinkedTimer && m_Status.state == LinkState::Linked)
			{
				UpdateLinkedDetails(m_Status);
			}
			return 0;

		case DM_GETDEFID:
			// Enter presses the action button
			return MAKELRESULT(m_ControlActionId, DC_HASDEFID);

		case WM_CTLCOLORSTATIC:
		{
			HDC hdc = (HDC)wParam;
			HWND control = reinterpret_cast<HWND>(lParam);

			// A disabled edit asks for static colours; keep its usual look
			if (control == m_JoinEdit)
			{
				break;
			}

			SetBkMode(hdc, TRANSPARENT);

			if ((control == m_Banner || control == m_JoinStatus) && m_BannerBrush != NULL)
			{
				SetTextColor(hdc, GetSysColor(COLOR_WINDOWTEXT));
				return (LONG_PTR)m_BannerBrush;
			}

			if (control == m_HostAddress)
			{
				SetTextColor(hdc, GetSysColor(COLOR_WINDOWTEXT));
				return (LONG_PTR)m_AddressBrush;
			}

			bool grey = control == m_HostIntro || control == m_HostNetwork || control == m_JoinHint;
			for (HWND label : m_LinkedLabels)
			{
				grey = grey || control == label;
			}

			SetTextColor(hdc, grey ? TextGrey : GetSysColor(COLOR_WINDOWTEXT));
			return (LONG_PTR)GetSysColorBrush(COLOR_WINDOW);
		}

		case WM_ERASEBKGND:
			PaintBackground(reinterpret_cast<HDC>(wParam));
			return 1;

		case WM_PRINTCLIENT:
			// Themed buttons and tabs ask the parent to draw the background behind them
			PaintBackground(reinterpret_cast<HDC>(wParam));
			return 0;

		case WM_COMMAND:
		{
			const int id = LOWORD(wParam);
			if (id == IDCANCEL)
			{
				DestroyWindow(hwnd);
				return 0;
			}
			else if (id == IDOK || id == static_cast<int>(m_ControlActionId))
			{
				OnAction();
				return 0;
			}
			else if (id == static_cast<int>(m_ControlCopyId))
			{
				CopyAddress();
				return 0;
			}

			break;
		}

		case WM_NOTIFY:
		{
			LPNMHDR nmhdr = reinterpret_cast<LPNMHDR>(lParam);
			if (nmhdr->idFrom == m_ControlRecentListId)
			{
				if (nmhdr->code == LVN_ITEMCHANGED)
				{
					auto change = reinterpret_cast<NMLISTVIEW*>(lParam);
					if ((change->uChanged & LVIF_STATE) && (change->uNewState & LVIS_SELECTED) && !(change->uOldState & LVIS_SELECTED))
					{
						PickRecent(change->iItem, false);
					}
				}
				else if (nmhdr->code == NM_DBLCLK)
				{
					PickRecent(reinterpret_cast<NMITEMACTIVATE*>(lParam)->iItem, true);
				}

				break;
			}

			if (nmhdr->idFrom == m_ControlTabsId)
			{
				// The other tab is locked while hosting, joining or linked
				if (nmhdr->code == TCN_SELCHANGING)
				{
					if (IsActive())
					{
						MessageBeep(MB_ICONWARNING);
						return TRUE;
					}

					return FALSE;
				}

				if (nmhdr->code == TCN_SELCHANGE)
				{
					SelectTab(static_cast<Tab>(TabCtrl_GetCurSel(m_Tabs)));
					return 0;
				}
			}

			break;
		}
	}

	return DefWindowProc(hwnd, msg, wParam, lParam);
}
