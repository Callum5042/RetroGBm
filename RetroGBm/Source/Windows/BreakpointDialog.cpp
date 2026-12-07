#include "Windows/BreakpointDialog.h"

#include <CommCtrl.h>
#include <windowsx.h>

#include <algorithm>
#include <cwctype>
#include <format>

namespace
{
	const wchar_t* ClassName = L"RetroGBmBreakpointDialog";

	static LRESULT CALLBACK BreakpointDialogWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
	{
		BreakpointDialog* dialog = nullptr;
		if (msg == WM_NCCREATE)
		{
			CREATESTRUCT* create = reinterpret_cast<CREATESTRUCT*>(lParam);
			dialog = reinterpret_cast<BreakpointDialog*>(create->lpCreateParams);
			SetWindowLongPtr(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(dialog));
		}
		else
		{
			dialog = reinterpret_cast<BreakpointDialog*>(GetWindowLongPtr(hwnd, GWLP_USERDATA));
		}

		if (dialog == nullptr)
		{
			return DefWindowProc(hwnd, msg, wParam, lParam);
		}

		return dialog->HandleMessage(hwnd, msg, wParam, lParam);
	}

	const COLORREF DividerColour = RGB(223, 223, 223);
	const COLORREF SecondaryTextColour = RGB(92, 92, 92);
	const COLORREF ErrorColour = RGB(196, 43, 28);

	// Same order as BreakpointKind
	const wchar_t* KindLabels[] = { L"Runs", L"Reads", L"Writes", L"Reads or writes" };

	std::wstring GetText(HWND control)
	{
		std::wstring text(static_cast<size_t>(GetWindowTextLength(control)), L'\0');
		GetWindowText(control, text.data(), static_cast<int>(text.size()) + 1);
		return text;
	}

	std::wstring WithoutSpaces(std::wstring text)
	{
		text.erase(std::remove_if(text.begin(), text.end(), [](wchar_t c) { return std::iswspace(c); }), text.end());
		return text;
	}

	// Hex digits after an optional "$" or "0x", up to a limit
	bool ParseHex(std::wstring text, int max_value, int* value)
	{
		if (text.starts_with(L"$"))
		{
			text.erase(0, 1);
		}
		else if (text.starts_with(L"0x") || text.starts_with(L"0X"))
		{
			text.erase(0, 2);
		}

		if (text.empty() || text.size() > 4)
		{
			return false;
		}

		int result = 0;
		for (wchar_t c : text)
		{
			int digit = -1;
			if (c >= L'0' && c <= L'9') digit = c - L'0';
			else if (c >= L'a' && c <= L'f') digit = c - L'a' + 10;
			else if (c >= L'A' && c <= L'F') digit = c - L'A' + 10;

			if (digit < 0)
			{
				return false;
			}

			result = (result << 4) | digit;
		}

		if (result > max_value)
		{
			return false;
		}

		*value = result;
		return true;
	}

	std::string Narrow(const std::wstring& text)
	{
		if (text.empty())
		{
			return {};
		}

		const int size = WideCharToMultiByte(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
		std::string result(static_cast<size_t>(size), '\0');
		WideCharToMultiByte(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()), result.data(), size, nullptr, nullptr);
		return result;
	}

	std::wstring Widen(const std::string& text)
	{
		if (text.empty())
		{
			return {};
		}

		const int size = MultiByteToWideChar(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()), nullptr, 0);
		std::wstring result(static_cast<size_t>(size), L'\0');
		MultiByteToWideChar(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()), result.data(), size);
		return result;
	}
}

BreakpointDialog::~BreakpointDialog()
{
	Close();
	UnregisterClass(ClassName, GetModuleHandle(NULL));
	ReleaseFonts();
}

