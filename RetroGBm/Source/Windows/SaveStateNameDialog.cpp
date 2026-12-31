#include "Windows/SaveStateNameDialog.h"

#include <algorithm>
#include <cwctype>

namespace
{
	const wchar_t* ClassName = L"RetroGBmSaveStateNameDialog";

	LRESULT CALLBACK SaveStateNameDialogWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
	{
		SaveStateNameDialog* dialog = nullptr;
		if (msg == WM_NCCREATE)
		{
			CREATESTRUCT* create = reinterpret_cast<CREATESTRUCT*>(lParam);
			dialog = reinterpret_cast<SaveStateNameDialog*>(create->lpCreateParams);
			SetWindowLongPtr(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(dialog));
		}
		else
		{
			dialog = reinterpret_cast<SaveStateNameDialog*>(GetWindowLongPtr(hwnd, GWLP_USERDATA));
		}

		if (dialog == nullptr)
		{
			return DefWindowProc(hwnd, msg, wParam, lParam);
		}

		return dialog->HandleMessage(hwnd, msg, wParam, lParam);
	}

	const COLORREF DividerColour = RGB(223, 223, 223);
	const COLORREF ErrorColour = RGB(196, 43, 28);

	bool EqualsIgnoreCase(const std::wstring& a, const std::wstring& b)
	{
		return CompareStringOrdinal(a.c_str(), static_cast<int>(a.size()), b.c_str(), static_cast<int>(b.size()), TRUE) == CSTR_EQUAL;
	}

	// Names Windows keeps for devices, with or without an extension, e.g. "NUL" or "nul.1"
	bool IsDeviceName(const std::wstring& name)
	{
		std::wstring base = name.substr(0, name.find(L'.'));
		base.erase(base.find_last_not_of(L' ') + 1);

		for (const wchar_t* device : { L"CON", L"PRN", L"AUX", L"NUL" })
		{
			if (EqualsIgnoreCase(base, device))
			{
				return true;
			}
		}

		return base.size() == 4 && base[3] >= L'1' && base[3] <= L'9'
			&& (EqualsIgnoreCase(base.substr(0, 3), L"COM") || EqualsIgnoreCase(base.substr(0, 3), L"LPT"));
	}

	// Why a save state can't have this name, or empty when it can. Each save state is a file named after it,
	// and the rules match the Android app's so the files work there too
	std::wstring GetNameError(const std::wstring& name, const std::vector<std::wstring>& taken_names)
	{
		const std::wstring invalid_characters = L"/\\:*?\"<>|";

		if (name.empty())
		{
			return L"Enter a name";
		}

		if (name.size() > 50)
		{
			return L"Use a shorter name";
		}

		const bool invalid = std::any_of(name.begin(), name.end(), [&](wchar_t c) { return c < L' ' || invalid_characters.find(c) != std::wstring::npos; });
		if (invalid || name.front() == L'.')
		{
			return L"Names can't use " + invalid_characters + L" or start with a dot";
		}

		if (IsDeviceName(name))
		{
			return L"Windows doesn't allow this name";
		}

		if (std::any_of(taken_names.begin(), taken_names.end(), [&](const std::wstring& taken) { return EqualsIgnoreCase(taken, name); }))
		{
			return L"There is already a save state with this name";
		}

		return {};
	}
}

SaveStateNameDialog::~SaveStateNameDialog()
{
	Close();
	UnregisterClass(ClassName, GetModuleHandle(NULL));

	if (m_Font != NULL)
	{
		DeleteObject(m_Font);
	}
}

std::wstring SaveStateNameDialog::GetNewName(const std::vector<std::wstring>& taken_names)
{
	int number = 1;
	std::wstring name = L"Save 1";
	while (!GetNameError(name, taken_names).empty())
	{
		name = L"Save " + std::to_wstring(++number);
	}

	return name;
}

void SaveStateNameDialog::Show(HWND owner, const std::wstring& title, const std::wstring& name, const std::wstring& confirm_text, std::vector<std::wstring> taken_names, Accept accept)
{
	if (IsOpen())
	{
		SetForegroundWindow(m_Hwnd);
		return;
	}

	m_Owner = owner;
	m_TakenNames = std::move(taken_names);
	m_Accept = std::move(accept);

	if (m_Font == NULL)
	{
		NONCLIENTMETRICS metrics = { sizeof(NONCLIENTMETRICS) };
		SystemParametersInfo(SPI_GETNONCLIENTMETRICS, sizeof(metrics), &metrics, 0);
		m_Font = CreateFontIndirect(&metrics.lfMessageFont);
	}

	HINSTANCE hInstance = GetModuleHandle(NULL);
	WNDCLASS wc = {};
	wc.lpfnWndProc = SaveStateNameDialogWndProc;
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

	// The owner is larger and kept on screen, so centring over it is enough
	RECT owner_rect;
	GetWindowRect(owner, &owner_rect);
	const int x = owner_rect.left + ((owner_rect.right - owner_rect.left) - window_width) / 2;
	const int y = owner_rect.top + ((owner_rect.bottom - owner_rect.top) - window_height) / 2;

	m_Hwnd = CreateWindowEx(exStyle, ClassName, title.c_str(), dwStyle, x, y, window_width, window_height, owner, NULL, hInstance, this);
	if (m_Hwnd == NULL)
	{
		throw std::exception("CreateWindow Failed");
	}

	CreateControls(name, confirm_text);
	UpdateError();

	// Modal to the save state window
	EnableWindow(m_Owner, FALSE);
	ShowWindow(m_Hwnd, SW_SHOWNORMAL);
	SetFocus(m_EditName);
	SendMessageW(m_EditName, EM_SETSEL, 0, -1);
}

