#include "Windows/DebuggerWindow.h"
#include "Windows/MainWindow.h"
#include "Application.h"
#include "../resource.h"

#include <CommCtrl.h>
#include <windowsx.h>
#pragma comment(lib, "comctl32.lib")

#include <RetroGBm/CgbEmulator.h>
#include <RetroGBm/Cartridge/BaseCartridge.h>

#include <algorithm>
#include <cwctype>
#include <filesystem>
#include <format>
#include <string>

namespace
{
	const wchar_t* ClassName = L"RetroGBmDebugger";

	static DebuggerWindow* GetWindow(HWND hwnd, UINT uMsg, WPARAM wParam, LPARAM lParam)
	{
		DebuggerWindow* window = nullptr;
		if (uMsg == WM_NCCREATE)
		{
			CREATESTRUCT* pCreate = reinterpret_cast<CREATESTRUCT*>(lParam);
			window = reinterpret_cast<DebuggerWindow*>(pCreate->lpCreateParams);
			SetWindowLongPtr(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(window));
		}
		else
		{
			window = reinterpret_cast<DebuggerWindow*>(GetWindowLongPtr(hwnd, GWLP_USERDATA));
		}

		return window;
	}

	static LRESULT CALLBACK DebuggerWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
	{
		DebuggerWindow* window = GetWindow(hwnd, msg, wParam, lParam);
		if (window == nullptr)
		{
			return DefWindowProc(hwnd, msg, wParam, lParam);
		}

		return window->HandleMessage(hwnd, msg, wParam, lParam);
	}

	const COLORREF BodyColour = RGB(243, 243, 243);
	const COLORREF DividerColour = RGB(223, 223, 223);
	const COLORREF PanelColour = RGB(255, 255, 255);
	const COLORREF PanelBorderColour = RGB(200, 200, 200);
	const COLORREF TextColour = RGB(27, 27, 27);
	const COLORREF LabelColour = RGB(93, 93, 93);
	const COLORREF DimColour = RGB(150, 150, 150);
	const COLORREF FieldBorderColour = RGB(209, 209, 209);
	const COLORREF FieldFocusColour = RGB(0, 95, 184);
	const COLORREF CurrentColour = RGB(255, 244, 206);

	const wchar_t* RegisterNames[] = { L"AF", L"BC", L"DE", L"HL", L"SP", L"PC" };
	const wchar_t* FlagNames[] = { L"Z", L"N", L"H", L"C" };
	const wchar_t* FlagTitles[] = { L"Zero", L"Subtract", L"Half carry", L"Carry" };
	const uint8_t FlagBits[] = { 0x80, 0x40, 0x20, 0x10 };

	// Same order as DebuggerWindow::Command
	const wchar_t* CommandLabels[] = { L"Continue", L"Step into", L"Step over", L"Step out", L"Run to cursor", L"Step frame" };
	const wchar_t* CommandTips[] = { L"Continue or pause (F5)", L"Step into (F11)", L"Step over (F10)", L"Step out (Shift+F11)", L"Run to cursor (Ctrl+F10)", L"Run one frame" };

	// Context menu of the code listing
	enum DisassemblyMenu
	{
		MenuToggleBreakpoint = 1,
		MenuRunToCursor,
		MenuSetPc,
		MenuGoToAddress,
		MenuGoToPc,
		MenuShowInMemory,
		MenuCopy,
		MenuCopyAddress
	};

	int MeasureText(HFONT font, const std::wstring& text)
	{
		HDC hdc = GetDC(NULL);
		HGDIOBJ previous = SelectObject(hdc, font);

		SIZE size = {};
		GetTextExtentPoint32W(hdc, text.c_str(), static_cast<int>(text.size()), &size);

		SelectObject(hdc, previous);
		ReleaseDC(NULL, hdc);
		return size.cx;
	}

	int FontHeight(HFONT font)
	{
		HDC hdc = GetDC(NULL);
		HGDIOBJ previous = SelectObject(hdc, font);

		TEXTMETRIC metrics = {};
		GetTextMetrics(hdc, &metrics);

		SelectObject(hdc, previous);
		ReleaseDC(NULL, hdc);
		return metrics.tmHeight;
	}

	std::wstring GetText(HWND control)
	{
		std::wstring text(static_cast<size_t>(GetWindowTextLength(control)), L'\0');
		GetWindowText(control, text.data(), static_cast<int>(text.size()) + 1);
		return text;
	}

	// 1 to 4 hex digits after an optional "$" or "0x"
	bool ParseHex16(std::wstring text, uint16_t* value)
	{
		text.erase(std::remove_if(text.begin(), text.end(), [](wchar_t c) { return std::iswspace(c); }), text.end());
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

		uint16_t result = 0;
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

			result = static_cast<uint16_t>((result << 4) | digit);
		}

		*value = result;
		return true;
	}

	// Names of the interrupts set in IE or IF
	std::wstring InterruptNames(uint8_t bits)
	{
		const wchar_t* names[] = { L"VBlank", L"STAT", L"Timer", L"Serial", L"Joypad" };

		std::wstring text;
		for (int i = 0; i < 5; ++i)
		{
			if (bits & (1 << i))
			{
				text += text.empty() ? names[i] : std::wstring(L", ") + names[i];
			}
		}

		return text.empty() ? L"None" : text;
	}

	bool SetClipboardText(HWND owner, const std::wstring& text)
	{
		if (!OpenClipboard(owner))
		{
			return false;
		}

		bool copied = false;
		EmptyClipboard();

		const size_t bytes = (text.size() + 1) * sizeof(wchar_t);
		if (HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, bytes))
		{
			if (void* destination = GlobalLock(memory))
			{
				memcpy(destination, text.c_str(), bytes);
				GlobalUnlock(memory);

				// The clipboard owns the memory once this succeeds
				copied = SetClipboardData(CF_UNICODETEXT, memory) != NULL;
			}

			if (!copied)
			{
				GlobalFree(memory);
			}
		}

		CloseClipboard();
		return copied;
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

	// Brings a report list view to the rows given, changing only the cells that differ so it doesn't flicker
	void SetListRows(HWND list, const std::vector<std::vector<std::wstring>>& rows)
	{
		int count = ListView_GetItemCount(list);
		while (count > static_cast<int>(rows.size()))
		{
			ListView_DeleteItem(list, --count);
		}

		for (int i = 0; i < static_cast<int>(rows.size()); ++i)
		{
			const std::vector<std::wstring>& row = rows[i];
			if (i >= count)
			{
				LVITEMW item = {};
				item.mask = LVIF_TEXT;
				item.iItem = i;
				item.pszText = const_cast<wchar_t*>(row[0].c_str());
				ListView_InsertItem(list, &item);
			}

			for (int column = 0; column < static_cast<int>(row.size()); ++column)
			{
				wchar_t current[256] = {};
				ListView_GetItemText(list, i, column, current, 256);
				if (row[column] != current)
				{
					ListView_SetItemText(list, i, column, const_cast<wchar_t*>(row[column].c_str()));
				}
			}
		}
	}

	void AddColumns(HWND list, const std::initializer_list<const wchar_t*>& names)
	{
		int index = 0;
		for (const wchar_t* name : names)
		{
			LVCOLUMNW column = {};
			column.mask = LVCF_TEXT | LVCF_WIDTH;
			column.pszText = const_cast<wchar_t*>(name);
			column.cx = 80;
			ListView_InsertColumn(list, index++, &column);
		}
	}

	// A routine an interrupt runs, by its vector
	std::wstring InterruptRoutine(uint16_t vector)
	{
		switch (vector)
		{
			case 0x40: return L"VBlank interrupt";
			case 0x48: return L"STAT interrupt";
			case 0x50: return L"Timer interrupt";
			case 0x58: return L"Serial interrupt";
			case 0x60: return L"Joypad interrupt";
			default: return std::format(L"Interrupt {:04X}", vector);
		}
	}

	const wchar_t* KindText(BreakpointKind kind)
	{
		switch (kind)
		{
			case BreakpointKind::Execute: return L"Runs";
			case BreakpointKind::Read: return L"Reads";
			case BreakpointKind::Write: return L"Writes";
			default: return L"Reads or writes";
		}
	}

	std::wstring WithThousands(uint64_t value)
	{
		std::wstring digits = std::to_wstring(value);
		for (int i = static_cast<int>(digits.size()) - 3; i > 0; i -= 3)
		{
			digits.insert(static_cast<size_t>(i), L",");
		}

		return digits;
	}
}

DebuggerWindow::DebuggerWindow(Application* application) : m_Application(application)
{
}

DebuggerWindow::~DebuggerWindow()
{
	this->Destroy();
}

