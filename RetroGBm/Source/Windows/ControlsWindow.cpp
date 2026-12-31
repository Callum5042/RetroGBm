#include "Windows/ControlsWindow.h"
#include "Application.h"
#include "FeatureFlags.h"

#include <CommCtrl.h>
#include <windowsx.h>

#include <algorithm>

namespace
{
	const wchar_t* ClassName = L"RetroGBmControls";
	const wchar_t* Title = L"Controls";

	const COLORREF PageBorder = RGB(200, 200, 200);
	const COLORREF SecondaryTextColour = RGB(92, 92, 92);
	const COLORREF WarningTextColour = RGB(138, 75, 0);

	static LRESULT CALLBACK ControlsWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
	{
		ControlsWindow* window = nullptr;
		if (msg == WM_NCCREATE)
		{
			CREATESTRUCT* create = reinterpret_cast<CREATESTRUCT*>(lParam);
			window = reinterpret_cast<ControlsWindow*>(create->lpCreateParams);
			SetWindowLongPtr(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(window));
		}
		else
		{
			window = reinterpret_cast<ControlsWindow*>(GetWindowLongPtr(hwnd, GWLP_USERDATA));
		}

		if (window == nullptr)
		{
			return DefWindowProc(hwnd, msg, wParam, lParam);
		}

		return window->HandleMessage(hwnd, msg, wParam, lParam);
	}

	// Virtual key from a key message, the same way the main window reads it, so left and right Shift, Ctrl and Alt match
	int GetVirtualKey(LPARAM lParam)
	{
		WORD key_flags = HIWORD(lParam);
		WORD scan_code = LOBYTE(key_flags);
		if ((key_flags & KF_EXTENDED) == KF_EXTENDED)
		{
			scan_code = MAKEWORD(scan_code, 0xE0);
		}

		return static_cast<int>(MapVirtualKeyW(scan_code, MAPVK_VSC_TO_VK_EX));
	}

	bool IsExtendedKey(int vk)
	{
		switch (vk)
		{
			case VK_UP: case VK_DOWN: case VK_LEFT: case VK_RIGHT:
			case VK_PRIOR: case VK_NEXT: case VK_HOME: case VK_END:
			case VK_INSERT: case VK_DELETE: case VK_DIVIDE: case VK_NUMLOCK:
			case VK_RCONTROL: case VK_RMENU: case VK_LWIN: case VK_RWIN: case VK_APPS:
				return true;
		}

		return false;
	}

	std::wstring GetKeyName(int vk)
	{
		if (vk == 0)
		{
			return L"Not set";
		}

		UINT scan_code = MapVirtualKeyW(vk, MAPVK_VK_TO_VSC_EX);
		LONG lparam = static_cast<LONG>((scan_code & 0xFF) << 16);
		if ((scan_code & 0xFF00) == 0xE000 || IsExtendedKey(vk))
		{
			lparam |= 1 << 24;
		}

		wchar_t buffer[64] = {};
		if (GetKeyNameTextW(lparam, buffer, 64) > 0)
		{
			// Windows gives names like "PAGE UP", so show them as "Page Up"
			std::wstring name = buffer;
			bool word_start = true;
			for (wchar_t& c : name)
			{
				c = word_start ? towupper(c) : towlower(c);
				word_start = (c == L' ');
			}

			return name;
		}

		return L"Key " + std::to_wstring(vk);
	}
}

namespace
{
	const COLORREF ConnectedTextColour = RGB(14, 107, 47);

	std::wstring Widen(const std::string& text)
	{
		return std::wstring(text.begin(), text.end());
	}
}