void SaveStateNameDialog::Close()
{
	if (m_Hwnd == NULL)
	{
		return;
	}

	// Enable the owner first so it is activated when this window goes
	EnableWindow(m_Owner, TRUE);
	DestroyWindow(m_Hwnd);
}

bool SaveStateNameDialog::HandleDialogMessage(MSG* msg)
{
	return m_Hwnd != NULL && IsDialogMessage(m_Hwnd, msg);
}

void SaveStateNameDialog::CreateControls(const std::wstring& name, const std::wstring& confirm_text)
{
	auto create = [this](const wchar_t* type, const wchar_t* text, DWORD style, int id, int x, int y, int w, int h, DWORD ex_style = 0)
	{
		HWND control = CreateWindowExW(ex_style, type, text, WS_CHILD | WS_VISIBLE | style, x, y, w, h, m_Hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), nullptr, nullptr);
		SendMessageW(control, WM_SETFONT, reinterpret_cast<WPARAM>(m_Font), TRUE);
		return control;
	};

	const int width = m_ClientWidth - 24;
	create(L"STATIC", L"Name:", SS_LEFT, 0, 12, 10, width, 16);
	m_EditName = create(L"EDIT", name.c_str(), WS_TABSTOP | ES_AUTOHSCROLL, m_ControlNameId, 12, 30, width, 23, WS_EX_CLIENTEDGE);
	m_LabelError = create(L"STATIC", L"", SS_LEFT | SS_NOPREFIX, 0, 12, 60, width, 18);

	const int button_y = m_ClientHeight - m_FooterHeight + (m_FooterHeight - 24) / 2;
	m_ButtonConfirm = create(L"BUTTON", confirm_text.c_str(), WS_TABSTOP | BS_DEFPUSHBUTTON, IDOK, m_ClientWidth - 12 - 75 - 6 - 75, button_y, 75, 24);
	create(L"BUTTON", L"Cancel", WS_TABSTOP | BS_PUSHBUTTON, IDCANCEL, m_ClientWidth - 12 - 75, button_y, 75, 24);
}

std::wstring SaveStateNameDialog::GetName() const
{
	std::wstring text(static_cast<size_t>(GetWindowTextLengthW(m_EditName)), L'\0');
	GetWindowTextW(m_EditName, text.data(), static_cast<int>(text.size()) + 1);

	const auto is_space = [](wchar_t c) { return std::iswspace(c) != 0; };
	text.erase(text.begin(), std::find_if_not(text.begin(), text.end(), is_space));
	text.erase(std::find_if_not(text.rbegin(), text.rend(), is_space).base(), text.end());
	return text;
}

void SaveStateNameDialog::UpdateError()
{
	const std::wstring error = GetNameError(GetName(), m_TakenNames);
	SetWindowTextW(m_LabelError, error.c_str());
	EnableWindow(m_ButtonConfirm, error.empty());
}

void SaveStateNameDialog::Submit()
{
	// Enter arrives here whether or not the button is enabled
	const std::wstring name = GetName();
	if (!GetNameError(name, m_TakenNames).empty())
	{
		return;
	}

	const Accept accept = std::move(m_Accept);
	Close();
	accept(name);
}

void SaveStateNameDialog::PaintBackground(HDC hdc)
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

LRESULT SaveStateNameDialog::HandleMessage(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
	switch (msg)
	{
		case WM_CLOSE:
			Close();
			return 0;

		case WM_DESTROY:
			m_Hwnd = NULL;
			return 0;

		case WM_CTLCOLORSTATIC:
		{
			HDC hdc = reinterpret_cast<HDC>(wParam);
			SetBkMode(hdc, TRANSPARENT);
			SetTextColor(hdc, reinterpret_cast<HWND>(lParam) == m_LabelError ? ErrorColour : GetSysColor(COLOR_WINDOWTEXT));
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

			if (id == m_ControlNameId && HIWORD(wParam) == EN_CHANGE)
			{
				UpdateError();
				return 0;
			}

			break;
		}
	}

	return DefWindowProc(hwnd, msg, wParam, lParam);
}
