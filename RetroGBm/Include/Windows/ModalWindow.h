#pragma once

#define WIN32_LEAN_AND_MEAN
#include <Windows.h>

#include <string>

// A fixed size window that disables its owner while open, with a footer along the bottom for its main buttons
class ModalWindow
{
public:
	virtual ~ModalWindow();

	void Close();
	inline bool IsOpen() const { return m_Hwnd != NULL; }

	// Handles Tab, Enter and Esc. Returns true if the message was consumed.
	virtual bool HandleDialogMessage(MSG* msg);

	virtual LRESULT HandleMessage(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);

protected:
	ModalWindow(const wchar_t* class_name, int client_width, int client_height);

	// Creates the window, hidden and centred over the owner, ready for its controls
	void Create(HWND owner, const std::wstring& title);
	HWND CreateControl(const wchar_t* type, const wchar_t* text, DWORD style, int id, int x, int y, int width, int height, DWORD ex_style = 0);

	// The two buttons in the footer. Returns the confirm one, whose id is IDOK
	HWND CreateFooterButtons(const wchar_t* confirm_text, DWORD confirm_style);

	// Shows the window and disables the owner
	void ShowModal(HWND focus);

	// Called when the window has closed. A class that overrides it must call Close in its destructor
	virtual void OnClosed() {}

	static const int Margin = 12;
	static const int ButtonWidth = 75;
	static const int ButtonHeight = 24;
	static const int ButtonGap = 6;
	static const int FooterHeight = 44;

	const int m_ClientWidth;
	const int m_ClientHeight;

	HWND m_Hwnd = NULL;

private:
	void PaintBackground(HWND hwnd, HDC hdc);

	const wchar_t* m_ClassName = nullptr;
	HWND m_Owner = NULL;
	HFONT m_Font = NULL;

	// The control to focus when switching back to the window
	HWND m_LastFocus = NULL;
};