void DebuggerWindow::Create()
{
	if (IsOpen())
	{
		return;
	}

	// Use the system message font (Segoe UI 9pt on Windows 10/11)
	NONCLIENTMETRICS metrics = { sizeof(NONCLIENTMETRICS) };
	SystemParametersInfo(SPI_GETNONCLIENTMETRICS, sizeof(metrics), &metrics, 0);
	m_Font = CreateFontIndirect(&metrics.lfMessageFont);

	LOGFONT bold = metrics.lfMessageFont;
	bold.lfWeight = FW_SEMIBOLD;
	m_BoldFont = CreateFontIndirect(&bold);

	// Consolas for addresses and values, the same as the Memory window
	{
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

	INITCOMMONCONTROLSEX icex = { sizeof(INITCOMMONCONTROLSEX), ICC_STANDARD_CLASSES | ICC_BAR_CLASSES | ICC_LINK_CLASS | ICC_LISTVIEW_CLASSES };
	InitCommonControlsEx(&icex);

	this->WindowCreate(m_ClientWidth, m_ClientHeight);

	// A new window starts from nothing and reads the state on the first update
	m_Emulator = nullptr;
	m_Loaded = false;
	m_Running = false;
	m_HasState = false;
	m_StatusMessage.clear();
	m_TitleFilename.clear();

	this->CreateControls();
	this->Layout();
	this->Refresh();

	ShowWindow(m_Hwnd, SW_SHOWNORMAL);
}

void DebuggerWindow::Destroy()
{
	// WM_DESTROY clears m_Hwnd
	if (m_Hwnd != NULL)
	{
		DestroyWindow(m_Hwnd);
	}

	UnregisterClass(ClassName, GetModuleHandle(NULL));
	ReleaseResources();
}

void DebuggerWindow::ReleaseResources()
{
	for (HFONT* font : { &m_Font, &m_BoldFont, &m_MonoFont })
	{
		if (*font != NULL)
		{
			DeleteObject(*font);
			*font = NULL;
		}
	}

	for (std::wstring& text : m_RegisterText)
	{
		text.clear();
	}
}

void DebuggerWindow::Focus()
{
	if (IsIconic(m_Hwnd))
	{
		ShowWindow(m_Hwnd, SW_RESTORE);
	}

	SetForegroundWindow(m_Hwnd);
}

void DebuggerWindow::Update()
{
	if (!IsOpen())
	{
		return;
	}

	CgbEmulator* emulator = m_Application->GetEmulator();
	const bool loaded = emulator != nullptr && emulator->IsRunning();
	const bool running = loaded && emulator->IsDebugRunning();

	// Another game, the game closing, or it pausing or running again. Games are told apart by number,
	// as a new emulator can be made where the old one was.
	bool refresh = m_Application->GetGameNumber() != m_GameNumber || emulator != m_Emulator || loaded != m_Loaded || running != m_Running;

	// While paused the state only changes by hand, e.g. in the Memory window, so a few times a second is enough
	const ULONGLONG now = GetTickCount64();
	if (loaded && !running && now - m_LastRefresh >= 250)
	{
		refresh = true;
	}

	// While it runs, only the breakpoints' hit counts change
	if (running && !m_Breakpoints.empty() && now - m_LastRefresh >= 500)
	{
		refresh = true;
	}

	if (refresh)
	{
		Refresh();
	}
}

void DebuggerWindow::Refresh()
{
	CgbEmulator* emulator = m_Application->GetEmulator();
	const bool loaded = emulator != nullptr && emulator->IsRunning();
	const bool running = loaded && emulator->IsDebugRunning();

	// A new game starts with nothing to show until it pauses
	const uint64_t game = m_Application->GetGameNumber();
	if (game != m_GameNumber || emulator != m_Emulator || !loaded)
	{
		m_HasState = false;
	}

	m_GameNumber = game;

	const uint64_t last_sequence = m_HasState ? m_State.pause.sequence : 0;

	m_Emulator = emulator;
	m_Loaded = loaded;
	m_Running = running;
	m_LastRefresh = GetTickCount64();

	if (loaded && !running)
	{
		m_State = emulator->GetDebugState();
		m_HasState = true;

		// The words on the stack, up to the top of the address space
		m_StackBytes = emulator->PeekBus(m_State.sp, (std::min)(static_cast<size_t>(32), static_cast<size_t>(0x10000 - m_State.sp)));

		// A new pause replaces an old message about a value typed in
		if (m_State.pause.sequence != last_sequence)
		{
			m_StatusMessage.clear();
		}
	}

	// The listing follows PC on each pause and keeps what it showed while the game runs
	m_Breakpoints = loaded ? emulator->GetBreakpoints() : std::vector<Breakpoint>();
	m_Disassembly.SetState(loaded ? emulator : nullptr, m_HasState ? &m_State : nullptr, running, m_Breakpoints);
	EnableWindow(m_GoToEdit, loaded && m_HasState);
	UpdateLists();

	// Register fields: the value, unless it is being typed over
	const bool editable = loaded && !running && m_HasState;
	const uint16_t values[m_RegisterCount] = { m_State.af, m_State.bc, m_State.de, m_State.hl, m_State.sp, m_State.pc };
	for (int i = 0; i < m_RegisterCount; ++i)
	{
		const std::wstring text = m_HasState ? std::format(L"{:04X}", values[i]) : L"";
		if (GetFocus() != m_RegisterEdits[i] && m_RegisterText[i] != text)
		{
			m_RegisterText[i] = text;
			SetWindowTextW(m_RegisterEdits[i], text.c_str());
		}

		EnableWindow(m_RegisterEdits[i], editable);
	}

	for (int i = 0; i < m_FlagCount; ++i)
	{
		const bool set = m_HasState && (m_State.af & FlagBits[i]) != 0;
		if ((Button_GetCheck(m_FlagButtons[i]) == BST_CHECKED) != set)
		{
			Button_SetCheck(m_FlagButtons[i], set ? BST_CHECKED : BST_UNCHECKED);
		}

		EnableWindow(m_FlagButtons[i], editable);
	}

	EnableWindow(m_LinkMemory, loaded);
	EnableWindow(m_LinkProperties, loaded);

	UpdateTitle();
	UpdateCommandBar();
	UpdateStatus();

	// The panels are painted from the state
	RECT panels = { m_RegistersPanel.left, m_RegistersPanel.top, m_CartridgePanel.right, m_CartridgePanel.bottom };
	InvalidateRect(m_Hwnd, &panels, FALSE);
	InvalidateRect(m_Hwnd, &m_DisassemblyPanel, FALSE);
	InvalidateRect(m_Hwnd, &m_CallStackPanel, FALSE);
	InvalidateRect(m_Hwnd, &m_StackPanel, FALSE);
}

void DebuggerWindow::UpdateTitle()
{
	if (!m_Loaded)
	{
		if (!m_TitleFilename.empty() || GetWindowTextLength(m_Hwnd) == 0)
		{
			m_TitleFilename.clear();
			SetWindowText(m_Hwnd, L"Debugger");
		}

		return;
	}

	if (m_TitleFilename == m_Application->CurrentFilename)
	{
		return;
	}

	m_TitleFilename = m_Application->CurrentFilename;

	// The ROM file name without its extension, e.g. "Debugger - Tetris"
	const std::wstring rom_name = std::filesystem::path(m_TitleFilename).stem().wstring();
	const std::wstring title = rom_name.empty() ? L"Debugger" : L"Debugger - " + rom_name;
	SetWindowText(m_Hwnd, title.c_str());
}

bool DebuggerWindow::CanStep() const
{
	return m_Loaded && !m_Running;
}

void DebuggerWindow::ContinueOrPause()
{
	if (!m_Loaded)
	{
		return;
	}

	// Pausing also stops a step that is still running. Continuing runs the instruction at PC, breakpoint or not.
	if (m_Running)
	{
		m_Emulator->Pause(true);
	}
	else
	{
		m_Emulator->DebugContinue();
	}

	Refresh();
}

void DebuggerWindow::StepInto()
{
	if (CanStep())
	{
		m_Emulator->DebugStepInto();
		Refresh();
	}
}

void DebuggerWindow::StepOver()
{
	if (CanStep())
	{
		m_Emulator->DebugStepOver();
		Refresh();
	}
}

void DebuggerWindow::StepOut()
{
	if (CanStep())
	{
		m_Emulator->DebugStepOut();
		Refresh();
	}
}

void DebuggerWindow::StepFrame()
{
	if (CanStep())
	{
		m_Emulator->FrameAdvance();
		Refresh();
	}
}

void DebuggerWindow::RunToCursor()
{
	if (CanStep() && m_Disassembly.HasCursor())
	{
		m_Emulator->DebugRunTo(m_Disassembly.GetCursorAddress(), DisassemblyView::BreakpointBank(m_Emulator, m_Disassembly.GetCursorAddress()));
		Refresh();
	}
}

void DebuggerWindow::ToggleBreakpointAtCursor()
{
	if (!m_Loaded || !m_Disassembly.HasCursor())
	{
		return;
	}

	const uint16_t address = m_Disassembly.GetCursorAddress();
	const bool added = m_Emulator->ToggleBreakpoint(address, DisassemblyView::BreakpointBank(m_Emulator, address));
	SetStatusMessage(std::format(L"Breakpoint {} at {:04X}", added ? L"set" : L"removed", address));
	Refresh();
}

void DebuggerWindow::SetPcAtCursor()
{
	if (CanStep() && m_Disassembly.HasCursor())
	{
		m_Emulator->SetDebugRegister(CgbEmulator::DebugRegister::PC, m_Disassembly.GetCursorAddress());
		Refresh();
	}
}

void DebuggerWindow::ShowCursorInMemory()
{
	if (!m_Loaded || !m_Disassembly.HasCursor())
	{
		return;
	}

	// With the bank where the Memory window has banks for the address
	const uint16_t address = m_Disassembly.GetCursorAddress();
	const bool banked = (address >= 0x4000 && address < 0xC000) || (address >= 0xD000 && address < 0xE000);
	const std::wstring text = banked ? std::format(L"{:02X}:{:04X}", m_Emulator->GetBankAt(address), address) : std::format(L"{:04X}", address);

	m_Application->CreateMemoryWindow();
	m_Application->GetMainWindow()->ToggleMemoryWindowMenuItem(true);
	if (MemoryWindow* memory = m_Application->GetMemoryWindow())
	{
		memory->ShowAddress(text);
	}
}

void DebuggerWindow::CopyListing(bool address_only)
{
	if (!m_Disassembly.HasCursor())
	{
		return;
	}

	const std::wstring text = address_only ? std::format(L"{:04X}", m_Disassembly.GetCursorAddress()) : m_Disassembly.GetCursorText();
	if (!text.empty())
	{
		SetClipboardText(m_Hwnd, text);
	}
}

void DebuggerWindow::GoToAddress()
{
	if (!m_Loaded || !m_HasState)
	{
		return;
	}

	// An address, or a bank and address as the listing shows them. The listing shows what is mapped in now.
	std::wstring text = GetText(m_GoToEdit);
	std::wstring address_text = text;
	const size_t colon = text.find(L':');
	if (colon != std::wstring::npos)
	{
		address_text = text.substr(colon + 1);
	}

	uint16_t address = 0;
	if (!ParseHex16(address_text, &address))
	{
		SetStatusMessage(std::format(L"\"{}\" is not an address, e.g. 4A3C", text));
		return;
	}

	uint16_t bank = 0;
	if (colon != std::wstring::npos && ParseHex16(text.substr(0, colon), &bank) && bank != m_Emulator->GetBankAt(address))
	{
		SetStatusMessage(std::format(L"Bank {:02X} is not mapped in, showing bank {:02X}", bank, m_Emulator->GetBankAt(address)));
	}
	else
	{
		SetStatusMessage(L"");
	}

	m_Disassembly.GoTo(address);
	SetFocus(m_Disassembly.GetHwnd());
}

void DebuggerWindow::ShowDisassemblyMenu(POINT screen_point)
{
	const UINT has_cursor = m_Disassembly.HasCursor() ? MF_ENABLED : MF_GRAYED;
	const UINT can_step = CanStep() && m_Disassembly.HasCursor() ? MF_ENABLED : MF_GRAYED;
	const UINT has_state = m_Loaded && m_HasState ? MF_ENABLED : MF_GRAYED;

	HMENU menu = CreatePopupMenu();
	AppendMenuW(menu, MF_STRING | has_cursor, MenuToggleBreakpoint, L"Toggle breakpoint\tF9");
	AppendMenuW(menu, MF_STRING | can_step, MenuRunToCursor, L"Run to cursor\tCtrl+F10");
	AppendMenuW(menu, MF_STRING | can_step, MenuSetPc, L"Set PC here");
	AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
	AppendMenuW(menu, MF_STRING | has_state, MenuGoToAddress, L"Go to address\tCtrl+G");
	AppendMenuW(menu, MF_STRING | has_state, MenuGoToPc, L"Go to PC");
	AppendMenuW(menu, MF_STRING | has_cursor, MenuShowInMemory, L"Show in Memory");
	AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
	AppendMenuW(menu, MF_STRING | has_cursor, MenuCopy, L"Copy\tCtrl+C");
	AppendMenuW(menu, MF_STRING | has_cursor, MenuCopyAddress, L"Copy address");

	const int command = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_NONOTIFY, screen_point.x, screen_point.y, 0, m_Hwnd, nullptr);
	DestroyMenu(menu);

	switch (command)
	{
		case MenuToggleBreakpoint: ToggleBreakpointAtCursor(); break;
		case MenuRunToCursor: RunToCursor(); break;
		case MenuSetPc: SetPcAtCursor(); break;
		case MenuGoToAddress: SetFocus(m_GoToEdit); SendMessageW(m_GoToEdit, EM_SETSEL, 0, -1); break;
		case MenuGoToPc: m_Disassembly.GoToPc(); break;
		case MenuShowInMemory: ShowCursorInMemory(); break;
		case MenuCopy: CopyListing(false); break;
		case MenuCopyAddress: CopyListing(true); break;
	}
}