ControlsWindow::ControlsWindow(Application* application) : m_Application(application)
{
	// Same order as the window: directions first
	const std::pair<size_t, const wchar_t*> buttons[] =
	{
		{ static_cast<size_t>(JoypadButton::Up), L"Up" },
		{ static_cast<size_t>(JoypadButton::Down), L"Down" },
		{ static_cast<size_t>(JoypadButton::Left), L"Left" },
		{ static_cast<size_t>(JoypadButton::Right), L"Right" },
		{ static_cast<size_t>(JoypadButton::A), L"A" },
		{ static_cast<size_t>(JoypadButton::B), L"B" },
		{ static_cast<size_t>(JoypadButton::Start), L"Start" },
		{ static_cast<size_t>(JoypadButton::Select), L"Select" },
		{ GbaButtonL, L"L (GBA)" },
		{ GbaButtonR, L"R (GBA)" },
	};

	const std::pair<Hotkey, const wchar_t*> hotkeys[] =
	{
		{ Hotkey::Pause, L"Pause" },
		{ Hotkey::Restart, L"Restart" },
		{ Hotkey::DoubleSpeed, L"Double speed" },
		{ Hotkey::FrameAdvance, L"Frame advance" },
		{ Hotkey::Screenshot, L"Screenshot" },
		{ Hotkey::QuickSave, L"Quick save" },
		{ Hotkey::QuickLoad, L"Quick load" },
		{ Hotkey::Rewind, L"Rewind (hold)" },
	};

	for (Device device : { Device::Keyboard, Device::Controller })
	{
		for (const auto& [button, name] : buttons)
		{
			// No game uses L and R until GBA games can be played
			if (button >= GameBoyButtonCount && !FeatureFlags::GameBoyAdvance)
			{
				continue;
			}

			Row row;
			row.device = device;
			row.index = button;
			row.name = name;
			m_Rows.push_back(row);
		}

		for (const auto& [hotkey, name] : hotkeys)
		{
			Row row;
			row.device = device;
			row.hotkey = true;
			row.index = static_cast<size_t>(hotkey);
			row.name = name;
			m_Rows.push_back(row);
		}
	}
}

ControlsWindow::~ControlsWindow()
{
	Close();
	UnregisterClass(ClassName, GetModuleHandle(NULL));
	ReleaseFonts();
}

void ControlsWindow::Show(HWND owner)
{
	if (IsOpen())
	{
		SetForegroundWindow(m_Hwnd);
		return;
	}

	// The main window hands out its render view, so own and disable the top level window
	m_Owner = GetAncestor(owner, GA_ROOT);
	m_Edit = m_Application->AppSettings;
	m_Listening = -1;
	m_SwallowKeyUp = 0;
	m_HeldAtStart = 0;
	m_Connected = false;
	for (auto& controls : m_PageControls)
	{
		controls.clear();
	}

	ReleaseFonts();
	{
		NONCLIENTMETRICS metrics = { sizeof(NONCLIENTMETRICS) };
		SystemParametersInfo(SPI_GETNONCLIENTMETRICS, sizeof(metrics), &metrics, 0);
		m_Font = CreateFontIndirect(&metrics.lfMessageFont);

		LOGFONT bold = metrics.lfMessageFont;
		bold.lfWeight = FW_SEMIBOLD;
		m_BoldFont = CreateFontIndirect(&bold);
	}

	INITCOMMONCONTROLSEX icex = { sizeof(INITCOMMONCONTROLSEX), ICC_TAB_CLASSES | ICC_BAR_CLASSES };
	InitCommonControlsEx(&icex);

	HINSTANCE hInstance = GetModuleHandle(NULL);
	WNDCLASS wc = {};
	wc.lpfnWndProc = ControlsWndProc;
	wc.hInstance = hInstance;
	wc.hCursor = LoadCursor(0, IDC_ARROW);
	wc.lpszClassName = ClassName;
	RegisterClass(&wc);

	const DWORD exStyle = WS_EX_DLGMODALFRAME | WS_EX_CONTROLPARENT;
	const DWORD dwStyle = WS_CAPTION | WS_POPUP | WS_SYSMENU | WS_CLIPCHILDREN;

	m_Hwnd = CreateWindowEx(exStyle, ClassName, Title, dwStyle, 0, 0, 0, 0, m_Owner, NULL, hInstance, this);
	if (m_Hwnd == NULL)
	{
		throw std::exception("CreateWindow Failed");
	}

	// The height comes from the layout
	CreateControls();
	RefreshRows();
	RefreshStick();
	PollController();
	ShowDevice(Device::Keyboard);

	RECT window_rect = { 0, 0, m_ClientWidth, m_ClientHeight };
	AdjustWindowRectEx(&window_rect, dwStyle, FALSE, exStyle);
	const int window_width = window_rect.right - window_rect.left;
	const int window_height = window_rect.bottom - window_rect.top;

	// Centre over the main window, kept inside the monitor's work area
	RECT owner_rect;
	GetWindowRect(m_Owner, &owner_rect);
	int x = owner_rect.left + ((owner_rect.right - owner_rect.left) - window_width) / 2;
	int y = owner_rect.top + ((owner_rect.bottom - owner_rect.top) - window_height) / 2;

	MONITORINFO monitor = { sizeof(MONITORINFO) };
	if (GetMonitorInfo(MonitorFromWindow(m_Owner, MONITOR_DEFAULTTONEAREST), &monitor))
	{
		const RECT& work = monitor.rcWork;
		x = std::clamp(x, static_cast<int>(work.left), (std::max)(static_cast<int>(work.left), static_cast<int>(work.right) - window_width));
		y = std::clamp(y, static_cast<int>(work.top), (std::max)(static_cast<int>(work.top), static_cast<int>(work.bottom) - window_height));
	}

	SetWindowPos(m_Hwnd, NULL, x, y, window_width, window_height, SWP_NOZORDER | SWP_NOACTIVATE);

	// Reads the controller for the connection status and for setting buttons
	SetTimer(m_Hwnd, m_PollTimerId, 16, NULL);

	// Modal to the main window, which also keeps key presses away from the game
	EnableWindow(m_Owner, FALSE);
	ShowWindow(m_Hwnd, SW_SHOWNORMAL);
	SetFocus(m_Rows[0].binding);
}

