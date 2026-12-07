#pragma once

#define WIN32_LEAN_AND_MEAN
#include <Windows.h>

#include <RetroGBm/Debugger.h>

#include <functional>
#include <string>

// Add or edit a breakpoint: what stops the game (running, reading or writing an address or range),
// an optional bank and condition, and whether to pause or only count the hit. Disables its owner while open.
class BreakpointDialog
{
public:
	// Called with the breakpoint on Add or Save. Returns false with a message to keep the dialog open.
	using Accept = std::function<bool(const Breakpoint& breakpoint, std::wstring* error)>;

	BreakpointDialog() = default;
	virtual ~BreakpointDialog();

	// editing: the breakpoint's id is kept and the button says Save
	void Show(HWND owner, const Breakpoint& breakpoint, bool editing, Accept accept);
	void Close();

	inline bool IsOpen() const { return m_Hwnd != NULL; }

	// Handles Tab, Enter and Esc. Returns true if the message was consumed.
	bool HandleDialogMessage(MSG* msg);

	LRESULT HandleMessage(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);

private:
	HWND m_Hwnd = NULL;
	HWND m_Owner = NULL;
	Breakpoint m_Breakpoint;
	bool m_Editing = false;
	Accept m_Accept;

	static const int m_ClientWidth = 480;
	static const int m_ClientHeight = 450;
	static const int m_FooterHeight = 60;

	HFONT m_Font = NULL;
	HFONT m_BoldFont = NULL;
	HFONT m_MonoFont = NULL;
	void ReleaseFonts();

	void CreateControls();
	void PaintBackground(HDC hdc);

	// Reads the fields into a breakpoint, or says what is wrong
	bool ReadFields(Breakpoint* breakpoint, std::wstring* error) const;
	void Submit();
	void SetError(const std::wstring& error);

	static const int m_KindCount = 4;
	HWND m_KindButtons[m_KindCount] = {};
	HWND m_EditAddress = NULL;
	HWND m_EditBank = NULL;
	HWND m_EditCondition = NULL;
	HWND m_RadioPause = NULL;
	HWND m_RadioCount = NULL;
	HWND m_LabelError = NULL;
	HWND m_Hints[3] = {};

	static const int m_ControlKindId = 100;
	static const int m_ControlAddressId = 110;
	static const int m_ControlBankId = 111;
	static const int m_ControlConditionId = 112;
	static const int m_ControlPauseId = 120;
	static const int m_ControlCountId = 121;
};