void DebuggerWindow::CreateLists()
{
	auto create_list = [this](int id, bool checkboxes)
	{
		HWND list = CreateWindowExW(0, WC_LISTVIEWW, L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS | LVS_NOSORTHEADER,
			0, 0, 0, 0, m_Hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), nullptr, nullptr);
		SendMessageW(list, WM_SETFONT, reinterpret_cast<WPARAM>(m_Font), TRUE);
		ListView_SetExtendedListViewStyle(list, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | (checkboxes ? LVS_EX_CHECKBOXES : 0));
		return list;
	};

	m_BreakpointList = create_list(m_ControlBreakpointListId, true);
	AddColumns(m_BreakpointList, { L"Where", L"Stops when it", L"Condition", L"Hits" });

	m_CallStackList = create_list(m_ControlCallStackId, false);
	AddColumns(m_CallStackList, { L"Routine", L"Called from", L"Returns to" });

	m_StackList = create_list(m_ControlStackId, false);
	AddColumns(m_StackList, { L"Address", L"Value", L"" });

	auto create_button = [this](const wchar_t* text, int id)
	{
		HWND button = CreateWindowW(WC_BUTTONW, text, WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
			0, 0, 0, 0, m_Hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), nullptr, nullptr);
		SendMessageW(button, WM_SETFONT, reinterpret_cast<WPARAM>(m_Font), TRUE);
		return button;
	};

	m_ButtonAddBreakpoint = create_button(L"Add", m_ControlAddBreakpointId);
	m_ButtonRemoveAll = create_button(L"Remove all", m_ControlRemoveAllId);
}

void DebuggerWindow::LayoutLists()
{
	auto place = [](HWND list, const RECT& panel)
	{
		MoveWindow(list, panel.left + 1, panel.top + 12 + 26, panel.right - panel.left - 2, (std::max)(0, static_cast<int>(panel.bottom - panel.top) - 12 - 26 - 5), TRUE);
	};

	place(m_BreakpointList, m_BreakpointsPanel);
	place(m_CallStackList, m_CallStackPanel);
	place(m_StackList, m_StackPanel);

	// Add and Remove all on the title row
	const int button_height = 24;
	const int remove_width = MeasureText(m_Font, L"Remove all") + 24;
	const int add_width = MeasureText(m_Font, L"Add") + 32;
	const int button_y = m_BreakpointsPanel.top + 8;
	MoveWindow(m_ButtonRemoveAll, m_BreakpointsPanel.right - 10 - remove_width, button_y, remove_width, button_height, TRUE);
	MoveWindow(m_ButtonAddBreakpoint, m_BreakpointsPanel.right - 10 - remove_width - 6 - add_width, button_y, add_width, button_height, TRUE);

	// Columns: the flexible one takes what the others leave
	auto set_columns = [](HWND list, std::initializer_list<int> widths, int flexible)
	{
		// Room for a vertical scroll bar, so a long list doesn't need a horizontal one too
		RECT client;
		GetClientRect(list, &client);
		if ((GetWindowLongPtr(list, GWL_STYLE) & WS_VSCROLL) == 0)
		{
			client.right -= GetSystemMetrics(SM_CXVSCROLL);
		}

		int fixed = 0;
		for (int width : widths)
		{
			fixed += width;
		}

		int index = 0;
		for (int width : widths)
		{
			ListView_SetColumnWidth(list, index, index == flexible ? (std::max)(60, static_cast<int>(client.right) - fixed) : width);
			++index;
		}
	};

	set_columns(m_BreakpointList, { 90, 105, 0, 50 }, 2);
	set_columns(m_CallStackList, { 0, 80, 80 }, 0);
	set_columns(m_StackList, { 56, 50, 0 }, 2);
}

