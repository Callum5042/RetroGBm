#pragma once

#define WIN32_LEAN_AND_MEAN
#include <Windows.h>

#include <functional>
#include <string>
#include <vector>

// Asks for the name of a new or renamed save state. Disables its owner while open.
class SaveStateNameDialog
{
public:
	// Called with the name, once the dialog has closed
	using Accept = std::function<void(const std::wstring& name)>;

	SaveStateNameDialog() = default;
	virtual ~SaveStateNameDialog();

	// taken_names are the other save states, which the name can't match
	void Show(HWND owner, const std::wstring& title, const std::wstring& name, const std::wstring& confirm_text, std::vector<std::wstring> taken_names, Accept accept);
	void Close();

	inline bool IsOpen() const { return m_Hwnd != NULL; }

	// "Save 1", or the first number that isn't used yet
	static std::wstring GetNewName(const std::vector<std::wstring>& taken_names);

	// Handles Tab, Enter and Esc. Returns true if the message was consumed.
	bool HandleDialogMessage(MSG* msg);

	LRESULT HandleMessage(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);

private:
	HWND m_Hwnd = NULL;
	HWND m_Owner = NULL;
	std::vector<std::wstring> m_TakenNames;
	Accept m_Accept;

	static const int m_ClientWidth = 320;
	static const int m_ClientHeight = 135;
	static const int m_FooterHeight = 44;

	HFONT m_Font = NULL;

	void CreateControls(const std::wstring& name, const std::wstring& confirm_text);
	void PaintBackground(HDC hdc);

	// The typed name without spaces around it
	std::wstring GetName() const;
	void UpdateError();
	void Submit();

	HWND m_EditName = NULL;
	HWND m_LabelError = NULL;
	HWND m_ButtonConfirm = NULL;

	static const int m_ControlNameId = 100;
};
