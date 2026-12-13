#include "Windows/DisassemblyView.h"

#include <windowsx.h>

#include <RetroGBm/CgbEmulator.h>
#include <RetroGBm/Disassembler.h>

#include <algorithm>
#include <cctype>
#include <format>
#include <string>

namespace
{
	const wchar_t* ClassName = L"RetroGBmDisassemblyView";

	const COLORREF BackgroundColour = RGB(255, 255, 255);
	const COLORREF TextColour = RGB(27, 27, 27);
	const COLORREF AddressColour = RGB(93, 93, 93);
	const COLORREF BytesColour = RGB(140, 140, 140);
	const COLORREF HintColour = RGB(0, 120, 80);
	const COLORREF DimColour = RGB(150, 150, 150);
	const COLORREF CurrentColour = RGB(255, 244, 206);
	const COLORREF CursorColour = RGB(204, 228, 247);
	const COLORREF CursorUnfocusedColour = RGB(232, 232, 232);
	const COLORREF CursorBorderColour = RGB(0, 95, 184);
	const COLORREF BreakpointColour = RGB(209, 52, 56);
	const COLORREF ArrowColour = RGB(232, 160, 0);
	const COLORREF ArrowBorderColour = RGB(176, 116, 0);

	const int MarginWidth = 34;
	const int TopPadding = 2;

	static LRESULT CALLBACK DisassemblyViewWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
	{
		DisassemblyView* view = nullptr;
		if (msg == WM_NCCREATE)
		{
			CREATESTRUCT* create = reinterpret_cast<CREATESTRUCT*>(lParam);
			view = reinterpret_cast<DisassemblyView*>(create->lpCreateParams);
			SetWindowLongPtr(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(view));
		}
		else
		{
			view = reinterpret_cast<DisassemblyView*>(GetWindowLongPtr(hwnd, GWLP_USERDATA));
		}

		if (view == nullptr)
		{
			return DefWindowProc(hwnd, msg, wParam, lParam);
		}

		return view->HandleMessage(hwnd, msg, wParam, lParam);
	}

	// Names of the I/O registers, for the hint beside an instruction that uses one
	const wchar_t* IoRegisterName(uint16_t address)
	{
		switch (address)
		{
			case 0xFF00: return L"P1, joypad";
			case 0xFF01: return L"SB, serial data";
			case 0xFF02: return L"SC, serial control";
			case 0xFF04: return L"DIV";
			case 0xFF05: return L"TIMA";
			case 0xFF06: return L"TMA";
			case 0xFF07: return L"TAC";
			case 0xFF0F: return L"IF, interrupt flags";
			case 0xFF10: return L"NR10";
			case 0xFF11: return L"NR11";
			case 0xFF12: return L"NR12";
			case 0xFF13: return L"NR13";
			case 0xFF14: return L"NR14";
			case 0xFF16: return L"NR21";
			case 0xFF17: return L"NR22";
			case 0xFF18: return L"NR23";
			case 0xFF19: return L"NR24";
			case 0xFF1A: return L"NR30";
			case 0xFF1B: return L"NR31";
			case 0xFF1C: return L"NR32";
			case 0xFF1D: return L"NR33";
			case 0xFF1E: return L"NR34";
			case 0xFF20: return L"NR41";
			case 0xFF21: return L"NR42";
			case 0xFF22: return L"NR43";
			case 0xFF23: return L"NR44";
			case 0xFF24: return L"NR50";
			case 0xFF25: return L"NR51";
			case 0xFF26: return L"NR52";
			case 0xFF40: return L"LCDC";
			case 0xFF41: return L"STAT";
			case 0xFF42: return L"SCY";
			case 0xFF43: return L"SCX";
			case 0xFF44: return L"LY";
			case 0xFF45: return L"LYC";
			case 0xFF46: return L"DMA";
			case 0xFF47: return L"BGP";
			case 0xFF48: return L"OBP0";
			case 0xFF49: return L"OBP1";
			case 0xFF4A: return L"WY";
			case 0xFF4B: return L"WX";
			case 0xFF4D: return L"KEY1, speed switch";
			case 0xFF4F: return L"VBK, video RAM bank";
			case 0xFF50: return L"Boot ROM off";
			case 0xFF51: return L"HDMA1";
			case 0xFF52: return L"HDMA2";
			case 0xFF53: return L"HDMA3";
			case 0xFF54: return L"HDMA4";
			case 0xFF55: return L"HDMA5";
			case 0xFF56: return L"RP, infrared";
			case 0xFF68: return L"BCPS";
			case 0xFF69: return L"BCPD";
			case 0xFF6A: return L"OCPS";
			case 0xFF6B: return L"OCPD";
			case 0xFF6C: return L"OPRI";
			case 0xFF70: return L"SVBK, work RAM bank";
			case 0xFF76: return L"PCM12";
			case 0xFF77: return L"PCM34";
			case 0xFFFF: return L"IE, interrupt enable";
		}

		if (address >= 0xFF30 && address <= 0xFF3F)
		{
			return L"Wave RAM";
		}

		if (address >= 0xFF80 && address <= 0xFFFE)
		{
			return L"High RAM";
		}

		return nullptr;
	}