void DebuggerWindow::UpdateLists()
{
	m_UpdatingLists = true;

	// Breakpoints, with their check boxes as their enabled state
	{
		std::vector<std::vector<std::wstring>> rows;
		for (const Breakpoint& breakpoint : m_Breakpoints)
		{
			std::wstring where = breakpoint.bank >= 0 ? std::format(L"{:02X}:", breakpoint.bank) : L"";
			where += breakpoint.start == breakpoint.end ? std::format(L"{:04X}", breakpoint.start) : std::format(L"{:04X}-{:04X}", breakpoint.start, breakpoint.end);

			std::wstring when = KindText(breakpoint.kind);
			if (breakpoint.action == BreakpointAction::Count)
			{
				when += L", counts";
			}

			rows.push_back({ where, when, Widen(breakpoint.condition), WithThousands(breakpoint.hits) });
		}

		SetListRows(m_BreakpointList, rows);
		for (int i = 0; i < static_cast<int>(m_Breakpoints.size()); ++i)
		{
			if ((ListView_GetCheckState(m_BreakpointList, i) != FALSE) != m_Breakpoints[i].enabled)
			{
				ListView_SetCheckState(m_BreakpointList, i, m_Breakpoints[i].enabled);
			}
		}
	}

	// Call stack, the routine it is in now first. Kept from the last pause while the game runs.
	{
		std::vector<std::vector<std::wstring>> rows;
		m_CallStackTargets.clear();
		if (m_Loaded && m_HasState)
		{
			for (auto frame = m_State.call_stack.rbegin(); frame != m_State.call_stack.rend(); ++frame)
			{
				const std::wstring routine = frame->interrupt ? InterruptRoutine(frame->target) : std::format(L"{:04X}", frame->target);
				rows.push_back({ routine, std::format(L"{:04X}", frame->call_address), std::format(L"{:04X}", frame->return_address) });
				m_CallStackTargets.push_back(frame->call_address);
			}
		}

		SetListRows(m_CallStackList, rows);
	}

	// Stack, a word a row from SP, marking the return addresses the call stack knows of
	{
		std::vector<std::vector<std::wstring>> rows;
		m_StackTargets.clear();
		if (m_Loaded && m_HasState)
		{
			for (size_t offset = 0; offset + 1 < m_StackBytes.size(); offset += 2)
			{
				const uint16_t address = static_cast<uint16_t>(m_State.sp + offset);
				const uint16_t value = static_cast<uint16_t>(m_StackBytes[offset] | (m_StackBytes[offset + 1] << 8));

				std::wstring note = offset == 0 ? L"SP" : L"";
				int target = -1;
				for (const CallFrame& frame : m_State.call_stack)
				{
					if (frame.stack_pointer == address)
					{
						note += note.empty() ? L"Return" : L", return";
						target = value;
					}
				}

				rows.push_back({ std::format(L"{:04X}", address), std::format(L"{:04X}", value), note });
				m_StackTargets.push_back(target);
			}
		}

		SetListRows(m_StackList, rows);
	}

	EnableWindow(m_ButtonAddBreakpoint, m_Loaded);
	EnableWindow(m_ButtonRemoveAll, m_Loaded && !m_Breakpoints.empty());

	m_UpdatingLists = false;
}

int DebuggerWindow::SelectedBreakpoint() const
{
	const int index = ListView_GetNextItem(m_BreakpointList, -1, LVNI_SELECTED);
	return index >= 0 && index < static_cast<int>(m_Breakpoints.size()) ? index : -1;
}

void DebuggerWindow::AddBreakpoint()
{
	if (!m_Loaded)
	{
		return;
	}

	// Starts at the line the cursor is on
	Breakpoint breakpoint;
	breakpoint.kind = BreakpointKind::Execute;
	if (m_Disassembly.HasCursor())
	{
		breakpoint.start = m_Disassembly.GetCursorAddress();
		breakpoint.end = breakpoint.start;
		breakpoint.bank = DisassemblyView::BreakpointBank(m_Emulator, breakpoint.start);
	}

	m_BreakpointDialog.Show(m_Hwnd, breakpoint, false, [this](const Breakpoint& added, std::wstring* error)
	{
		if (!m_Loaded)
		{
			*error = L"No game loaded";
			return false;
		}

		std::string message;
		if (m_Emulator->AddBreakpoint(added, &message) == 0)
		{
			*error = Widen(message);
			return false;
		}

		SetStatusMessage(L"Breakpoint added");
		Refresh();
		return true;
	});
}

void DebuggerWindow::EditBreakpoint(int index)
{
	if (!m_Loaded || index < 0 || index >= static_cast<int>(m_Breakpoints.size()))
	{
		return;
	}

	m_BreakpointDialog.Show(m_Hwnd, m_Breakpoints[index], true, [this](const Breakpoint& edited, std::wstring* error)
	{
		if (!m_Loaded)
		{
			*error = L"No game loaded";
			return false;
		}

		std::string message;
		if (!m_Emulator->UpdateBreakpoint(edited, &message))
		{
			*error = message.empty() ? L"The breakpoint has gone" : Widen(message);
			return false;
		}

		SetStatusMessage(L"Breakpoint saved");
		Refresh();
		return true;
	});
}

void DebuggerWindow::RemoveBreakpoint(int index)
{
	if (!m_Loaded || index < 0 || index >= static_cast<int>(m_Breakpoints.size()))
	{
		return;
	}

	m_Emulator->RemoveBreakpoint(m_Breakpoints[index].id);
	SetStatusMessage(L"Breakpoint removed");
	Refresh();

	// The next one along stays selected, so Delete can be pressed again
	const int count = ListView_GetItemCount(m_BreakpointList);
	if (count > 0)
	{
		const int next = (std::min)(index, count - 1);
		ListView_SetItemState(m_BreakpointList, next, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
	}
}

void DebuggerWindow::RemoveAllBreakpoints()
{
	if (!m_Loaded || m_Breakpoints.empty())
	{
		return;
	}

	if (m_Breakpoints.size() > 1)
	{
		const std::wstring question = std::format(L"Remove all {} breakpoints?", m_Breakpoints.size());
		if (MessageBoxW(m_Hwnd, question.c_str(), L"Debugger", MB_YESNO | MB_ICONQUESTION) != IDYES)
		{
			return;
		}
	}

	m_Emulator->ClearBreakpoints();
	SetStatusMessage(L"Breakpoints removed");
	Refresh();
}

void DebuggerWindow::SetBreakpointEnabled(int index, bool enabled)
{
	if (!m_Loaded || index < 0 || index >= static_cast<int>(m_Breakpoints.size()) || m_Breakpoints[index].enabled == enabled)
	{
		return;
	}

	Breakpoint breakpoint = m_Breakpoints[index];
	breakpoint.enabled = enabled;
	m_Emulator->UpdateBreakpoint(breakpoint);
	Refresh();
}

void DebuggerWindow::ShowBreakpointMenu(POINT screen_point)
{
	const int index = SelectedBreakpoint();
	if (index < 0)
	{
		return;
	}

	// From the keyboard, at the selected row
	if (screen_point.x == -1 && screen_point.y == -1)
	{
		RECT row = {};
		ListView_GetItemRect(m_BreakpointList, index, &row, LVIR_LABEL);
		screen_point = { row.left + 8, row.bottom };
		ClientToScreen(m_BreakpointList, &screen_point);
	}

	enum { Edit = 1, GoToCode, Remove };

	const Breakpoint& breakpoint = m_Breakpoints[index];
	HMENU menu = CreatePopupMenu();
	AppendMenuW(menu, MF_STRING, Edit, L"Edit");
	AppendMenuW(menu, MF_STRING | (breakpoint.kind == BreakpointKind::Execute && m_HasState ? MF_ENABLED : MF_GRAYED), GoToCode, L"Go to code");
	AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
	AppendMenuW(menu, MF_STRING, Remove, L"Remove\tDel");

	const int command = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_NONOTIFY, screen_point.x, screen_point.y, 0, m_Hwnd, nullptr);
	DestroyMenu(menu);

	switch (command)
	{
		case Edit: EditBreakpoint(index); break;
		case GoToCode: m_Disassembly.GoTo(breakpoint.start); SetFocus(m_Disassembly.GetHwnd()); break;
		case Remove: RemoveBreakpoint(index); break;
	}
}

void DebuggerWindow::CommitRegister(int index)
{
	if (!CanStep() || !m_HasState)
	{
		return;
	}

	const std::wstring text = GetText(m_RegisterEdits[index]);
	uint16_t value = 0;
	if (!ParseHex16(text, &value))
	{
		SetStatusMessage(std::format(L"\"{}\" is not a hex value, e.g. C040", text));

		// Put the value back
		m_RegisterText[index].clear();
		Refresh();
		return;
	}

	m_Emulator->SetDebugRegister(static_cast<CgbEmulator::DebugRegister>(index), value);
	SetStatusMessage(L"");
	Refresh();
}

void DebuggerWindow::CommitFlags()
{
	if (!CanStep() || !m_HasState)
	{
		return;
	}

	uint8_t flags = 0;
	for (int i = 0; i < m_FlagCount; ++i)
	{
		if (Button_GetCheck(m_FlagButtons[i]) == BST_CHECKED)
		{
			flags |= FlagBits[i];
		}
	}

	m_Emulator->SetDebugRegister(CgbEmulator::DebugRegister::AF, static_cast<uint16_t>((m_State.af & 0xFF00) | flags));
	Refresh();
}

void DebuggerWindow::SetStatusMessage(const std::wstring& message)
{
	m_StatusMessage = message;
	UpdateStatus();
}

std::wstring DebuggerWindow::PauseText() const
{
	if (!m_Loaded)
	{
		return L"No game loaded";
	}

	if (m_Running)
	{
		return L"Running";
	}

	if (!m_HasState)
	{
		return L"Paused";
	}

	const PauseInfo& pause = m_State.pause;
	switch (pause.reason)
	{
		case PauseReason::Breakpoint:
			if (pause.kind == BreakpointKind::Execute)
			{
				return std::format(L"Paused at breakpoint {:04X}", pause.address);
			}

			return pause.kind == BreakpointKind::Write
				? std::format(L"Paused at breakpoint: wrote {:02X} to {:04X}", pause.value, pause.address)
				: std::format(L"Paused at breakpoint: read {:02X} from {:04X}", pause.value, pause.address);

		case PauseReason::Step:
			return std::format(L"Paused at {:04X}", pause.address);

		default:
			return L"Paused";
	}
}