void ControlsWindow::Close()
{
	if (m_Hwnd == NULL)
	{
		return;
	}

	// Enable the owner first so it is activated when this window goes
	if (m_Owner != NULL)
	{
		EnableWindow(m_Owner, TRUE);
	}

	DestroyWindow(m_Hwnd);
}

void ControlsWindow::ReleaseFonts()
{
	for (HFONT* font : { &m_Font, &m_BoldFont })
	{
		if (*font != NULL)
		{
			DeleteObject(*font);
			*font = NULL;
		}
	}
}

void ControlsWindow::CreateControls()
{
	auto create = [this](const wchar_t* type, const wchar_t* text, DWORD style, int id, HFONT font, int x, int y, int w, int h)
	{
		HWND control = CreateWindowW(type, text, WS_CHILD | WS_VISIBLE | style, x, y, w, h, m_Hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), nullptr, nullptr);
		SendMessageW(control, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
		return control;
	};

	// Tab strip only. The page under it is drawn by this window, so it can be white.
	m_Tabs = create(WC_TABCONTROL, L"", WS_TABSTOP, m_ControlTabsId, m_Font, m_Margin, 10, m_ClientWidth - m_Margin * 2, 40);

	TCITEMW tab = {};
	tab.mask = TCIF_TEXT;
	tab.pszText = const_cast<wchar_t*>(L"Keyboard");
	TabCtrl_InsertItem(m_Tabs, 0, &tab);
	tab.pszText = const_cast<wchar_t*>(L"Controller");
	TabCtrl_InsertItem(m_Tabs, 1, &tab);

	// Cut the control down to its tabs, overlapping the page's top border
	RECT item;
	TabCtrl_GetItemRect(m_Tabs, 0, &item);
	SetWindowPos(m_Tabs, NULL, 0, 0, m_ClientWidth - m_Margin * 2, item.bottom + 2, SWP_NOMOVE | SWP_NOZORDER);

	const int page_top = 10 + item.bottom;
	const int left = m_Margin * 2;
	const int binding_x = left + 104;
	const int clear_x = binding_x + 150 + 8;
	const int warning_x = clear_x + 56 + 8;
	const int warning_width = (m_ClientWidth - m_Margin * 2) - warning_x;

	int page_bottom = page_top;
	for (Device device : { Device::Keyboard, Device::Controller })
	{
		std::vector<HWND>& page = m_PageControls[static_cast<int>(device)];
		const bool controller = device == Device::Controller;
		int y = page_top + 14;

		auto add = [&](HWND control) { page.push_back(control); return control; };

		auto create_row = [&](Row& row, int id)
		{
			row.label = add(create(L"STATIC", row.name, SS_LEFT | SS_CENTERIMAGE | SS_NOPREFIX, 0, m_Font, left, y, 96, 26));
			row.binding = add(create(L"BUTTON", L"", WS_TABSTOP | BS_PUSHBUTTON | BS_LEFT, m_ControlBindingId + id, m_Font, binding_x, y + 1, 150, 24));
			row.clear = add(create(L"BUTTON", L"Clear", WS_TABSTOP | BS_PUSHBUTTON, m_ControlClearId + id, m_Font, clear_x, y + 1, 56, 24));
			row.warning = add(create(L"STATIC", L"", SS_LEFT | SS_CENTERIMAGE | SS_ENDELLIPSIS | SS_NOPREFIX, 0, m_Font, warning_x, y, warning_width, 26));
			y += m_RowPitch;
		};

		// Which controller to read, with whether it is plugged in
		if (controller)
		{
			add(create(L"STATIC", L"Controller", SS_LEFT | SS_CENTERIMAGE, 0, m_Font, left, y, 96, 26));
			m_ComboController = add(create(WC_COMBOBOX, L"", WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST, m_ControlControllerId, m_Font, binding_x, y + 1, 150, 160));
			for (int i = 1; i <= XUSER_MAX_COUNT; ++i)
			{
				ComboBox_AddString(m_ComboController, (L"Controller " + std::to_wstring(i)).c_str());
			}
			ComboBox_SetCurSel(m_ComboController, m_Edit.controller_index);

			m_LabelStatus = add(create(L"STATIC", L"", SS_LEFT | SS_CENTERIMAGE | SS_NOPREFIX, 0, m_Font, clear_x, y, 200, 26));
			y += 26 + 14;
		}

		add(create(L"STATIC", L"Game Boy buttons", SS_LEFT, 0, m_BoldFont, left, y, 200, 18));
		y += 24;
		for (int i = 0; i < static_cast<int>(m_Rows.size()); ++i)
		{
			if (m_Rows[i].device == device && !m_Rows[i].hotkey)
			{
				create_row(m_Rows[i], i);
			}
		}

		y += 8;
		add(create(L"STATIC", L"Hotkeys", SS_LEFT, 0, m_BoldFont, left, y, 200, 18));
		y += 24;
		for (int i = 0; i < static_cast<int>(m_Rows.size()); ++i)
		{
			if (m_Rows[i].device == device && m_Rows[i].hotkey)
			{
				create_row(m_Rows[i], i);
			}
		}

		if (controller)
		{
			y += 8;
			add(create(L"STATIC", L"Analog stick", SS_LEFT, 0, m_BoldFont, left, y, 200, 18));
			y += 24;
			m_CheckStick = add(create(L"BUTTON", L"Use left stick as D-pad", WS_TABSTOP | BS_AUTOCHECKBOX, m_ControlStickId, m_Font, left, y, 300, 22));
			y += 28;
			add(create(L"STATIC", L"Deadzone", SS_LEFT | SS_CENTERIMAGE, 0, m_Font, left, y, 96, 26));
			m_SliderDeadzone = add(create(TRACKBAR_CLASS, L"", WS_TABSTOP | TBS_HORZ | TBS_NOTICKS, m_ControlDeadzoneId, m_Font, binding_x - 4, y, 158, 26));
			SendMessageW(m_SliderDeadzone, TBM_SETRANGE, TRUE, MAKELPARAM(5, 90));
			SendMessageW(m_SliderDeadzone, TBM_SETPAGESIZE, 0, 5);
			m_LabelDeadzone = add(create(L"STATIC", L"", SS_LEFT | SS_CENTERIMAGE | SS_NOPREFIX, 0, m_Font, clear_x, y, 56, 26));
			y += m_RowPitch;
		}

		y += 6;
		const wchar_t* hint = controller
			? L"Click a box, then press a controller button. Del clears. Esc cancels."
			: L"Click a box and press a key. Del clears or binds if empty. Esc cancels.";
		m_LabelHint[static_cast<int>(device)] = add(create(L"STATIC", hint, SS_LEFT | SS_NOPREFIX, 0, m_Font, left, y, m_ClientWidth - left * 2, 18));
		y += 18 + 14;

		page_bottom = (std::max)(page_bottom, y);
	}

	m_Page = { m_Margin, page_top, m_ClientWidth - m_Margin, page_bottom };

	// Buttons on the grey, under the page. Cancel uses IDCANCEL so Esc shares its path.
	const int buttons_y = m_Page.bottom + m_Margin;
	m_ButtonReset = create(L"BUTTON", L"Reset to defaults", WS_TABSTOP | BS_PUSHBUTTON, m_ControlResetId, m_Font, m_Margin, buttons_y, 120, m_ButtonHeight);
	m_ButtonCancel = create(L"BUTTON", L"Cancel", WS_TABSTOP | BS_PUSHBUTTON, IDCANCEL, m_Font, m_ClientWidth - m_Margin - 100 - 8 - 88, buttons_y, 88, m_ButtonHeight);
	m_ButtonSave = create(L"BUTTON", L"Save", WS_TABSTOP | BS_DEFPUSHBUTTON, IDOK, m_Font, m_ClientWidth - m_Margin - 100, buttons_y, 100, m_ButtonHeight);

	m_ClientHeight = buttons_y + m_ButtonHeight + m_Margin;
}

