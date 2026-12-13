#pragma once

#define WIN32_LEAN_AND_MEAN
#include <Windows.h>

#include <RetroGBm/Debugger.h>

#include "Windows/BreakpointDialog.h"
#include "Windows/DisassemblyView.h"

#include <cstdint>
#include <string>
#include <vector>

class Application;
class CgbEmulator;

// Tools > Debugger: runs the game an instruction, a routine or a frame at a time, and shows the
// CPU's registers and the hardware state around it while paused
class DebuggerWindow
{
public:
	DebuggerWindow(Application* application);
	virtual ~DebuggerWindow();

	void Create();
	void Destroy();

	inline bool IsOpen() const { return m_Hwnd != NULL; }
	void Focus();

	// Called from the main loop, with or without a game running
	void Update();

	// Handles the debugger's keys, Tab and Esc for this window. Returns true if the message was consumed.
	bool HandleDialogMessage(MSG* msg);

	LRESULT HandleMessage(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);

private:
	Application* m_Application = nullptr;

	HWND m_Hwnd = NULL;

	void WindowCreate(int width, int height);
	void CreateControls();
	void Layout();
	void Paint(HDC hdc);

	// Fonts and brushes, released once the window and its controls are gone
	void ReleaseResources();

	// What is shown: a copy of the debugger's state taken while paused, kept while the game runs
	CgbEmulator* m_Emulator = nullptr;
	uint64_t m_GameNumber = 0;
	bool m_Loaded = false;
	bool m_Running = false;
	bool m_HasState = false;
	DebugState m_State;
	std::vector<Breakpoint> m_Breakpoints;
	ULONGLONG m_LastRefresh = 0;
	void Refresh();

	// Title shows the loaded ROM
	std::string m_TitleFilename;
	void UpdateTitle();

	// Run control
	void ContinueOrPause();
	void StepInto();
	void StepOver();
	void StepOut();
	void StepFrame();
	void RunToCursor();
	bool CanStep() const;

	// Status bar: why the game is paused, or a problem with a value typed in
	HWND m_StatusBar = NULL;
	std::wstring m_StatusMessage;
	void SetStatusMessage(const std::wstring& message);
	void UpdateStatus();
	std::wstring PauseText() const;

	// Layout
	static const int m_ClientWidth = 1200;
	static const int m_ClientHeight = 780;
	static const int m_CommandBarHeight = 52;
	static const int m_SideWidth = 300;
	static const int m_Margin = 10;

	HFONT m_Font = NULL;
	HFONT m_BoldFont = NULL;
	HFONT m_MonoFont = NULL;

	// Command bar
	enum class Command
	{
		Continue,
		StepInto,
		StepOver,
		StepOut,
		RunToCursor,
		StepFrame,
		Count
	};

	static const int m_CommandCount = static_cast<int>(Command::Count);
	HWND m_CommandButtons[m_CommandCount] = {};
	HWND m_Tooltip = NULL;
	void CreateCommandBar();
	void LayoutCommandBar();
	void UpdateCommandBar();

	// Go to box at the right of the command bar
	HWND m_GoToEdit = NULL;
	RECT m_GoToField = {};
	void GoToAddress();

	// Code listing on the left
	DisassemblyView m_Disassembly;
	RECT m_DisassemblyPanel = {};
	void ToggleBreakpointAtCursor();
	void SetPcAtCursor();
	void ShowCursorInMemory();
	void CopyListing(bool address_only);
	void ShowDisassemblyMenu(POINT screen_point);

	// Under the listing: breakpoints, the call stack and the words on the stack
	static const int m_BottomHeight = 210;
	RECT m_BreakpointsPanel = {};
	RECT m_CallStackPanel = {};
	RECT m_StackPanel = {};
	HWND m_BreakpointList = NULL;
	HWND m_ButtonAddBreakpoint = NULL;
	HWND m_ButtonRemoveAll = NULL;
	HWND m_CallStackList = NULL;
	HWND m_StackList = NULL;
	void CreateLists();
	void LayoutLists();
	void UpdateLists();

	// Set while the lists are filled, so their change notifications are ignored
	bool m_UpdatingLists = false;

	// Where double-clicking a call stack or stack row goes in the listing
	std::vector<int> m_CallStackTargets;
	std::vector<int> m_StackTargets;
	std::vector<uint8_t> m_StackBytes;

	BreakpointDialog m_BreakpointDialog;
	void AddBreakpoint();
	void EditBreakpoint(int index);
	void RemoveBreakpoint(int index);
	void RemoveAllBreakpoints();
	void SetBreakpointEnabled(int index, bool enabled);
	void ShowBreakpointMenu(POINT screen_point);
	int SelectedBreakpoint() const;

	// Panels down the right: white boxes painted by the window, with the register fields on top
	RECT m_RegistersPanel = {};
	RECT m_InterruptsPanel = {};
	RECT m_VideoPanel = {};
	RECT m_CartridgePanel = {};
	void LayoutPanels();
	void PaintPanels(HDC hdc);
	void PaintPanel(HDC hdc, const RECT& panel, const wchar_t* title, const std::wstring& note);
	void PaintRows(HDC hdc, const RECT& panel, const std::wstring* labels, const std::wstring* values, int count);

	// Registers: AF, BC, DE, HL, SP and PC, typed over while paused. Enter or leaving the field sets it.
	static const int m_RegisterCount = 6;
	HWND m_RegisterEdits[m_RegisterCount] = {};
	RECT m_RegisterFields[m_RegisterCount] = {};
	std::wstring m_RegisterText[m_RegisterCount];
	void CommitRegister(int index);
	void PaintField(HDC hdc, const RECT& field, HWND edit);
	int FieldAt(POINT point) const;

	// Flags Z, N, H and C as toggle buttons
	static const int m_FlagCount = 4;
	HWND m_FlagButtons[m_FlagCount] = {};
	void CommitFlags();

	// Links under the cartridge panel
	HWND m_LinkMemory = NULL;
	HWND m_LinkProperties = NULL;

	static const int m_ControlStatusBarId = 1000;
	static const int m_ControlCommandId = 1100;
	static const int m_ControlRegisterId = 1200;
	static const int m_ControlFlagId = 1300;
	static const int m_ControlLinkMemoryId = 1400;
	static const int m_ControlLinkPropertiesId = 1401;
	static const int m_ControlDisassemblyId = 1500;
	static const int m_ControlGoToId = 1501;
	static const int m_ControlBreakpointListId = 1600;
	static const int m_ControlAddBreakpointId = 1601;
	static const int m_ControlRemoveAllId = 1602;
	static const int m_ControlCallStackId = 1603;
	static const int m_ControlStackId = 1604;
};