void DebuggerWindow::UpdateStatus()
{
	// Only set when changed, as this is called often
	auto set_part = [this](int part, const std::wstring& text)
	{
		wchar_t current[256] = {};
		if (LOWORD(SendMessageW(m_StatusBar, SB_GETTEXTLENGTHW, part, 0)) < 256)
		{
			SendMessageW(m_StatusBar, SB_GETTEXTW, part, reinterpret_cast<LPARAM>(current));
		}

		if (text != current)
		{
			SendMessageW(m_StatusBar, SB_SETTEXTW, part, reinterpret_cast<LPARAM>(text.c_str()));
		}
	};

	set_part(0, m_StatusMessage.empty() ? PauseText() : m_StatusMessage);
	set_part(1, m_Loaded && m_HasState ? std::format(L"Frame {}", WithThousands(m_State.frame)) : L"");
}

bool DebuggerWindow::HandleDialogMessage(MSG* msg)
{
	if (m_Hwnd == NULL)
	{
		return false;
	}

	if (m_BreakpointDialog.HandleDialogMessage(msg))
	{
		return true;
	}

	// The debugger's keys work anywhere in the window. F10 comes as a system key.
	if ((msg->message == WM_KEYDOWN || msg->message == WM_SYSKEYDOWN) && (msg->hwnd == m_Hwnd || IsChild(m_Hwnd, msg->hwnd)))
	{
		const bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
		const bool control = (GetKeyState(VK_CONTROL) & 0x8000) != 0;

		switch (msg->wParam)
		{
			case VK_F5:
				ContinueOrPause();
				return true;

			case VK_F9:
				ToggleBreakpointAtCursor();
				return true;

			case VK_F10:
				control ? RunToCursor() : StepOver();
				return true;

			case 'G':
				if (control)
				{
					SetFocus(m_GoToEdit);
					SendMessageW(m_GoToEdit, EM_SETSEL, 0, -1);
					return true;
				}

				break;

			case 'C':
				// Only in the listing, so the edits keep their own Ctrl+C
				if (control && msg->hwnd == m_Disassembly.GetHwnd())
				{
					CopyListing(false);
					return true;
				}

				break;

			case VK_F11:
				shift ? StepOut() : StepInto();
				return true;
		}
	}

	return IsDialogMessage(m_Hwnd, msg);
}

void DebuggerWindow::WindowCreate(int width, int height)
{
	HINSTANCE hInstance = GetModuleHandle(NULL);

	WNDCLASS wc = {};
	wc.style = CS_VREDRAW | CS_HREDRAW;
	wc.lpfnWndProc = DebuggerWndProc;
	wc.hInstance = hInstance;
	wc.hIcon = LoadIcon(hInstance, MAKEINTRESOURCE(IDI_ICON1));
	wc.hCursor = LoadCursor(0, IDC_ARROW);
	wc.lpszClassName = ClassName;
	RegisterClass(&wc);

	const DWORD exStyle = WS_EX_CONTROLPARENT;
	const DWORD dwStyle = WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN;

	RECT window_rect = { 0, 0, width, height };
	AdjustWindowRectEx(&window_rect, dwStyle, FALSE, exStyle);
	int window_width = window_rect.right - window_rect.left;
	int window_height = window_rect.bottom - window_rect.top;

	// Centre over the main window, shrunk to fit and kept inside the monitor's work area
	HWND owner = m_Application->GetMainWindow()->GetFrameHwnd();

	RECT owner_rect;
	GetWindowRect(owner, &owner_rect);

	int x = owner_rect.left + ((owner_rect.right - owner_rect.left) - window_width) / 2;
	int y = owner_rect.top + ((owner_rect.bottom - owner_rect.top) - window_height) / 2;

	MONITORINFO monitor = { sizeof(MONITORINFO) };
	if (GetMonitorInfo(MonitorFromWindow(owner, MONITOR_DEFAULTTONEAREST), &monitor))
	{
		const RECT& work = monitor.rcWork;
		if (window_width > work.right - work.left) window_width = work.right - work.left;
		if (window_height > work.bottom - work.top) window_height = work.bottom - work.top;
		if (x + window_width > work.right) x = work.right - window_width;
		if (y + window_height > work.bottom) y = work.bottom - window_height;
		if (x < work.left) x = work.left;
		if (y < work.top) y = work.top;
	}

	m_Hwnd = CreateWindowEx(exStyle, ClassName, L"Debugger", dwStyle, x, y, window_width, window_height, owner, NULL, hInstance, this);
	if (m_Hwnd == NULL)
	{
		throw std::exception("CreateWindow Failed");
	}
}

void DebuggerWindow::CreateControls()
{
	m_StatusBar = CreateWindowExW(0, STATUSCLASSNAME, L"", WS_CHILD | WS_VISIBLE | SBARS_SIZEGRIP,
		0, 0, 0, 0, m_Hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(m_ControlStatusBarId)), nullptr, nullptr);
	SendMessageW(m_StatusBar, WM_SETFONT, reinterpret_cast<WPARAM>(m_Font), TRUE);

	CreateCommandBar();

	auto create = [this](const wchar_t* type, const wchar_t* text, DWORD style, int id, HFONT font)
	{
		HWND control = CreateWindowW(type, text, WS_CHILD | WS_VISIBLE | style, 0, 0, 0, 0, m_Hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), nullptr, nullptr);
		SendMessageW(control, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
		return control;
	};

	// Register fields: borderless edits in fields painted by the window, as in the Memory window
	for (int i = 0; i < m_RegisterCount; ++i)
	{
		m_RegisterEdits[i] = create(WC_EDITW, L"", WS_TABSTOP | ES_AUTOHSCROLL | ES_UPPERCASE, m_ControlRegisterId + i, m_MonoFont);
		SendMessageW(m_RegisterEdits[i], EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, 0);
		SendMessageW(m_RegisterEdits[i], EM_LIMITTEXT, 6, 0);
	}

	// Flags as push-like check boxes, so they read as toggles
	for (int i = 0; i < m_FlagCount; ++i)
	{
		m_FlagButtons[i] = create(WC_BUTTONW, FlagNames[i], WS_TABSTOP | BS_AUTOCHECKBOX | BS_PUSHLIKE, m_ControlFlagId + i, m_MonoFont);

		TTTOOLINFOW tool = { sizeof(TTTOOLINFOW) };
		tool.uFlags = TTF_IDISHWND | TTF_SUBCLASS;
		tool.hwnd = m_Hwnd;
		tool.uId = reinterpret_cast<UINT_PTR>(m_FlagButtons[i]);
		tool.lpszText = const_cast<wchar_t*>(FlagTitles[i]);
		SendMessageW(m_Tooltip, TTM_ADDTOOLW, 0, reinterpret_cast<LPARAM>(&tool));
	}

	m_Disassembly.Create(m_Hwnd, m_ControlDisassemblyId, m_MonoFont);
	CreateLists();

	// Go to: a borderless edit in a painted field, as the register fields
	m_GoToEdit = create(WC_EDITW, L"", WS_TABSTOP | ES_AUTOHSCROLL, m_ControlGoToId, m_MonoFont);
	SendMessageW(m_GoToEdit, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, 0);
	SendMessageW(m_GoToEdit, EM_LIMITTEXT, 10, 0);
	SendMessageW(m_GoToEdit, EM_SETCUEBANNER, FALSE, reinterpret_cast<LPARAM>(L"Address, e.g. 4A3C"));

	m_LinkMemory = create(WC_LINK, L"<a>Open Memory</a>", WS_TABSTOP | LWS_TRANSPARENT, m_ControlLinkMemoryId, m_Font);
	m_LinkProperties = create(WC_LINK, L"<a>Game properties</a>", WS_TABSTOP | LWS_TRANSPARENT, m_ControlLinkPropertiesId, m_Font);
}

void DebuggerWindow::CreateCommandBar()
{
	m_Tooltip = CreateWindowExW(WS_EX_TOPMOST, TOOLTIPS_CLASSW, nullptr, WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX,
		CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, m_Hwnd, nullptr, nullptr, nullptr);

	for (int i = 0; i < m_CommandCount; ++i)
	{
		m_CommandButtons[i] = CreateWindowW(WC_BUTTONW, CommandLabels[i], WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
			0, 0, 0, 0, m_Hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(m_ControlCommandId + i)), nullptr, nullptr);
		SendMessageW(m_CommandButtons[i], WM_SETFONT, reinterpret_cast<WPARAM>(m_Font), TRUE);

		TTTOOLINFOW tool = { sizeof(TTTOOLINFOW) };
		tool.uFlags = TTF_IDISHWND | TTF_SUBCLASS;
		tool.hwnd = m_Hwnd;
		tool.uId = reinterpret_cast<UINT_PTR>(m_CommandButtons[i]);
		tool.lpszText = const_cast<wchar_t*>(CommandTips[i]);
		SendMessageW(m_Tooltip, TTM_ADDTOOLW, 0, reinterpret_cast<LPARAM>(&tool));
	}
}