void BreakpointDialog::Show(HWND owner, const Breakpoint& breakpoint, bool editing, Accept accept)
{
	if (IsOpen())
	{
		SetForegroundWindow(m_Hwnd);
		return;
	}

	m_Owner = owner;
	m_Breakpoint = breakpoint;
	m_Editing = editing;
	m_Accept = std::move(accept);

	ReleaseFonts();
	{
		NONCLIENTMETRICS metrics = { sizeof(NONCLIENTMETRICS) };
		SystemParametersInfo(SPI_GETNONCLIENTMETRICS, sizeof(metrics), &metrics, 0);
		m_Font = CreateFontIndirect(&metrics.lfMessageFont);

		LOGFONT bold = metrics.lfMessageFont;
		bold.lfWeight = FW_SEMIBOLD;
		m_BoldFont = CreateFontIndirect(&bold);

		HDC hdc = GetDC(NULL);
		LOGFONT mono = {};
		mono.lfHeight = -MulDiv(10, GetDeviceCaps(hdc, LOGPIXELSY), 72);
		mono.lfWeight = FW_NORMAL;
		mono.lfQuality = CLEARTYPE_QUALITY;
		mono.lfPitchAndFamily = FIXED_PITCH | FF_MODERN;
		wcscpy_s(mono.lfFaceName, L"Consolas");
		m_MonoFont = CreateFontIndirect(&mono);
		ReleaseDC(NULL, hdc);
	}

	HINSTANCE hInstance = GetModuleHandle(NULL);
	WNDCLASS wc = {};
	wc.lpfnWndProc = BreakpointDialogWndProc;
	wc.hInstance = hInstance;
	wc.hCursor = LoadCursor(0, IDC_ARROW);
	wc.lpszClassName = ClassName;
	RegisterClass(&wc);

	const DWORD exStyle = WS_EX_DLGMODALFRAME | WS_EX_CONTROLPARENT;
	const DWORD dwStyle = WS_CAPTION | WS_POPUP | WS_SYSMENU;

	RECT window_rect = { 0, 0, m_ClientWidth, m_ClientHeight };
	AdjustWindowRectEx(&window_rect, dwStyle, FALSE, exStyle);
	const int window_width = window_rect.right - window_rect.left;
	const int window_height = window_rect.bottom - window_rect.top;

	// Centre over the debugger, kept inside the monitor's work area
	RECT owner_rect;
	GetWindowRect(owner, &owner_rect);
	int x = owner_rect.left + ((owner_rect.right - owner_rect.left) - window_width) / 2;
	int y = owner_rect.top + ((owner_rect.bottom - owner_rect.top) - window_height) / 2;

	MONITORINFO monitor = { sizeof(MONITORINFO) };
	if (GetMonitorInfo(MonitorFromWindow(owner, MONITOR_DEFAULTTONEAREST), &monitor))
	{
		const RECT& work = monitor.rcWork;
		x = std::clamp(x, static_cast<int>(work.left), (std::max)(static_cast<int>(work.left), static_cast<int>(work.right) - window_width));
		y = std::clamp(y, static_cast<int>(work.top), (std::max)(static_cast<int>(work.top), static_cast<int>(work.bottom) - window_height));
	}

	const wchar_t* title = editing ? L"Edit Breakpoint" : L"Add Breakpoint";
	m_Hwnd = CreateWindowEx(exStyle, ClassName, title, dwStyle, x, y, window_width, window_height, owner, NULL, hInstance, this);
	if (m_Hwnd == NULL)
	{
		throw std::exception("CreateWindow Failed");
	}

	CreateControls();

	// Modal to the debugger
	EnableWindow(m_Owner, FALSE);
	ShowWindow(m_Hwnd, SW_SHOWNORMAL);
	SetFocus(m_EditAddress);
	SendMessageW(m_EditAddress, EM_SETSEL, 0, -1);
}

void BreakpointDialog::Close()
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

void BreakpointDialog::ReleaseFonts()
{
	for (HFONT* font : { &m_Font, &m_BoldFont, &m_MonoFont })
	{
		if (*font != NULL)
		{
			DeleteObject(*font);
			*font = NULL;
		}
	}
}