void ControlsWindow::ShowDevice(Device device)
{
	StopListening();
	m_Device = device;
	TabCtrl_SetCurSel(m_Tabs, static_cast<int>(device));

	for (Device page : { Device::Keyboard, Device::Controller })
	{
		const int show = (page == device) ? SW_SHOW : SW_HIDE;
		for (HWND control : m_PageControls[static_cast<int>(page)])
		{
			ShowWindow(control, show);
		}
	}
}

int& ControlsWindow::GetBinding(const Row& row)
{
	if (row.device == Device::Controller)
	{
		return row.hotkey ? m_Edit.controller_hotkeys[row.index] : m_Edit.controller_buttons[row.index];
	}

	return row.hotkey ? m_Edit.keyboard_hotkeys[row.index] : m_Edit.keyboard_buttons[row.index];
}

std::wstring ControlsWindow::GetBindingName(const Row& row)
{
	const int binding = GetBinding(row);
	if (binding == 0)
	{
		return L"Not set";
	}

	return row.device == Device::Controller ? Widen(GetControllerButtonName(binding)) : GetKeyName(binding);
}

void ControlsWindow::RefreshRows()
{
	for (int i = 0; i < static_cast<int>(m_Rows.size()); ++i)
	{
		Row& row = m_Rows[i];
		const int binding = GetBinding(row);

		std::wstring text = GetBindingName(row);
		if (i == m_Listening)
		{
			text = (row.device == Device::Controller) ? L"Press a button\x2026" : L"Press a key\x2026";
		}

		SetWindowTextW(row.binding, text.c_str());
		EnableWindow(row.clear, binding != 0);

		// Name every other row on the same tab using the same key or button
		std::wstring others;
		if (binding != 0 && i != m_Listening)
		{
			for (int j = 0; j < static_cast<int>(m_Rows.size()); ++j)
			{
				if (j != i && m_Rows[j].device == row.device && GetBinding(m_Rows[j]) == binding)
				{
					others += (others.empty() ? L"" : L", ") + std::wstring(m_Rows[j].name);
				}
			}
		}

		SetWindowTextW(row.warning, others.empty() ? L"" : (L"Also used by " + others).c_str());
	}
}