void DebuggerWindow::LayoutCommandBar()
{
	const int button_height = 30;
	const int button_y = (m_CommandBarHeight - button_height) / 2;

	// Continue is as wide as Pause, its other label
	int x = 12;
	for (int i = 0; i < m_CommandCount; ++i)
	{
		int width = MeasureText(m_Font, CommandLabels[i]) + 28;
		if (i == static_cast<int>(Command::Continue))
		{
			width = (std::max)(width, MeasureText(m_Font, L"Pause") + 28);
			width = (std::max)(width, 96);
		}

		MoveWindow(m_CommandButtons[i], x, button_y, width, button_height, TRUE);
		x += width + (i == static_cast<int>(Command::Continue) || i == static_cast<int>(Command::StepOut) ? 16 : 6);
	}

	// Go to field against the right edge, with "Go to" painted before it
	RECT client;
	GetClientRect(m_Hwnd, &client);

	const int field_width = 150;
	const int field_height = 28;
	const int field_x = (std::max)(x + 60, static_cast<int>(client.right) - 12 - field_width);
	const int field_y = (m_CommandBarHeight - field_height) / 2;
	const int text_height = FontHeight(m_MonoFont);
	m_GoToField = { field_x, field_y, field_x + field_width, field_y + field_height };
	MoveWindow(m_GoToEdit, field_x + 8, field_y + (field_height - text_height) / 2, field_width - 16, text_height, TRUE);
}

void DebuggerWindow::UpdateCommandBar()
{
	HWND continue_button = m_CommandButtons[static_cast<int>(Command::Continue)];
	const wchar_t* label = m_Running ? L"Pause" : L"Continue";
	if (GetText(continue_button) != label)
	{
		SetWindowTextW(continue_button, label);
	}

	EnableWindow(continue_button, m_Loaded);
	for (int i = 1; i < m_CommandCount; ++i)
	{
		const bool needs_cursor = i == static_cast<int>(Command::RunToCursor);
		EnableWindow(m_CommandButtons[i], CanStep() && (!needs_cursor || m_Disassembly.HasCursor()));
	}
}

void DebuggerWindow::LayoutPanels()
{
	RECT client;
	GetClientRect(m_Hwnd, &client);

	const int left = (std::max)(m_Margin, static_cast<int>(client.right) - m_Margin - m_SideWidth);
	const int right = left + m_SideWidth;
	int top = m_CommandBarHeight + 1 + m_Margin;

	auto place = [&](RECT* panel, int height)
	{
		*panel = { left, top, right, top + height };
		top += height + m_Margin;
	};

	// Title, 3 rows of register fields, the flags and a hint
	place(&m_RegistersPanel, 12 + 28 + 3 * 32 + 2 + 28 + 8 + 16 + 12);
	place(&m_InterruptsPanel, 12 + 26 + 4 * 21 + 8);
	place(&m_VideoPanel, 12 + 26 + 4 * 21 + 8);
	place(&m_CartridgePanel, 12 + 26 + 4 * 21 + 6 + 20 + 10);

	// Register fields: two to a row, a 28px name then the field
	const int x0 = m_RegistersPanel.left + 12;
	const int y0 = m_RegistersPanel.top + 12 + 28;
	const int field_width = 96;
	const int field_height = 26;
	const int text_height = FontHeight(m_MonoFont);
	for (int i = 0; i < m_RegisterCount; ++i)
	{
		const int x = x0 + (i % 2) * 140 + 28;
		const int y = y0 + (i / 2) * 32;
		m_RegisterFields[i] = { x, y, x + field_width, y + field_height };
		MoveWindow(m_RegisterEdits[i], x + 8, y + (field_height - text_height) / 2, field_width - 16, text_height, TRUE);
	}

	const int flags_y = y0 + 3 * 32 + 2;
	for (int i = 0; i < m_FlagCount; ++i)
	{
		MoveWindow(m_FlagButtons[i], x0 + i * 42, flags_y, 36, 28, TRUE);
	}

	// Code listing fills the left, under a title
	RECT status;
	GetWindowRect(m_StatusBar, &status);
	const int bottom = static_cast<int>(client.bottom) - (status.bottom - status.top) - m_Margin;
	const int listing_top = m_CommandBarHeight + 1 + m_Margin;
	const int lists_top = (std::max)(bottom - m_BottomHeight, listing_top + 120);
	m_DisassemblyPanel = { m_Margin, listing_top, left - m_Margin, lists_top - m_Margin };

	// Breakpoints take what the call stack and stack leave
	const int stack_width = 200;
	const int call_stack_width = 290;
	m_StackPanel = { left - m_Margin - stack_width, lists_top, left - m_Margin, (std::max)(bottom, lists_top + 60) };
	m_CallStackPanel = { m_StackPanel.left - m_Margin - call_stack_width, lists_top, m_StackPanel.left - m_Margin, m_StackPanel.bottom };
	m_BreakpointsPanel = { m_Margin, lists_top, m_CallStackPanel.left - m_Margin, m_StackPanel.bottom };
	LayoutLists();
	MoveWindow(m_Disassembly.GetHwnd(), m_DisassemblyPanel.left + 1, m_DisassemblyPanel.top + 12 + 26,
		m_DisassemblyPanel.right - m_DisassemblyPanel.left - 2, m_DisassemblyPanel.bottom - m_DisassemblyPanel.top - 12 - 26 - 5, TRUE);

	const int link_y = m_CartridgePanel.bottom - 10 - 20;
	const int memory_width = MeasureText(m_Font, L"Open Memory") + 4;
	MoveWindow(m_LinkMemory, m_CartridgePanel.left + 12, link_y, memory_width, 20, TRUE);
	MoveWindow(m_LinkProperties, m_CartridgePanel.left + 12 + memory_width + 16, link_y, MeasureText(m_Font, L"Game properties") + 4, 20, TRUE);
}

void DebuggerWindow::Layout()
{
	// Status bar sizes itself to the bottom of the window
	SendMessageW(m_StatusBar, WM_SIZE, 0, 0);

	RECT client;
	GetClientRect(m_Hwnd, &client);

	int parts[] = { (std::max)(0, static_cast<int>(client.right) - 200), -1 };
	SendMessageW(m_StatusBar, SB_SETPARTS, 2, reinterpret_cast<LPARAM>(parts));

	LayoutCommandBar();
	LayoutPanels();

	InvalidateRect(m_Hwnd, NULL, FALSE);
}

void DebuggerWindow::PaintField(HDC hdc, const RECT& field, HWND edit)
{
	const int saved = SaveDC(hdc);
	SelectObject(hdc, GetStockObject(DC_BRUSH));
	SelectObject(hdc, GetStockObject(DC_PEN));

	const bool enabled = IsWindowEnabled(edit) != FALSE;
	const bool current = edit == m_RegisterEdits[m_RegisterCount - 1] && enabled;
	SetDCBrushColor(hdc, !enabled ? BodyColour : (current ? CurrentColour : PanelColour));
	SetDCPenColor(hdc, GetFocus() == edit ? FieldFocusColour : FieldBorderColour);
	RoundRect(hdc, field.left, field.top, field.right, field.bottom, 8, 8);
	RestoreDC(hdc, saved);
}

int DebuggerWindow::FieldAt(POINT point) const
{
	for (int i = 0; i < m_RegisterCount; ++i)
	{
		if (PtInRect(&m_RegisterFields[i], point))
		{
			return i;
		}
	}

	return -1;
}