	// The hint for an instruction: what the $FFxx address it uses is
	std::wstring Hint(const std::string& text)
	{
		const size_t at = text.find("$FF");
		if (at == std::string::npos || at + 5 > text.size())
		{
			return L"";
		}

		// Exactly four hex digits, so "$FF" as a byte value isn't taken for an address
		auto is_hex = [](char c) { return std::isxdigit(static_cast<unsigned char>(c)) != 0; };
		if (!is_hex(text[at + 3]) || !is_hex(text[at + 4]) || (at + 5 < text.size() && is_hex(text[at + 5])))
		{
			return L"";
		}

		const uint16_t address = static_cast<uint16_t>(std::stoi(text.substr(at + 1, 4), nullptr, 16));
		const wchar_t* name = IoRegisterName(address);
		return name != nullptr ? name : L"";
	}

	// The bank shown before an address, where the address has one
	bool ShowsBank(uint16_t address)
	{
		return address < 0xC000 || (address >= 0xD000 && address < 0xE000);
	}
}

DisassemblyView::~DisassemblyView()
{
	if (m_Hwnd != NULL)
	{
		DestroyWindow(m_Hwnd);
	}

	UnregisterClass(ClassName, GetModuleHandle(NULL));
}

void DisassemblyView::Create(HWND parent, int id, HFONT mono_font)
{
	HINSTANCE hInstance = GetModuleHandle(NULL);

	WNDCLASS wc = {};
	wc.style = CS_DBLCLKS;
	wc.lpfnWndProc = DisassemblyViewWndProc;
	wc.hInstance = hInstance;
	wc.hCursor = LoadCursor(0, IDC_ARROW);
	wc.lpszClassName = ClassName;
	RegisterClass(&wc);

	m_Id = id;
	m_MonoFont = mono_font;

	// A new window starts empty
	m_Emulator = nullptr;
	m_Running = false;
	m_HasState = false;
	m_Breakpoints.clear();
	m_Lines.clear();
	m_CursorSet = false;
	m_Top = 0;

	{
		HDC hdc = GetDC(NULL);
		HGDIOBJ previous = SelectObject(hdc, m_MonoFont);

		TEXTMETRIC metrics = {};
		GetTextMetrics(hdc, &metrics);
		m_CharWidth = metrics.tmAveCharWidth;
		m_RowHeight = metrics.tmHeight + 6;

		SelectObject(hdc, previous);
		ReleaseDC(NULL, hdc);
	}

	m_Hwnd = CreateWindowEx(0, ClassName, L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL | WS_CLIPSIBLINGS,
		0, 0, 0, 0, parent, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), hInstance, this);
	if (m_Hwnd == NULL)
	{
		throw std::exception("CreateWindow Failed");
	}

	UpdateScrollBar();
}