void ControlsWindow::RefreshStick()
{
	Button_SetCheck(m_CheckStick, m_Edit.stick_as_dpad ? BST_CHECKED : BST_UNCHECKED);
	SendMessageW(m_SliderDeadzone, TBM_SETPOS, TRUE, m_Edit.stick_deadzone);
	SetWindowTextW(m_LabelDeadzone, (std::to_wstring(m_Edit.stick_deadzone) + L"%").c_str());

	// The deadzone only matters while the stick moves the D-pad
	EnableWindow(m_SliderDeadzone, m_Edit.stick_as_dpad);
	EnableWindow(m_LabelDeadzone, m_Edit.stick_as_dpad);
}

void ControlsWindow::StartListening(int row)
{
	m_Listening = row;

	// A button already held, such as the one that clicked this box, has to be released first
	XINPUT_STATE state = {};
	m_HeldAtStart = (XInputGetState(m_Edit.controller_index, &state) == ERROR_SUCCESS) ? GetHeldControllerButtons(state.Gamepad) : 0;

	RefreshRows();
}

void ControlsWindow::StopListening()
{
	if (m_Listening < 0)
	{
		return;
	}

	m_Listening = -1;
	RefreshRows();
}

void ControlsWindow::SetBinding(int row, int value)
{
	GetBinding(m_Rows[row]) = value;
	m_Listening = -1;
	RefreshRows();
}