bool BreakpointDialog::HandleDialogMessage(MSG* msg)
{
	return m_Hwnd != NULL && IsDialogMessage(m_Hwnd, msg);
}

void BreakpointDialog::CreateControls()
{
	auto create = [this](const wchar_t* type, const wchar_t* text, DWORD style, int id, HFONT font, int x, int y, int w, int h, DWORD ex_style = 0)
	{
		HWND control = CreateWindowExW(ex_style, type, text, WS_CHILD | WS_VISIBLE | style, x, y, w, h, m_Hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), nullptr, nullptr);
		SendMessageW(control, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
		return control;
	};

	const int left = 16;
	const int width = m_ClientWidth - 32;
	const Breakpoint& breakpoint = m_Breakpoint;

	// What stops the game, as a segmented control
	create(L"STATIC", L"Stop when the game", SS_LEFT, 0, m_BoldFont, left, 16, width, 18);
	const int kind_widths[] = { 76, 76, 76, 130 };
	int x = left;
	for (int i = 0; i < m_KindCount; ++i)
	{
		const DWORD style = BS_AUTORADIOBUTTON | BS_PUSHLIKE | (i == 0 ? WS_GROUP | WS_TABSTOP : 0);
		m_KindButtons[i] = create(L"BUTTON", KindLabels[i], style, m_ControlKindId + i, m_Font, x, 38, kind_widths[i], 28);
		x += kind_widths[i] + 2;
	}

	Button_SetCheck(m_KindButtons[static_cast<int>(breakpoint.kind)], BST_CHECKED);

	// Address or range
	create(L"STATIC", L"Address", SS_LEFT | WS_GROUP, 0, m_BoldFont, left, 84, width, 18);
	const std::wstring address = breakpoint.start == breakpoint.end
		? std::format(L"{:04X}", breakpoint.start)
		: std::format(L"{:04X}-{:04X}", breakpoint.start, breakpoint.end);
	m_EditAddress = create(WC_EDITW, address.c_str(), WS_TABSTOP | ES_AUTOHSCROLL | ES_UPPERCASE, m_ControlAddressId, m_MonoFont, left, 106, 150, 26, WS_EX_CLIENTEDGE);
	m_Hints[0] = create(L"STATIC", L"One address, or a range as C000-C0FF", SS_LEFT, 0, m_Font, left + 162, 110, width - 162, 18);

	// Bank
	create(L"STATIC", L"Bank", SS_LEFT, 0, m_BoldFont, left, 146, width, 18);
	const std::wstring bank = breakpoint.bank >= 0 ? std::format(L"{:02X}", breakpoint.bank) : L"";
	m_EditBank = create(WC_EDITW, bank.c_str(), WS_TABSTOP | ES_AUTOHSCROLL | ES_UPPERCASE, m_ControlBankId, m_MonoFont, left, 168, 70, 26, WS_EX_CLIENTEDGE);
	SendMessageW(m_EditBank, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(L"Any"));
	m_Hints[1] = create(L"STATIC", L"For ROM and banked RAM. Empty stops in any bank.", SS_LEFT, 0, m_Font, left + 82, 172, width - 82, 18);

	// Condition
	create(L"STATIC", L"Condition, optional", SS_LEFT, 0, m_BoldFont, left, 208, width, 18);
	const std::wstring condition = Widen(breakpoint.condition);
	m_EditCondition = create(WC_EDITW, condition.c_str(), WS_TABSTOP | ES_AUTOHSCROLL, m_ControlConditionId, m_MonoFont, left, 230, width, 26, WS_EX_CLIENTEDGE);
	SendMessageW(m_EditCondition, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(L"a == $3C && value != 0"));
	m_Hints[2] = create(L"STATIC",
		L"Registers a to l, af to sp and pc, flags zf nf hf cf. For reads and writes, value is the byte and address where it went.",
		SS_LEFT, 0, m_Font, left, 260, width, 34);

	// What a hit does
	create(L"STATIC", L"When it is hit", SS_LEFT, 0, m_BoldFont, left, 306, width, 18);
	m_RadioPause = create(L"BUTTON", L"Pause the game", BS_AUTORADIOBUTTON | WS_GROUP | WS_TABSTOP, m_ControlPauseId, m_Font, left, 328, width, 22);
	m_RadioCount = create(L"BUTTON", L"Count the hit and keep running", BS_AUTORADIOBUTTON, m_ControlCountId, m_Font, left, 352, width, 22);
	Button_SetCheck(breakpoint.action == BreakpointAction::Count ? m_RadioCount : m_RadioPause, BST_CHECKED);

	// Footer, with a problem with the fields on the left
	const int footer_top = m_ClientHeight - m_FooterHeight;
	const int button_y = footer_top + (m_FooterHeight - 26) / 2;
	m_LabelError = create(L"STATIC", L"", SS_LEFT | SS_ENDELLIPSIS | WS_GROUP, 0, m_Font, left, footer_top + 8, m_ClientWidth - 32 - 196, 44);
	create(L"BUTTON", L"Cancel", WS_TABSTOP | BS_PUSHBUTTON | WS_GROUP, IDCANCEL, m_Font, m_ClientWidth - 16 - 88 - 8 - 88, button_y, 88, 26);
	create(L"BUTTON", m_Editing ? L"Save" : L"Add", WS_TABSTOP | BS_DEFPUSHBUTTON, IDOK, m_Font, m_ClientWidth - 16 - 88, button_y, 88, 26);
}