int DisassemblyView::BreakpointBank(CgbEmulator* emulator, uint16_t address)
{
	// ROM is the code that moves between banks. Code run from RAM stops in any bank.
	return address < 0x8000 ? emulator->GetBankAt(address) : -1;
}

void DisassemblyView::SetState(CgbEmulator* emulator, const DebugState* state, bool running, const std::vector<Breakpoint>& breakpoints)
{
	const bool new_game = emulator != m_Emulator;
	const bool was_running = m_Running;
	const bool had_state = m_HasState;

	m_Emulator = emulator;
	m_Running = running;
	m_HasState = emulator != nullptr && state != nullptr;
	m_Breakpoints = breakpoints;

	if (!m_HasState || new_game)
	{
		m_Lines.clear();
		m_CursorSet = false;
	}

	// While the game runs the listing stays as it was at the last pause
	if (m_HasState && !running)
	{
		const bool new_pause = !had_state || new_game || was_running || state->pause.sequence != m_PauseSequence || state->pc != m_Pc;
		m_Pc = state->pc;
		m_PauseSequence = state->pause.sequence;

		Reload();
		if (new_pause)
		{
			m_Cursor = m_Pc;
			m_CursorSet = true;
			ScrollTo(m_Pc);
		}
	}

	UpdateScrollBar();
	InvalidateRect(m_Hwnd, NULL, FALSE);
}

bool DisassemblyView::HasCursor() const
{
	return m_HasState && m_CursorSet;
}

int DisassemblyView::GetCursorBank() const
{
	return m_Emulator != nullptr ? BreakpointBank(m_Emulator, m_Cursor) : -1;
}

void DisassemblyView::GoTo(uint16_t address)
{
	if (!m_HasState)
	{
		return;
	}

	m_Cursor = address;
	m_CursorSet = true;

	// Even when it is in view, as it may be in the middle of an instruction there
	if (RowOf(address) < 0)
	{
		m_Top = BackRows(address, VisibleRows() / 4);
		Reload();
		if (RowOf(address) < 0)
		{
			m_Top = address;
			Reload();
		}
	}

	UpdateScrollBar();
	InvalidateRect(m_Hwnd, NULL, FALSE);
}

void DisassemblyView::GoToPc()
{
	GoTo(m_Pc);
}

std::wstring DisassemblyView::LineText(const Line& line) const
{
	std::wstring text = ShowsBank(line.address) ? std::format(L"{:02X}:{:04X}  ", line.bank, line.address) : std::format(L"{:04X}  ", line.address);
	for (int i = 0; i < 3; ++i)
	{
		text += i < line.length ? std::format(L"{:02X} ", line.bytes[i]) : L"   ";
	}

	text += L" " + line.text;
	if (!line.hint.empty())
	{
		text += L"  ; " + line.hint;
	}

	return text;
}

std::wstring DisassemblyView::GetCursorText() const
{
	const int row = RowOf(m_Cursor);
	return row >= 0 ? LineText(m_Lines[row]) : L"";
}

int DisassemblyView::VisibleRows() const
{
	RECT client;
	GetClientRect(m_Hwnd, &client);
	return (std::max)(1, static_cast<int>(client.bottom - TopPadding) / m_RowHeight);
}

int DisassemblyView::RowOf(uint16_t address) const
{
	const int rows = (std::min)(VisibleRows(), static_cast<int>(m_Lines.size()));
	for (int i = 0; i < rows; ++i)
	{
		if (m_Lines[i].address == address)
		{
			return i;
		}
	}

	return -1;
}

