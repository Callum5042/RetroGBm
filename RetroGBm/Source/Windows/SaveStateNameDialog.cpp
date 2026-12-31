#include "Windows/SaveStateNameDialog.h"

#include <algorithm>
#include <cwctype>

namespace
{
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

SaveStateNameDialog::SaveStateNameDialog() : ModalWindow(L"RetroGBmSaveStateNameDialog", 320, 135)
{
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
	m_TakenNames = std::move(taken_names);
	m_Accept = std::move(accept);

	Create(owner, title);
	CreateControls(name, confirm_text);
	UpdateError();

	ShowModal(m_EditName);
	SendMessageW(m_EditName, EM_SETSEL, 0, -1);
}

void SaveStateNameDialog::CreateControls(const std::wstring& name, const std::wstring& confirm_text)
{
	const int width = m_ClientWidth - 2 * Margin;
	CreateControl(L"STATIC", L"Name:", SS_LEFT, 0, Margin, 10, width, 16);
	m_EditName = CreateControl(L"EDIT", name.c_str(), WS_TABSTOP | ES_AUTOHSCROLL, m_ControlNameId, Margin, 30, width, 23, WS_EX_CLIENTEDGE);
	m_LabelError = CreateControl(L"STATIC", L"", SS_LEFT | SS_NOPREFIX, 0, Margin, 60, width, 18);
	m_ButtonConfirm = CreateFooterButtons(confirm_text.c_str(), BS_DEFPUSHBUTTON);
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

LRESULT SaveStateNameDialog::HandleMessage(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
	switch (msg)
	{
		case WM_CTLCOLORSTATIC:
		{
			HDC hdc = reinterpret_cast<HDC>(wParam);
			SetBkMode(hdc, TRANSPARENT);
			SetTextColor(hdc, reinterpret_cast<HWND>(lParam) == m_LabelError ? ErrorColour : GetSysColor(COLOR_WINDOWTEXT));
			return reinterpret_cast<LRESULT>(GetSysColorBrush(COLOR_WINDOW));
		}

		case WM_COMMAND:
		{
			const int id = LOWORD(wParam);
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

	return ModalWindow::HandleMessage(hwnd, msg, wParam, lParam);
}