bool BreakpointDialog::ReadFields(Breakpoint* breakpoint, std::wstring* error) const
{
	*breakpoint = m_Breakpoint;

	for (int i = 0; i < m_KindCount; ++i)
	{
		if (Button_GetCheck(m_KindButtons[i]) == BST_CHECKED)
		{
			breakpoint->kind = static_cast<BreakpointKind>(i);
		}
	}

	// "4A3C", "C000-C0FF", or with a bank as the listing shows it, "01:4A3C"
	const std::wstring address_text = WithoutSpaces(GetText(m_EditAddress));
	std::wstring range = address_text;
	int bank_from_address = -1;

	const size_t colon = range.find(L':');
	if (colon != std::wstring::npos)
	{
		if (!ParseHex(range.substr(0, colon), 0x1FF, &bank_from_address))
		{
			*error = std::format(L"\"{}\" is not a bank and address, e.g. 01:4A3C", address_text);
			return false;
		}

		range = range.substr(colon + 1);
	}

	std::wstring start_text = range;
	std::wstring end_text = range;
	const size_t dash = range.find(L'-');
	if (dash != std::wstring::npos)
	{
		start_text = range.substr(0, dash);
		end_text = range.substr(dash + 1);
	}

	int start = 0;
	int end = 0;
	if (!ParseHex(start_text, 0xFFFF, &start) || !ParseHex(end_text, 0xFFFF, &end))
	{
		*error = address_text.empty()
			? std::wstring(L"Type an address, e.g. 4A3C")
			: std::format(L"\"{}\" is not an address or range, e.g. 4A3C or C000-C0FF", address_text);
		return false;
	}

	if (end < start)
	{
		*error = std::format(L"The range ends at {:04X}, before it starts at {:04X}", end, start);
		return false;
	}

	breakpoint->start = static_cast<uint16_t>(start);
	breakpoint->end = static_cast<uint16_t>(end);

	// Bank: the field, else one typed with the address, else any
	const std::wstring bank_text = WithoutSpaces(GetText(m_EditBank));
	breakpoint->bank = bank_from_address;
	if (!bank_text.empty())
	{
		int bank = 0;
		if (!ParseHex(bank_text, 0x1FF, &bank))
		{
			*error = std::format(L"\"{}\" is not a bank, e.g. 01", bank_text);
			return false;
		}

		breakpoint->bank = bank;
	}

	// Checked here so the message can say what is wrong before anything is added
	breakpoint->condition = Narrow(GetText(m_EditCondition));
	DebugCondition condition;
	std::string condition_error;
	if (!condition.Parse(breakpoint->condition, &condition_error))
	{
		*error = L"Condition: " + Widen(condition_error);
		return false;
	}

	breakpoint->action = Button_GetCheck(m_RadioCount) == BST_CHECKED ? BreakpointAction::Count : BreakpointAction::Pause;
	return true;
}