void DisassemblyView::Reload()
{
	m_Lines.clear();
	if (!m_HasState)
	{
		return;
	}

	// The rows in view and one more, cut short at the top of the address space
	const int rows = VisibleRows() + 1;
	const size_t count = (std::min)(static_cast<size_t>(rows) * 3 + 2, static_cast<size_t>(0x10000 - m_Top));
	const std::vector<uint8_t> bytes = m_Emulator->PeekBus(m_Top, count);

	size_t offset = 0;
	while (static_cast<int>(m_Lines.size()) < rows && offset < bytes.size())
	{
		const uint16_t address = static_cast<uint16_t>(m_Top + offset);
		const DisassembledInstruction instruction = Disassembler::Decode(std::span(bytes).subspan(offset), address);

		Line line;
		line.address = address;
		line.bank = ShowsBank(address) ? m_Emulator->GetBankAt(address) : 0;
		line.length = (std::max)(static_cast<uint8_t>(1), instruction.length);
		for (int i = 0; i < line.length && offset + i < bytes.size(); ++i)
		{
			line.bytes[i] = bytes[offset + i];
		}

		line.text.assign(instruction.text.begin(), instruction.text.end());
		line.hint = Hint(instruction.text);
		m_Lines.push_back(line);

		offset += line.length;
	}
}

uint16_t DisassemblyView::BackRows(uint16_t address, int rows) const
{
	if (rows <= 0 || address == 0 || m_Emulator == nullptr)
	{
		return address;
	}

	// Decode forward from a little way back and keep the run of instructions that lands on the address.
	// Instructions are at most 3 bytes, so starting at each of the first 3 bytes covers every alignment.
	const int span = (std::min)(static_cast<int>(address), rows * 3 + 16);
	const uint16_t base = static_cast<uint16_t>(address - span);
	const std::vector<uint8_t> bytes = m_Emulator->PeekBus(base, static_cast<size_t>(span));

	for (int start = 0; start < (std::min)(span, 3); ++start)
	{
		std::vector<int> starts;
		int offset = start;
		while (offset < span)
		{
			starts.push_back(offset);
			const DisassembledInstruction instruction = Disassembler::Decode(std::span(bytes).subspan(static_cast<size_t>(offset)), static_cast<uint16_t>(base + offset));
			offset += (std::max)(1, static_cast<int>(instruction.length));
		}

		if (offset == span)
		{
			const size_t index = starts.size() > static_cast<size_t>(rows) ? starts.size() - rows : 0;
			return static_cast<uint16_t>(base + starts[index]);
		}
	}

	// No run lands on it, e.g. data: a byte a row
	return static_cast<uint16_t>(address - (std::min)(rows, static_cast<int>(address)));
}

uint16_t DisassemblyView::PreviousInstruction(uint16_t address) const
{
	return BackRows(address, 1);
}

uint16_t DisassemblyView::NextInstruction(uint16_t address) const
{
	const std::vector<uint8_t> bytes = m_Emulator->PeekBus(address, 3);
	const DisassembledInstruction instruction = Disassembler::Decode(bytes, address);
	const int next = address + (std::max)(1, static_cast<int>(instruction.length));
	return next > 0xFFFF ? address : static_cast<uint16_t>(next);
}

void DisassemblyView::ScrollTo(uint16_t address)
{
	const int row = RowOf(address);
	if (row >= 0 && row < VisibleRows() - 1)
	{
		return;
	}

	GoTo(address);
}

void DisassemblyView::ScrollRows(int rows)
{
	if (!m_HasState || rows == 0)
	{
		return;
	}

	if (rows > 0)
	{
		// Stop with the last instruction still in view
		const uint16_t last = BackRows(0xFFFF, VisibleRows() - 1);
		if (rows < static_cast<int>(m_Lines.size()))
		{
			m_Top = m_Lines[rows].address;
		}
		else if (rows > 0x100)
		{
			m_Top = last;
		}
		else
		{
			for (int i = 0; i < rows; ++i)
			{
				m_Top = NextInstruction(m_Top);
			}
		}

		if (m_Top > last)
		{
			m_Top = last;
		}
	}
	else
	{
		m_Top = BackRows(m_Top, -rows);
	}

	Reload();
	UpdateScrollBar();
	InvalidateRect(m_Hwnd, NULL, FALSE);
}

