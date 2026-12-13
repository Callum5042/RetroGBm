#pragma once

#define WIN32_LEAN_AND_MEAN
#include <Windows.h>

#include <RetroGBm/Debugger.h>

#include <cstdint>
#include <string>
#include <vector>

class CgbEmulator;

// The debugger's code listing: the instructions around PC, decoded from the bus as it is mapped now.
// A child window that paints itself. Clicking the margin or pressing F9 asks the parent to toggle a
// breakpoint, sent as WM_COMMAND with NotifyToggleBreakpoint. Right-click comes as WM_CONTEXTMENU.
class DisassemblyView
{
public:
	DisassemblyView() = default;
	~DisassemblyView();

	void Create(HWND parent, int id, HFONT mono_font);
	inline HWND GetHwnd() const { return m_Hwnd; }

	// What to show: the game paused at state, running since its last pause, or nothing loaded (null emulator)
	void SetState(CgbEmulator* emulator, const DebugState* state, bool running, const std::vector<Breakpoint>& breakpoints);

	// Shows an address with the cursor on it
	void GoTo(uint16_t address);
	void GoToPc();

	bool HasCursor() const;
	uint16_t GetCursorAddress() const { return m_Cursor; }
	int GetCursorBank() const;

	// The cursor's line as "01:4A3C  CD 3C 4A  call $4A3C"
	std::wstring GetCursorText() const;

	// Bank for an execute breakpoint at an address: the ROM bank mapped there now, or any bank elsewhere
	static int BreakpointBank(CgbEmulator* emulator, uint16_t address);

	// WM_COMMAND notification codes sent to the parent
	static const int NotifyToggleBreakpoint = 0x100;

	LRESULT HandleMessage(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);

private:
	HWND m_Hwnd = NULL;
	int m_Id = 0;
	HFONT m_MonoFont = NULL;
	int m_CharWidth = 8;
	int m_RowHeight = 20;

	// From the debugger window
	CgbEmulator* m_Emulator = nullptr;
	bool m_Running = false;
	bool m_HasState = false;
	uint16_t m_Pc = 0;
	uint64_t m_PauseSequence = 0;
	std::vector<Breakpoint> m_Breakpoints;

	struct Line
	{
		uint16_t address = 0;
		int bank = 0;
		uint8_t length = 1;
		uint8_t bytes[3] = {};
		std::wstring text;
		std::wstring hint;
	};

	// The listing starts at m_Top and runs on to fill the view
	uint16_t m_Top = 0;
	std::vector<Line> m_Lines;
	void Reload();

	uint16_t m_Cursor = 0;
	bool m_CursorSet = false;

	int VisibleRows() const;
	int RowOf(uint16_t address) const;

	// Instruction starts before and after an address, decoded from the bus
	uint16_t PreviousInstruction(uint16_t address) const;
	uint16_t NextInstruction(uint16_t address) const;
	uint16_t BackRows(uint16_t address, int rows) const;

	// Scrolls so an address is a line, a few rows from the top if it was out of view
	void ScrollTo(uint16_t address);
	void ScrollRows(int rows);
	void MoveCursor(int rows);
	void UpdateScrollBar();

	bool HasBreakpointAt(const Line& line, bool* enabled) const;

	void Paint(HDC hdc);
	std::wstring LineText(const Line& line) const;
};