void DebuggerWindow::PaintPanel(HDC hdc, const RECT& panel, const wchar_t* title, const std::wstring& note)
{
	const int saved = SaveDC(hdc);
	SelectObject(hdc, GetStockObject(DC_BRUSH));
	SelectObject(hdc, GetStockObject(DC_PEN));
	SetDCBrushColor(hdc, PanelColour);
	SetDCPenColor(hdc, PanelBorderColour);
	RoundRect(hdc, panel.left, panel.top, panel.right, panel.bottom, 8, 8);

	SetBkMode(hdc, TRANSPARENT);
	SelectObject(hdc, m_BoldFont);
	SetTextColor(hdc, TextColour);
	RECT title_rect = { panel.left + 12, panel.top + 12, panel.right - 12, panel.top + 32 };
	DrawTextW(hdc, title, -1, &title_rect, DT_LEFT | DT_TOP | DT_SINGLELINE | DT_NOPREFIX);

	if (!note.empty())
	{
		SelectObject(hdc, m_Font);
		SetTextColor(hdc, LabelColour);
		DrawTextW(hdc, note.c_str(), -1, &title_rect, DT_RIGHT | DT_TOP | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
	}

	RestoreDC(hdc, saved);
}

void DebuggerWindow::PaintRows(HDC hdc, const RECT& panel, const std::wstring* labels, const std::wstring* values, int count)
{
	const int saved = SaveDC(hdc);
	SetBkMode(hdc, TRANSPARENT);
	SelectObject(hdc, m_Font);

	int y = panel.top + 12 + 26;
	for (int i = 0; i < count; ++i)
	{
		RECT label = { panel.left + 12, y, panel.left + 12 + 100, y + 21 };
		SetTextColor(hdc, LabelColour);
		DrawTextW(hdc, labels[i].c_str(), -1, &label, DT_LEFT | DT_TOP | DT_SINGLELINE | DT_NOPREFIX);

		RECT value = { label.right, y, panel.right - 12, y + 21 };
		SetTextColor(hdc, m_Running ? DimColour : TextColour);
		DrawTextW(hdc, values[i].c_str(), -1, &value, DT_LEFT | DT_TOP | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);

		y += 21;
	}

	RestoreDC(hdc, saved);
}

void DebuggerWindow::PaintPanels(HDC hdc)
{
	const bool show = m_Loaded && m_HasState;
	const DebugState& state = m_State;

	// Registers, with the register names beside their fields
	PaintPanel(hdc, m_RegistersPanel, L"Registers", !m_Loaded ? L"" : (m_Running ? (m_HasState ? L"From the last pause" : L"Running") : L"Paused"));
	{
		const int saved = SaveDC(hdc);
		SetBkMode(hdc, TRANSPARENT);
		SelectObject(hdc, m_BoldFont);
		SetTextColor(hdc, LabelColour);
		for (int i = 0; i < m_RegisterCount; ++i)
		{
			RECT name = { m_RegisterFields[i].left - 28, m_RegisterFields[i].top, m_RegisterFields[i].left - 4, m_RegisterFields[i].bottom };
			DrawTextW(hdc, RegisterNames[i], -1, &name, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
			PaintField(hdc, m_RegisterFields[i], m_RegisterEdits[i]);
		}

		SelectObject(hdc, m_Font);
		RECT hint = { m_RegistersPanel.left + 12, m_RegistersPanel.bottom - 12 - 16, m_RegistersPanel.right - 12, m_RegistersPanel.bottom - 12 };
		DrawTextW(hdc, L"Type over a value and press Enter to change it", -1, &hint, DT_LEFT | DT_TOP | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
		RestoreDC(hdc, saved);
	}

	// Interrupts
	{
		PaintPanel(hdc, m_InterruptsPanel, L"Interrupts", L"");
		const std::wstring labels[] = { L"IME", L"IE (FFFF)", L"IF (FF0F)", L"HALT" };
		const std::wstring values[] =
		{
			show ? (state.ime ? L"On" : L"Off") : L"",
			show ? std::format(L"{:02X}  {}", state.interrupt_enable, InterruptNames(state.interrupt_enable)) : L"",
			show ? std::format(L"{:02X}  {}", state.interrupt_flags, InterruptNames(state.interrupt_flags)) : L"",
			show ? (state.halted ? L"Yes" : L"No") : L"",
		};

		PaintRows(hdc, m_InterruptsPanel, labels, values, 4);
	}

	// Video
	{
		PaintPanel(hdc, m_VideoPanel, L"Video", L"");
		const wchar_t* modes[] = { L"0, HBlank", L"1, VBlank", L"2, OAM scan", L"3, Drawing" };
		const bool lcd_on = (state.lcdc & 0x80) != 0;
		const std::wstring labels[] = { L"LY (FF44)", L"Mode", L"LCDC (FF40)", L"Dot" };
		const std::wstring values[] =
		{
			show ? std::format(L"{:02X}  line {}", state.ly, state.ly) : L"",
			show ? (lcd_on ? modes[state.stat & 3] : L"LCD off") : L"",
			show ? std::format(L"{:02X}  LCD {}", state.lcdc, lcd_on ? L"on" : L"off") : L"",
			show ? std::format(L"{} of 70,224", WithThousands(state.ly * 456ull + state.dot)) : L"",
		};

		PaintRows(hdc, m_VideoPanel, labels, values, 4);
	}

	// Cartridge
	{
		BaseCartridge* cartridge = m_Loaded ? m_Emulator->GetCartridge() : nullptr;
		const bool has_cartridge = show && cartridge != nullptr;
		const CartridgeDataV2* data = has_cartridge ? &cartridge->GetCartridgeData() : nullptr;

		std::wstring type;
		if (data != nullptr)
		{
			const std::string& name = CartridgeTypeToString(data->cartridge_type);
			type.assign(name.begin(), name.end());
		}

		PaintPanel(hdc, m_CartridgePanel, L"Cartridge", type);

		const MapperState& mapper = state.mapper;
		const size_t rom_banks = data != nullptr ? data->data.size() / 0x4000 : 0;
		const size_t ram_banks = has_cartridge ? cartridge->GetExternalRam().size() / 0x2000 : 0;

		std::wstring rom_bank;
		if (has_cartridge)
		{
			rom_bank = std::format(L"{:02X}  of {} banks", mapper.rom_bank, rom_banks);
			if (mapper.rom_bank0 != 0)
			{
				rom_bank += std::format(L", {:02X} at 0000", mapper.rom_bank0);
			}
		}

		const std::wstring labels[] = { L"ROM bank", L"RAM bank", L"RAM enabled", L"Banking mode" };
		const std::wstring values[] =
		{
			rom_bank,
			!has_cartridge ? L"" : (ram_banks == 0 && mapper.ram_bank == 0 ? L"No RAM" : std::format(L"{:02X}  of {} banks", mapper.ram_bank, ram_banks)),
			!has_cartridge ? L"" : (mapper.ram_enabled ? L"Yes" : L"No"),
			!has_cartridge ? L"" : (mapper.banking_mode < 0 ? L"None" : (mapper.banking_mode == 0 ? L"0, ROM" : L"1, RAM")),
		};

		PaintRows(hdc, m_CartridgePanel, labels, values, 4);
	}
}

void DebuggerWindow::Paint(HDC hdc)
{
	RECT client;
	GetClientRect(m_Hwnd, &client);
	if (client.right <= 0 || client.bottom <= 0)
	{
		return;
	}

	// Drawn off screen then copied, so updates don't flicker
	HDC back = CreateCompatibleDC(hdc);
	HBITMAP bitmap = CreateCompatibleBitmap(hdc, client.right, client.bottom);
	HGDIOBJ previous = SelectObject(back, bitmap);

	HBRUSH dc_brush = reinterpret_cast<HBRUSH>(GetStockObject(DC_BRUSH));

	SetDCBrushColor(back, BodyColour);
	FillRect(back, &client, dc_brush);

	// Grey command bar and its divider, as in the Memory window
	RECT command_bar = client;
	command_bar.bottom = m_CommandBarHeight;
	FillRect(back, &command_bar, GetSysColorBrush(COLOR_BTNFACE));

	RECT divider = client;
	divider.top = m_CommandBarHeight;
	divider.bottom = divider.top + 1;
	SetDCBrushColor(back, DividerColour);
	FillRect(back, &divider, dc_brush);

	// "Go to" before its field
	{
		SetBkMode(back, TRANSPARENT);
		HGDIOBJ previous_font = SelectObject(back, m_Font);
		SetTextColor(back, TextColour);
		RECT label = { m_GoToField.left - 60, m_GoToField.top, m_GoToField.left - 8, m_GoToField.bottom };
		DrawTextW(back, L"Go to", -1, &label, DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
		SelectObject(back, previous_font);
		PaintField(back, m_GoToField, m_GoToEdit);
	}

	PaintPanel(back, m_DisassemblyPanel, L"Disassembly", m_Running ? (m_HasState ? L"Running, showing the last pause" : L"Running") : L"");
	PaintPanel(back, m_BreakpointsPanel, L"Breakpoints", L"");
	PaintPanel(back, m_CallStackPanel, L"Call stack", m_HasState && !m_State.call_stack.empty() ? std::format(L"{} deep", m_State.call_stack.size()) : L"");
	PaintPanel(back, m_StackPanel, L"Stack", m_HasState ? std::format(L"SP {:04X}", m_State.sp) : L"");
	PaintPanels(back);

	BitBlt(hdc, 0, 0, client.right, client.bottom, back, 0, 0, SRCCOPY);

	SelectObject(back, previous);
	DeleteObject(bitmap);
	DeleteDC(back);
}

LRESULT DebuggerWindow::HandleMessage(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
	switch (msg)
	{
		case WM_CLOSE:
			DestroyWindow(hwnd);
			return 0;

		case WM_DESTROY:
			m_Hwnd = NULL;

			if (m_Application->GetMainWindow() != nullptr)
			{
				m_Application->GetMainWindow()->ToggleDebuggerWindowMenuItem(false);
			}

			return 0;

		case WM_NCDESTROY:
			// The controls are gone, so their fonts can go too
			ReleaseResources();
			return DefWindowProc(hwnd, msg, wParam, lParam);

		case WM_SIZE:
			if (wParam != SIZE_MINIMIZED)
			{
				Layout();
			}

			return 0;

		case WM_GETMINMAXINFO:
		{
			MINMAXINFO* info = reinterpret_cast<MINMAXINFO*>(lParam);
			RECT minimum = { 0, 0, 900, 700 };
			AdjustWindowRectEx(&minimum, WS_OVERLAPPEDWINDOW, FALSE, WS_EX_CONTROLPARENT);
			info->ptMinTrackSize.x = minimum.right - minimum.left;
			info->ptMinTrackSize.y = minimum.bottom - minimum.top;
			return 0;
		}

		case WM_ERASEBKGND:
			// WM_PAINT covers it all
			return 1;

		case WM_PAINT:
		{
			PAINTSTRUCT ps;
			HDC hdc = BeginPaint(hwnd, &ps);
			Paint(hdc);
			EndPaint(hwnd, &ps);
			return 0;
		}

		case WM_LBUTTONDOWN:
		{
			// A click in a field's padding focuses its edit
			const POINT point = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
			const int field = FieldAt(point);
			if (field >= 0 && IsWindowEnabled(m_RegisterEdits[field]))
			{
				SetFocus(m_RegisterEdits[field]);
				return 0;
			}

			if (PtInRect(&m_GoToField, point) && IsWindowEnabled(m_GoToEdit))
			{
				SetFocus(m_GoToEdit);
				return 0;
			}

			break;
		}

		case WM_SETCURSOR:
			// Text cursor over a field's padding too
			if (reinterpret_cast<HWND>(wParam) == hwnd && LOWORD(lParam) == HTCLIENT)
			{
				POINT point;
				GetCursorPos(&point);
				ScreenToClient(hwnd, &point);
				const int field = FieldAt(point);
				if ((field >= 0 && IsWindowEnabled(m_RegisterEdits[field])) || (PtInRect(&m_GoToField, point) && IsWindowEnabled(m_GoToEdit)))
				{
					SetCursor(LoadCursor(NULL, IDC_IBEAM));
					return TRUE;
				}
			}

			break;

		case WM_CTLCOLOREDIT:
		{
			// Register fields sit on their field's colour, PC's highlighted as the current instruction
			HWND edit = reinterpret_cast<HWND>(lParam);
			HDC hdc = reinterpret_cast<HDC>(wParam);
			SetTextColor(hdc, TextColour);
			const COLORREF colour = edit == m_RegisterEdits[m_RegisterCount - 1] ? CurrentColour : PanelColour;
			SetBkColor(hdc, colour);
			SetDCBrushColor(hdc, colour);
			return reinterpret_cast<LRESULT>(GetStockObject(DC_BRUSH));
		}

		case WM_CTLCOLORSTATIC:
		{
			// Disabled register fields while the game runs, on the body's grey
			HWND control = reinterpret_cast<HWND>(lParam);
			HDC hdc = reinterpret_cast<HDC>(wParam);
			for (HWND edit : { m_RegisterEdits[0], m_RegisterEdits[1], m_RegisterEdits[2], m_RegisterEdits[3], m_RegisterEdits[4], m_RegisterEdits[5], m_GoToEdit })
			{
				if (control == edit)
				{
					SetTextColor(hdc, DimColour);
					SetBkColor(hdc, BodyColour);
					SetDCBrushColor(hdc, BodyColour);
					return reinterpret_cast<LRESULT>(GetStockObject(DC_BRUSH));
				}
			}

			break;
		}

		case WM_CONTEXTMENU:
			if (reinterpret_cast<HWND>(wParam) == m_Disassembly.GetHwnd())
			{
				ShowDisassemblyMenu({ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) });
				return 0;
			}

			if (reinterpret_cast<HWND>(wParam) == m_BreakpointList)
			{
				ShowBreakpointMenu({ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) });
				return 0;
			}

			break;

		case WM_NOTIFY:
		{
			const NMHDR* header = reinterpret_cast<const NMHDR*>(lParam);

			// What an empty list says
			if (header->code == LVN_GETEMPTYMARKUP)
			{
				NMLVEMPTYMARKUP* markup = reinterpret_cast<NMLVEMPTYMARKUP*>(lParam);
				const wchar_t* text = L"";
				if (header->idFrom == m_ControlBreakpointListId)
				{
					text = m_Loaded ? L"No breakpoints. Press F9 on a line of code, or Add one to stop on reads and writes." : L"No game loaded";
				}
				else if (header->idFrom == m_ControlCallStackId && m_Loaded && m_HasState)
				{
					text = L"Not in a routine called since the game started";
				}

				markup->dwFlags = EMF_CENTERED;
				wcscpy_s(markup->szMarkup, text);
				return TRUE;
			}

			if (header->idFrom == m_ControlBreakpointListId)
			{
				if (header->code == LVN_ITEMCHANGED && !m_UpdatingLists)
				{
					// The check box: enable or disable
					const NMLISTVIEW* change = reinterpret_cast<const NMLISTVIEW*>(lParam);
					if ((change->uChanged & LVIF_STATE) && ((change->uNewState ^ change->uOldState) & LVIS_STATEIMAGEMASK) && change->iItem >= 0)
					{
						SetBreakpointEnabled(change->iItem, (change->uNewState & LVIS_STATEIMAGEMASK) == INDEXTOSTATEIMAGEMASK(2));
					}

					return 0;
				}

				if (header->code == NM_DBLCLK)
				{
					EditBreakpoint(reinterpret_cast<const NMITEMACTIVATE*>(lParam)->iItem);
					return 0;
				}

				if (header->code == LVN_KEYDOWN && reinterpret_cast<const NMLVKEYDOWN*>(lParam)->wVKey == VK_DELETE)
				{
					RemoveBreakpoint(SelectedBreakpoint());
					return 0;
				}
			}

			// Double-click shows where a call came from, or where a return address goes
			if (header->code == NM_DBLCLK && (header->idFrom == m_ControlCallStackId || header->idFrom == m_ControlStackId))
			{
				const int row = reinterpret_cast<const NMITEMACTIVATE*>(lParam)->iItem;
				const std::vector<int>& targets = header->idFrom == m_ControlCallStackId ? m_CallStackTargets : m_StackTargets;
				if (row >= 0 && row < static_cast<int>(targets.size()) && targets[row] >= 0)
				{
					m_Disassembly.GoTo(static_cast<uint16_t>(targets[row]));
				}

				return 0;
			}

			if (header->code == NM_CLICK || header->code == NM_RETURN)
			{
				if (header->idFrom == m_ControlLinkMemoryId)
				{
					m_Application->CreateMemoryWindow();
					m_Application->GetMainWindow()->ToggleMemoryWindowMenuItem(true);
					return 0;
				}

				if (header->idFrom == m_ControlLinkPropertiesId)
				{
					m_Application->GetMainWindow()->ShowGameProperties();
					return 0;
				}
			}

			break;
		}

		case WM_COMMAND:
		{
			const int id = LOWORD(wParam);
			const int code = HIWORD(wParam);

			// Esc closes the window, as in the other tool windows
			if (id == IDCANCEL)
			{
				DestroyWindow(hwnd);
				return 0;
			}

			// Enter: the dialog manager sends IDOK, as there is no default button
			if (id == IDOK)
			{
				HWND focus = GetFocus();
				if (focus == m_GoToEdit)
				{
					GoToAddress();
					return 0;
				}

				for (int i = 0; i < m_RegisterCount; ++i)
				{
					if (focus == m_RegisterEdits[i])
					{
						CommitRegister(i);
						SendMessageW(focus, EM_SETSEL, 0, -1);
					}
				}

				return 0;
			}

			if (id >= m_ControlCommandId && id < m_ControlCommandId + m_CommandCount && code == BN_CLICKED)
			{
				switch (static_cast<Command>(id - m_ControlCommandId))
				{
					case Command::Continue: ContinueOrPause(); break;
					case Command::StepInto: StepInto(); break;
					case Command::StepOver: StepOver(); break;
					case Command::StepOut: StepOut(); break;
					case Command::RunToCursor: RunToCursor(); break;
					case Command::StepFrame: StepFrame(); break;
					default: break;
				}

				return 0;
			}

			if (id == m_ControlAddBreakpointId && code == BN_CLICKED)
			{
				AddBreakpoint();
				return 0;
			}

			if (id == m_ControlRemoveAllId && code == BN_CLICKED)
			{
				RemoveAllBreakpoints();
				return 0;
			}

			if (id == m_ControlDisassemblyId && code == DisassemblyView::NotifyToggleBreakpoint)
			{
				ToggleBreakpointAtCursor();
				return 0;
			}

			if (id == m_ControlGoToId && (code == EN_SETFOCUS || code == EN_KILLFOCUS))
			{
				InvalidateRect(hwnd, &m_GoToField, FALSE);
				return 0;
			}

			if (id >= m_ControlFlagId && id < m_ControlFlagId + m_FlagCount && code == BN_CLICKED)
			{
				CommitFlags();
				return 0;
			}

			if (id >= m_ControlRegisterId && id < m_ControlRegisterId + m_RegisterCount)
			{
				const int index = id - m_ControlRegisterId;
				if (code == EN_KILLFOCUS && GetText(m_RegisterEdits[index]) != m_RegisterText[index])
				{
					CommitRegister(index);
				}

				// A field's border turns blue while its edit has focus
				if (code == EN_SETFOCUS || code == EN_KILLFOCUS)
				{
					InvalidateRect(hwnd, &m_RegisterFields[index], FALSE);
				}

				return 0;
			}

			break;
		}
	}

	return DefWindowProc(hwnd, msg, wParam, lParam);
}