void DisassemblyView::MoveCursor(int rows)
{
	if (!m_HasState)
	{
		return;
	}

	if (!m_CursorSet || RowOf(m_Cursor) < 0)
	{
		GoTo(m_CursorSet ? m_Cursor : m_Pc);
	}

	const int visible = VisibleRows();
	const int row = RowOf(m_Cursor) + rows;
	if (row < 0)
	{
		ScrollRows(row);
		m_Cursor = m_Lines.empty() ? m_Cursor : m_Lines.front().address;
	}
	else if (row >= visible)
	{
		ScrollRows(row - visible + 1);
		const int last = (std::min)(visible, static_cast<int>(m_Lines.size())) - 1;
		m_Cursor = last >= 0 ? m_Lines[last].address : m_Cursor;
	}
	else if (row < static_cast<int>(m_Lines.size()))
	{
		m_Cursor = m_Lines[row].address;
	}

	InvalidateRect(m_Hwnd, NULL, FALSE);
}

void DisassemblyView::UpdateScrollBar()
{
	// The scroll bar covers the address space, so the thumb says where in memory the listing is
	SCROLLINFO info = { sizeof(SCROLLINFO), SIF_ALL | SIF_DISABLENOSCROLL };
	info.nMin = 0;
	info.nMax = 0xFFFF;

	if (m_HasState && !m_Lines.empty())
	{
		const int visible = (std::min)(VisibleRows(), static_cast<int>(m_Lines.size()));
		const Line& last = m_Lines[visible - 1];
		info.nPage = (std::max)(1u, static_cast<UINT>(last.address + last.length - m_Top));
		info.nPos = m_Top;
	}
	else
	{
		info.nPage = 0x10000;
		info.nPos = 0;
	}

	SetScrollInfo(m_Hwnd, SB_VERT, &info, TRUE);
}

bool DisassemblyView::HasBreakpointAt(const Line& line, bool* enabled) const
{
	bool found = false;
	*enabled = false;

	for (const Breakpoint& breakpoint : m_Breakpoints)
	{
		if (breakpoint.kind != BreakpointKind::Execute || line.address < breakpoint.start || line.address > breakpoint.end)
		{
			continue;
		}

		if (breakpoint.bank >= 0 && line.address < 0x8000 && breakpoint.bank != line.bank)
		{
			continue;
		}

		found = true;
		*enabled |= breakpoint.enabled;
	}

	return found;
}