void BreakpointDialog::SetError(const std::wstring& error)
{
	SetWindowTextW(m_LabelError, error.c_str());
	if (!error.empty())
	{
		MessageBeep(MB_ICONWARNING);
	}
}

void BreakpointDialog::Submit()
{
	Breakpoint breakpoint;
	std::wstring error;
	if (!ReadFields(&breakpoint, &error))
	{
		SetError(error);
		return;
	}

	if (m_Accept && !m_Accept(breakpoint, &error))
	{
		SetError(error);
		return;
	}

	Close();
}

void BreakpointDialog::PaintBackground(HDC hdc)
{
	RECT client;
	GetClientRect(m_Hwnd, &client);

	RECT content = client;
	content.bottom -= m_FooterHeight;
	FillRect(hdc, &content, GetSysColorBrush(COLOR_WINDOW));

	RECT divider = client;
	divider.top = content.bottom;
	divider.bottom = divider.top + 1;
	SetDCBrushColor(hdc, DividerColour);
	FillRect(hdc, &divider, reinterpret_cast<HBRUSH>(GetStockObject(DC_BRUSH)));

	RECT footer = client;
	footer.top = divider.bottom;
	FillRect(hdc, &footer, GetSysColorBrush(COLOR_BTNFACE));
}

LRESULT BreakpointDialog::HandleMessage(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
	switch (msg)
	{
		case WM_CLOSE:
			Close();
			return 0;

		case WM_DESTROY:
			if (m_Owner != NULL)
			{
				EnableWindow(m_Owner, TRUE);
			}

			m_Hwnd = NULL;
			return 0;

		case WM_CTLCOLORSTATIC:
		{
			HDC hdc = reinterpret_cast<HDC>(wParam);
			HWND control = reinterpret_cast<HWND>(lParam);
			SetBkMode(hdc, TRANSPARENT);

			// The error sits in the footer, the rest on the white content
			if (control == m_LabelError)
			{
				SetTextColor(hdc, ErrorColour);
				return reinterpret_cast<LRESULT>(GetSysColorBrush(COLOR_BTNFACE));
			}

			const bool hint = control == m_Hints[0] || control == m_Hints[1] || control == m_Hints[2];
			SetTextColor(hdc, hint ? SecondaryTextColour : GetSysColor(COLOR_WINDOWTEXT));
			return reinterpret_cast<LRESULT>(GetSysColorBrush(COLOR_WINDOW));
		}

		case WM_ERASEBKGND:
			PaintBackground(reinterpret_cast<HDC>(wParam));
			return 1;

		case WM_PRINTCLIENT:
			// Themed buttons ask the parent to draw the background behind their rounded corners
			PaintBackground(reinterpret_cast<HDC>(wParam));
			return 0;

		case WM_COMMAND:
		{
			const int id = LOWORD(wParam);
			const int code = HIWORD(wParam);

			if (id == IDCANCEL)
			{
				Close();
				return 0;
			}

			if (id == IDOK)
			{
				Submit();
				return 0;
			}

			// A change clears the last problem
			if ((id == m_ControlAddressId || id == m_ControlBankId || id == m_ControlConditionId) && code == EN_CHANGE)
			{
				SetWindowTextW(m_LabelError, L"");
				return 0;
			}

			break;
		}
	}

	return DefWindowProc(hwnd, msg, wParam, lParam);
}
