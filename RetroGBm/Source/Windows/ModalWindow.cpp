#include "Windows/ModalWindow.h"

#include <algorithm>

namespace
{
	const COLORREF DividerColour = RGB(223, 223, 223);

	LRESULT CALLBACK ModalWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
	{
		if (msg == WM_NCCREATE)
		{
			CREATESTRUCT* create = reinterpret_cast<CREATESTRUCT*>(lParam);
			SetWindowLongPtr(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(create->lpCreateParams));
		}

		ModalWindow* window = reinterpret_cast<ModalWindow*>(GetWindowLongPtr(hwnd, GWLP_USERDATA));
		return window != nullptr ? window->HandleMessage(hwnd, msg, wParam, lParam) : DefWindowProc(hwnd, msg, wParam, lParam);
	}

	// Where a window goes to be centred over its owner, kept inside the monitor's work area
	POINT GetCentredPosition(HWND owner, int width, int height)
	{
		RECT rect;
		GetWindowRect(owner, &rect);
		POINT position = { (rect.left + rect.right - width) / 2, (rect.top + rect.bottom - height) / 2 };

		MONITORINFO monitor = { sizeof(MONITORINFO) };
		if (GetMonitorInfo(MonitorFromWindow(owner, MONITOR_DEFAULTTONEAREST), &monitor))
		{
			const RECT& work = monitor.rcWork;
			position.x = std::clamp(position.x, work.left, (std::max)(work.left, work.right - width));
			position.y = std::clamp(position.y, work.top, (std::max)(work.top, work.bottom - height));
		}

		return position;
	}
}

ModalWindow::ModalWindow(const wchar_t* class_name, int client_width, int client_height)
	: m_ClientWidth(client_width), m_ClientHeight(client_height), m_ClassName(class_name)
{
}

ModalWindow::~ModalWindow()
{
	Close();
	UnregisterClass(m_ClassName, GetModuleHandle(NULL));

	if (m_Font != NULL)
	{
		DeleteObject(m_Font);
	}
}

void ModalWindow::Create(HWND owner, const std::wstring& title)
{
	m_Owner = owner;

	if (m_Font == NULL)
	{
		NONCLIENTMETRICS metrics = { sizeof(NONCLIENTMETRICS) };
		SystemParametersInfo(SPI_GETNONCLIENTMETRICS, sizeof(metrics), &metrics, 0);
		m_Font = CreateFontIndirect(&metrics.lfMessageFont);
	}

	HINSTANCE hInstance = GetModuleHandle(NULL);
	WNDCLASS wc = {};
	wc.lpfnWndProc = ModalWndProc;
	wc.hInstance = hInstance;
	wc.hCursor = LoadCursor(0, IDC_ARROW);
	wc.lpszClassName = m_ClassName;
	RegisterClass(&wc);

	const DWORD exStyle = WS_EX_DLGMODALFRAME | WS_EX_CONTROLPARENT;
	const DWORD dwStyle = WS_CAPTION | WS_POPUP | WS_SYSMENU;

	RECT window_rect = { 0, 0, m_ClientWidth, m_ClientHeight };
	AdjustWindowRectEx(&window_rect, dwStyle, FALSE, exStyle);
	const int width = window_rect.right - window_rect.left;
	const int height = window_rect.bottom - window_rect.top;
	const POINT position = GetCentredPosition(owner, width, height);

	m_Hwnd = CreateWindowEx(exStyle, m_ClassName, title.c_str(), dwStyle, position.x, position.y, width, height, owner, NULL, hInstance, this);
	if (m_Hwnd == NULL)
	{
		throw std::exception("CreateWindow Failed");
	}
}

HWND ModalWindow::CreateControl(const wchar_t* type, const wchar_t* text, DWORD style, int id, int x, int y, int width, int height, DWORD ex_style)
{
	HWND control = CreateWindowExW(ex_style, type, text, WS_CHILD | WS_VISIBLE | style, x, y, width, height, m_Hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), nullptr, nullptr);
	SendMessageW(control, WM_SETFONT, reinterpret_cast<WPARAM>(m_Font), TRUE);
	return control;
}

HWND ModalWindow::CreateFooterButtons(const wchar_t* confirm_text, DWORD confirm_style)
{
	const int y = m_ClientHeight - (FooterHeight + ButtonHeight) / 2;
	const int cancel_x = m_ClientWidth - Margin - ButtonWidth;

	HWND confirm = CreateControl(L"BUTTON", confirm_text, WS_TABSTOP | confirm_style, IDOK, cancel_x - ButtonGap - ButtonWidth, y, ButtonWidth, ButtonHeight);
	CreateControl(L"BUTTON", L"Cancel", WS_TABSTOP | BS_PUSHBUTTON, IDCANCEL, cancel_x, y, ButtonWidth, ButtonHeight);
	return confirm;
}

void ModalWindow::ShowModal(HWND focus)
{
	m_LastFocus = focus;
	EnableWindow(m_Owner, FALSE);
	ShowWindow(m_Hwnd, SW_SHOWNORMAL);
	SetFocus(focus);
}

void ModalWindow::Close()
{
	if (m_Hwnd == NULL)
	{
		return;
	}

	// Enable the owner first so it is activated when this window goes
	EnableWindow(m_Owner, TRUE);
	DestroyWindow(m_Hwnd);
}

bool ModalWindow::HandleDialogMessage(MSG* msg)
{
	return m_Hwnd != NULL && IsDialogMessage(m_Hwnd, msg);
}

void ModalWindow::PaintBackground(HWND hwnd, HDC hdc)
{
	RECT client;
	GetClientRect(hwnd, &client);

	RECT content = client;
	content.bottom -= FooterHeight;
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

LRESULT ModalWindow::HandleMessage(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
	switch (msg)
	{
		case WM_CLOSE:
			Close();
			return 0;

		case WM_DESTROY:
			m_Hwnd = NULL;
			OnClosed();
			return 0;

		case WM_ACTIVATE:
			if (LOWORD(wParam) != WA_INACTIVE)
			{
				SetFocus(m_LastFocus);
			}
			else if (IsChild(hwnd, GetFocus()))
			{
				m_LastFocus = GetFocus();
			}
			return 0;

		case WM_ERASEBKGND:
			PaintBackground(hwnd, reinterpret_cast<HDC>(wParam));
			return 1;

		case WM_PRINTCLIENT:
			// Themed buttons ask the parent to draw the background behind their rounded corners
			PaintBackground(hwnd, reinterpret_cast<HDC>(wParam));
			return 0;

		case WM_COMMAND:
			if (LOWORD(wParam) == IDCANCEL)
			{
				Close();
				return 0;
			}
			break;
	}

	return DefWindowProc(hwnd, msg, wParam, lParam);
}