void ControlsWindow::PollController()
{
	XINPUT_STATE state = {};
	const bool connected = XInputGetState(m_Edit.controller_index, &state) == ERROR_SUCCESS;

	if (connected != m_Connected || GetWindowTextLengthW(m_LabelStatus) == 0)
	{
		m_Connected = connected;
		SetWindowTextW(m_LabelStatus, connected ? L"Connected" : L"Not connected");
	}

	if (m_Listening < 0 || m_Rows[m_Listening].device != Device::Controller)
	{
		return;
	}

	// The first button pressed since listening started, once anything held then is let go
	const int held = connected ? GetHeldControllerButtons(state.Gamepad) : 0;
	m_HeldAtStart &= held;
	const int pressed = held & ~m_HeldAtStart;

	for (int bit = 0; bit < 32; ++bit)
	{
		const int button = 1 << bit;
		if ((pressed & button) != 0 && !GetControllerButtonName(button).empty())
		{
			SetBinding(m_Listening, button);
			return;
		}
	}
}

void ControlsWindow::ResetToDefaults()
{
	const Settings defaults;
	if (m_Device == Device::Keyboard)
	{
		m_Edit.keyboard_buttons = defaults.keyboard_buttons;
		m_Edit.keyboard_hotkeys = defaults.keyboard_hotkeys;
	}
	else
	{
		m_Edit.controller_buttons = defaults.controller_buttons;
		m_Edit.controller_hotkeys = defaults.controller_hotkeys;
		m_Edit.stick_as_dpad = defaults.stick_as_dpad;
		m_Edit.stick_deadzone = defaults.stick_deadzone;
	}

	m_Listening = -1;
	RefreshRows();
	RefreshStick();
}

void ControlsWindow::Save()
{
	Settings& settings = m_Application->AppSettings;
	settings.keyboard_buttons = m_Edit.keyboard_buttons;
	settings.keyboard_hotkeys = m_Edit.keyboard_hotkeys;
	settings.controller_index = m_Edit.controller_index;
	settings.controller_buttons = m_Edit.controller_buttons;
	settings.controller_hotkeys = m_Edit.controller_hotkeys;
	settings.stick_as_dpad = m_Edit.stick_as_dpad;
	settings.stick_deadzone = m_Edit.stick_deadzone;
	SaveSettings("settings.json", settings);

	// A key held through the change may no longer be bound, so start from nothing pressed
	m_Application->ReleaseKeyboardButtons();

	Close();
}

bool ControlsWindow::HandleDialogMessage(MSG* msg)
{
	if (m_Hwnd == NULL)
	{
		return false;
	}

	const bool ours = msg->hwnd == m_Hwnd || IsChild(m_Hwnd, msg->hwnd);
	if (ours)
	{
		// The key that set a binding shouldn't press the focused button when it comes up
		if ((msg->message == WM_KEYUP || msg->message == WM_SYSKEYUP) && m_SwallowKeyUp != 0 && msg->wParam == m_SwallowKeyUp)
		{
			m_SwallowKeyUp = 0;
			return true;
		}

		// Require a separate press to bind Delete after clearing a keyboard binding.
		if (msg->message == WM_KEYDOWN && msg->wParam == VK_DELETE)
		{
			const int row = m_Listening >= 0 ? m_Listening : GetDlgCtrlID(msg->hwnd) - m_ControlBindingId;
			if (row >= 0 && row < static_cast<int>(m_Rows.size()) && m_Rows[row].device == m_Device)
			{
				m_SwallowKeyUp = VK_DELETE;
				if ((msg->lParam & (1L << 30)) == 0)
				{
					const bool bind_delete = m_Device == Device::Keyboard && GetBinding(m_Rows[row]) == 0;
					SetBinding(row, bind_delete ? VK_DELETE : 0);
				}
				return true;
			}
		}

		if (m_Listening >= 0)
		{
			const bool controller = m_Rows[m_Listening].device == Device::Controller;
			switch (msg->message)
			{
				case WM_KEYDOWN:
				case WM_SYSKEYDOWN:
					m_SwallowKeyUp = msg->wParam;
					if (msg->wParam == VK_ESCAPE)
					{
						StopListening();
					}
					else if (!controller)
					{
						SetBinding(m_Listening, GetVirtualKey(msg->lParam));
					}
					return true;

				case WM_CHAR:
				case WM_SYSCHAR:
				case WM_KEYUP:
				case WM_SYSKEYUP:
					return true;
			}
		}
	}

	return IsDialogMessage(m_Hwnd, msg);
}