void DisassemblyView::Paint(HDC hdc)
{
	RECT client;
	GetClientRect(m_Hwnd, &client);
	if (client.right <= 0 || client.bottom <= 0)
	{
		return;
	}

	HDC back = CreateCompatibleDC(hdc);
	HBITMAP bitmap = CreateCompatibleBitmap(hdc, client.right, client.bottom);
	HGDIOBJ previous_bitmap = SelectObject(back, bitmap);
	HGDIOBJ previous_font = SelectObject(back, m_MonoFont);
	HBRUSH dc_brush = reinterpret_cast<HBRUSH>(GetStockObject(DC_BRUSH));

	SetDCBrushColor(back, BackgroundColour);
	FillRect(back, &client, dc_brush);
	SetBkMode(back, TRANSPARENT);

	if (!m_HasState)
	{
		const wchar_t* text = m_Emulator == nullptr ? L"No game loaded" : L"Pause the game to see its code";
		SetTextColor(back, DimColour);
		DrawTextW(back, text, -1, &client, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
	}
	else
	{
		const bool focused = GetFocus() == m_Hwnd;
		const int rows = (std::min)(VisibleRows() + 1, static_cast<int>(m_Lines.size()));

		const int address_x = MarginWidth + 6;
		const int bytes_x = address_x + 9 * m_CharWidth;
		const int text_x = bytes_x + 10 * m_CharWidth;
		const int hint_x = text_x + 22 * m_CharWidth;

		for (int i = 0; i < rows; ++i)
		{
			const Line& line = m_Lines[i];
			const int y = TopPadding + i * m_RowHeight;
			RECT row = { 0, y, client.right, y + m_RowHeight };

			const bool current = !m_Running && line.address == m_Pc;
			const bool cursor = m_CursorSet && line.address == m_Cursor;

			if (current)
			{
				SetDCBrushColor(back, CurrentColour);
				FillRect(back, &row, dc_brush);
			}
			else if (cursor)
			{
				SetDCBrushColor(back, focused ? CursorColour : CursorUnfocusedColour);
				FillRect(back, &row, dc_brush);
			}

			// The cursor on the current line shows as an outline
			if (current && cursor)
			{
				SetDCBrushColor(back, focused ? CursorBorderColour : DimColour);
				FrameRect(back, &row, dc_brush);
			}

			// Breakpoint dot, then the arrow at PC
			bool enabled = false;
			if (HasBreakpointAt(line, &enabled))
			{
				const int saved = SaveDC(back);
				const int size = (std::min)(12, m_RowHeight - 6);
				const int top = y + (m_RowHeight - size) / 2;
				SelectObject(back, GetStockObject(DC_PEN));
				SelectObject(back, enabled ? GetStockObject(DC_BRUSH) : GetStockObject(HOLLOW_BRUSH));
				SetDCPenColor(back, BreakpointColour);
				SetDCBrushColor(back, BreakpointColour);
				Ellipse(back, 5, top, 5 + size, top + size);
				RestoreDC(back, saved);
			}

			if (current)
			{
				const int saved = SaveDC(back);
				const int middle = y + m_RowHeight / 2;
				const POINT arrow[] = { { 15, middle - 4 }, { 22, middle - 4 }, { 22, middle - 7 }, { 29, middle }, { 22, middle + 7 }, { 22, middle + 4 }, { 15, middle + 4 } };
				SelectObject(back, GetStockObject(DC_PEN));
				SelectObject(back, GetStockObject(DC_BRUSH));
				SetDCPenColor(back, ArrowBorderColour);
				SetDCBrushColor(back, ArrowColour);
				Polygon(back, arrow, static_cast<int>(std::size(arrow)));
				RestoreDC(back, saved);
			}

			const int text_y = y + 3;
			auto draw = [&](int x, const std::wstring& text, COLORREF colour)
			{
				SetTextColor(back, m_Running ? DimColour : colour);
				ExtTextOutW(back, x, text_y, 0, nullptr, text.c_str(), static_cast<UINT>(text.size()), nullptr);
			};

			draw(address_x, ShowsBank(line.address) ? std::format(L"{:02X}:{:04X}", line.bank, line.address) : std::format(L"   {:04X}", line.address), AddressColour);

			std::wstring bytes;
			for (int b = 0; b < line.length; ++b)
			{
				bytes += std::format(L"{:02X} ", line.bytes[b]);
			}

			draw(bytes_x, bytes, BytesColour);
			draw(text_x, line.text, TextColour);
			if (!line.hint.empty())
			{
				draw((std::max)(hint_x, text_x + static_cast<int>(line.text.size() + 2) * m_CharWidth), L"; " + line.hint, HintColour);
			}
		}
	}

	BitBlt(hdc, 0, 0, client.right, client.bottom, back, 0, 0, SRCCOPY);

	SelectObject(back, previous_font);
	SelectObject(back, previous_bitmap);
	DeleteObject(bitmap);
	DeleteDC(back);
}

LRESULT DisassemblyView::HandleMessage(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
	auto notify = [this, hwnd](int code)
	{
		SendMessageW(GetParent(hwnd), WM_COMMAND, MAKEWPARAM(m_Id, code), reinterpret_cast<LPARAM>(hwnd));
	};

	auto row_at = [this](int y)
	{
		const int row = (y - TopPadding) / m_RowHeight;
		return y >= TopPadding && row < static_cast<int>(m_Lines.size()) ? row : -1;
	};

	switch (msg)
	{
		case WM_DESTROY:
			m_Hwnd = NULL;
			return 0;

		case WM_ERASEBKGND:
			return 1;

		case WM_PAINT:
		{
			PAINTSTRUCT ps;
			HDC hdc = BeginPaint(hwnd, &ps);
			Paint(hdc);
			EndPaint(hwnd, &ps);
			return 0;
		}

		case WM_SIZE:
			// More or fewer rows
			Reload();
			UpdateScrollBar();
			InvalidateRect(hwnd, NULL, FALSE);
			return 0;

		case WM_VSCROLL:
		{
			const int page = (std::max)(1, VisibleRows() - 1);
			switch (LOWORD(wParam))
			{
				case SB_LINEUP: ScrollRows(-1); break;
				case SB_LINEDOWN: ScrollRows(1); break;
				case SB_PAGEUP: ScrollRows(-page); break;
				case SB_PAGEDOWN: ScrollRows(page); break;
				case SB_TOP: ScrollRows(-0x10000); break;
				case SB_BOTTOM: ScrollRows(0x10000); break;

				case SB_THUMBTRACK:
				case SB_THUMBPOSITION:
				{
					if (m_HasState)
					{
						SCROLLINFO info = { sizeof(SCROLLINFO), SIF_TRACKPOS };
						GetScrollInfo(hwnd, SB_VERT, &info);
						m_Top = static_cast<uint16_t>(std::clamp(info.nTrackPos, 0, 0xFFFF));
						Reload();
						UpdateScrollBar();
						InvalidateRect(hwnd, NULL, FALSE);
					}

					break;
				}
			}

			return 0;
		}

		case WM_MOUSEWHEEL:
			// Three rows a notch
			ScrollRows(-GET_WHEEL_DELTA_WPARAM(wParam) * 3 / WHEEL_DELTA);
			return 0;

		case WM_LBUTTONDOWN:
		case WM_LBUTTONDBLCLK:
		{
			SetFocus(hwnd);

			const int row = row_at(GET_Y_LPARAM(lParam));
			if (row < 0)
			{
				return 0;
			}

			m_Cursor = m_Lines[row].address;
			m_CursorSet = true;
			InvalidateRect(hwnd, NULL, FALSE);

			// The margin toggles a breakpoint, as F9 does
			if (GET_X_LPARAM(lParam) < MarginWidth)
			{
				notify(NotifyToggleBreakpoint);
			}

			return 0;
		}

		case WM_RBUTTONDOWN:
		{
			// The menu acts on the line clicked
			SetFocus(hwnd);
			const int row = row_at(GET_Y_LPARAM(lParam));
			if (row >= 0)
			{
				m_Cursor = m_Lines[row].address;
				m_CursorSet = true;
				InvalidateRect(hwnd, NULL, FALSE);
			}

			return 0;
		}

		case WM_CONTEXTMENU:
		{
			// The parent shows the menu. From the keyboard it opens at the cursor's line.
			POINT point = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
			if (lParam == -1)
			{
				const int row = (std::max)(0, RowOf(m_Cursor));
				point = { MarginWidth + 8 * m_CharWidth, TopPadding + (row + 1) * m_RowHeight };
				ClientToScreen(hwnd, &point);
			}

			SendMessageW(GetParent(hwnd), WM_CONTEXTMENU, reinterpret_cast<WPARAM>(hwnd), MAKELPARAM(point.x, point.y));
			return 0;
		}

		case WM_SETFOCUS:
		case WM_KILLFOCUS:
			// The cursor's colour depends on focus
			InvalidateRect(hwnd, NULL, FALSE);
			return 0;

		case WM_GETDLGCODE:
			// Keep the arrow keys rather than letting the dialog manager move focus with them
			return DLGC_WANTARROWS;

		case WM_KEYDOWN:
		{
			const int page = (std::max)(1, VisibleRows() - 1);
			switch (wParam)
			{
				case VK_UP: MoveCursor(-1); return 0;
				case VK_DOWN: MoveCursor(1); return 0;
				case VK_PRIOR: MoveCursor(-page); return 0;
				case VK_NEXT: MoveCursor(page); return 0;
			}

			break;
		}
	}

	return DefWindowProc(hwnd, msg, wParam, lParam);
}