void ControlsWindow::PaintBackground(HDC hdc)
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
}

LRESULT ControlsWindow::HandleMessage(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
	switch (msg)
	{
		case WM_CLOSE:
			Close();
			return 0;

		case WM_DESTROY:
			KillTimer(hwnd, m_PollTimerId);
			if (m_Owner != NULL)
			{
				EnableWindow(m_Owner, TRUE);
			}

			m_Hwnd = NULL;
			m_Listening = -1;
			return 0;

		case WM_TIMER:
			if (wParam == m_PollTimerId)
			{
				PollController();
				return 0;
			}

			break;

		case WM_CTLCOLORSTATIC:
		{
			HDC hdc = reinterpret_cast<HDC>(wParam);
			HWND control = reinterpret_cast<HWND>(lParam);
			SetBkMode(hdc, TRANSPARENT);

			COLORREF colour = GetSysColor(COLOR_WINDOWTEXT);
			if (control == m_LabelHint[0] || control == m_LabelHint[1])
			{
				colour = SecondaryTextColour;
			}
			else if (control == m_LabelStatus)
			{
				colour = m_Connected ? ConnectedTextColour : SecondaryTextColour;
			}
			else
			{
				for (const Row& row : m_Rows)
				{
					if (control == row.warning)
					{
						colour = WarningTextColour;
						break;
					}
				}
			}

			SetTextColor(hdc, colour);
			return reinterpret_cast<LRESULT>(GetSysColorBrush(COLOR_WINDOW));
		}

		case WM_ERASEBKGND:
			PaintBackground(reinterpret_cast<HDC>(wParam));
			return 1;

		case WM_PRINTCLIENT:
			// Themed buttons ask the parent to draw the background behind their rounded corners
			PaintBackground(reinterpret_cast<HDC>(wParam));
			return 0;

		case WM_NOTIFY:
		{
			const NMHDR* nmhdr = reinterpret_cast<const NMHDR*>(lParam);
			if (nmhdr->idFrom == m_ControlTabsId && nmhdr->code == TCN_SELCHANGE)
			{
				ShowDevice(static_cast<Device>(TabCtrl_GetCurSel(m_Tabs)));
				return 0;
			}

			break;
		}

		case WM_HSCROLL:
			if (reinterpret_cast<HWND>(lParam) == m_SliderDeadzone)
			{
				StopListening();
				m_Edit.stick_deadzone = static_cast<int>(SendMessageW(m_SliderDeadzone, TBM_GETPOS, 0, 0));
				RefreshStick();
				return 0;
			}

			break;

		case WM_COMMAND:
		{
			const int id = LOWORD(wParam);
			const int code = HIWORD(wParam);
			const int row_count = static_cast<int>(m_Rows.size());

			if (id == IDCANCEL)
			{
				// Esc while setting a binding is handled before this, so this is Cancel or the close box
				Close();
				return 0;
			}

			if (id == IDOK)
			{
				// Enter is captured while setting a binding, so this is the Save button
				Save();
				return 0;
			}

			if (id == m_ControlControllerId && code == CBN_SELCHANGE)
			{
				StopListening();
				m_Edit.controller_index = (std::max)(0, ComboBox_GetCurSel(m_ComboController));
				PollController();
				return 0;
			}

			if (code != BN_CLICKED)
			{
				break;
			}

			if (id >= m_ControlBindingId && id < m_ControlBindingId + row_count)
			{
				const int row = id - m_ControlBindingId;
				if (m_Listening == row)
				{
					StopListening();
				}
				else
				{
					StartListening(row);
				}

				return 0;
			}

			// Anything else cancels setting a binding first
			StopListening();

			if (id >= m_ControlClearId && id < m_ControlClearId + row_count)
			{
				SetBinding(id - m_ControlClearId, 0);
				SetFocus(m_Rows[id - m_ControlClearId].binding);
				return 0;
			}

			if (id == m_ControlStickId)
			{
				m_Edit.stick_as_dpad = Button_GetCheck(m_CheckStick) == BST_CHECKED;
				RefreshStick();
				return 0;
			}

			if (id == m_ControlResetId)
			{
				ResetToDefaults();
				return 0;
			}

			break;
		}
	}

	return DefWindowProc(hwnd, msg, wParam, lParam);
}
