#include "Windows/SaveStateWindow.h"
#include "Application.h"
#include "Utilities/Utilities.h"

#include <RetroGBm/CgbEmulator.h>
#include <RetroGBm/Logger.h>
#include <RetroGBm/SaveStateHeader.h>

#include <CommCtrl.h>
#include <uxtheme.h>
#include <windowsx.h>

#include <algorithm>
#include <chrono>
#include <fstream>

namespace
{
	const wchar_t* ClassName = L"RetroGBmSaveStateWindow";
	const wchar_t* StateExtension = L".state";
	const COLORREF DividerColour = RGB(223, 223, 223);

	LRESULT CALLBACK SaveStateWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
	{
		SaveStateWindow* window = nullptr;
		if (msg == WM_NCCREATE)
		{
			CREATESTRUCT* create = reinterpret_cast<CREATESTRUCT*>(lParam);
			window = reinterpret_cast<SaveStateWindow*>(create->lpCreateParams);
			SetWindowLongPtr(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(window));
		}
		else
		{
			window = reinterpret_cast<SaveStateWindow*>(GetWindowLongPtr(hwnd, GWLP_USERDATA));
		}

		if (window == nullptr)
		{
			return DefWindowProc(hwnd, msg, wParam, lParam);
		}

		return window->HandleMessage(hwnd, msg, wParam, lParam);
	}

	// "15 hours 42 minutes"
	std::wstring FormatTimePlayed(double seconds)
	{
		const int64_t minutes = static_cast<int64_t>(seconds / 60);
		if (minutes <= 0)
		{
			return L"Less than a minute";
		}

		std::wstring text;
		if (minutes >= 60)
		{
			text = Utilities::CountOf(minutes / 60, L"hour");
		}

		if (minutes % 60 != 0)
		{
			text += (text.empty() ? L"" : L" ") + Utilities::CountOf(minutes % 60, L"minute");
		}

		return text;
	}
}

SaveStateWindow::SaveStateWindow(Application* application) : m_Application(application)
{
}

SaveStateWindow::~SaveStateWindow()
{
	Close();
	UnregisterClass(ClassName, GetModuleHandle(NULL));

	if (m_Font != NULL)
	{
		DeleteObject(m_Font);
	}
}

void SaveStateWindow::Show(SaveStateMode mode, const std::filesystem::path& rom_path)
{
	if (IsOpen())
	{
		SetForegroundWindow(m_Hwnd);
		return;
	}

	m_Mode = mode;
	m_Folder = std::filesystem::path("SaveStates") / rom_path.filename();
	m_Owner = m_Application->GetMainWindow()->GetFrameHwnd();
	m_LastFocus = NULL;

	if (m_Font == NULL)
	{
		NONCLIENTMETRICS metrics = { sizeof(NONCLIENTMETRICS) };
		SystemParametersInfo(SPI_GETNONCLIENTMETRICS, sizeof(metrics), &metrics, 0);
		m_Font = CreateFontIndirect(&metrics.lfMessageFont);
	}

	HINSTANCE hInstance = GetModuleHandle(NULL);
	WNDCLASS wc = {};
	wc.lpfnWndProc = SaveStateWndProc;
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

	// Centre over the main window, kept inside the monitor's work area
	RECT owner_rect;
	GetWindowRect(m_Owner, &owner_rect);
	int x = owner_rect.left + ((owner_rect.right - owner_rect.left) - window_width) / 2;
	int y = owner_rect.top + ((owner_rect.bottom - owner_rect.top) - window_height) / 2;

	MONITORINFO monitor = { sizeof(MONITORINFO) };
	if (GetMonitorInfo(MonitorFromWindow(m_Owner, MONITOR_DEFAULTTONEAREST), &monitor))
	{
		const RECT& work = monitor.rcWork;
		x = std::clamp(x, static_cast<int>(work.left), (std::max)(static_cast<int>(work.left), static_cast<int>(work.right) - window_width));
		y = std::clamp(y, static_cast<int>(work.top), (std::max)(static_cast<int>(work.top), static_cast<int>(work.bottom) - window_height));
	}

	const std::wstring title = (mode == SaveStateMode::Save ? L"Save State - " : L"Load State - ") + rom_path.stem().wstring();
	m_Hwnd = CreateWindowEx(exStyle, ClassName, title.c_str(), dwStyle, x, y, window_width, window_height, m_Owner, NULL, hInstance, this);
	if (m_Hwnd == NULL)
	{
		throw std::exception("CreateWindow Failed");
	}

	PauseGame();
	CreateControls();
	RefreshList();

	// Loading starts on the newest. Saving starts on New, so Enter can't overwrite a save state by accident
	if (mode == SaveStateMode::Load && !m_SaveStates.empty())
	{
		SelectItem(0);
	}

	// Modal to the main window
	EnableWindow(m_Owner, FALSE);
	ShowWindow(m_Hwnd, SW_SHOWNORMAL);
	SetFocus(mode == SaveStateMode::Save ? m_ButtonNew : m_ListHwnd);
}

void SaveStateWindow::Close()
{
	if (m_Hwnd == NULL)
	{
		return;
	}

	m_NameDialog.Close();

	// Enable the owner first so it is activated when this window goes
	EnableWindow(m_Owner, TRUE);
	DestroyWindow(m_Hwnd);
}

bool SaveStateWindow::HandleDialogMessage(MSG* msg)
{
	if (m_NameDialog.HandleDialogMessage(msg))
	{
		return true;
	}

	return m_Hwnd != NULL && IsDialogMessage(m_Hwnd, msg);
}

void SaveStateWindow::PauseGame()
{
	const bool gba = m_Application->HasGbaRom();
	CgbEmulator* emulator = m_Application->GetEmulator();

	m_PausedGame = gba ? !m_Application->IsGbaPaused() : !emulator->IsPaused();
	if (m_PausedGame)
	{
		gba ? m_Application->SetGbaPaused(true) : emulator->Pause(true);
	}
}

void SaveStateWindow::ResumeGame()
{
	if (m_PausedGame)
	{
		m_PausedGame = false;
		m_Application->HasGbaRom() ? m_Application->SetGbaPaused(false) : m_Application->GetEmulator()->Pause(false);
	}
}

void SaveStateWindow::CreateControls()
{
	auto create = [this](const wchar_t* type, const wchar_t* text, DWORD style, int id, int x, int y, int w, int h, DWORD ex_style = 0)
	{
		HWND control = CreateWindowExW(ex_style, type, text, WS_CHILD | WS_VISIBLE | WS_TABSTOP | style, x, y, w, h, m_Hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), nullptr, nullptr);
		SendMessageW(control, WM_SETFONT, reinterpret_cast<WPARAM>(m_Font), TRUE);
		return control;
	};

	INITCOMMONCONTROLSEX icex = { sizeof(INITCOMMONCONTROLSEX), ICC_LISTVIEW_CLASSES };
	InitCommonControlsEx(&icex);

	const int footer_top = m_ClientHeight - m_FooterHeight;
	const int buttons_y = footer_top - 12 - 24;

	m_ListHwnd = create(WC_LISTVIEW, L"", LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS | LVS_NOSORTHEADER, m_ControlListId,
		12, 12, m_ClientWidth - 24, buttons_y - 6 - 12, WS_EX_CLIENTEDGE);

	// Explorer theme gives the light blue selection
	SetWindowTheme(m_ListHwnd, L"Explorer", NULL);
	ListView_SetExtendedListViewStyle(m_ListHwnd, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER);

	const wchar_t* columns[] = { L"Name", L"Time Played", L"Last Saved" };
	const int widths[] = { 0, 130, 85 }; // The name is sized to fit by RefreshList
	for (int i = 0; i < 3; ++i)
	{
		LVCOLUMN column = {};
		column.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_SUBITEM;
		column.pszText = const_cast<wchar_t*>(columns[i]);
		column.cx = widths[i];
		column.iSubItem = i;
		ListView_InsertColumn(m_ListHwnd, i, &column);
	}

	int x = 12;
	m_ButtonNew = NULL;
	if (m_Mode == SaveStateMode::Save)
	{
		m_ButtonNew = create(L"BUTTON", L"New", BS_PUSHBUTTON, m_ControlNewId, x, buttons_y, 75, 24);
		x += 75 + 6;
	}

	m_ButtonRename = create(L"BUTTON", L"Rename", BS_PUSHBUTTON, m_ControlRenameId, x, buttons_y, 75, 24);
	x += 75 + 6;
	m_ButtonDelete = create(L"BUTTON", L"Delete", BS_PUSHBUTTON, m_ControlDeleteId, x, buttons_y, 75, 24);

	const int footer_y = footer_top + (m_FooterHeight - 24) / 2;
	m_ButtonUse = create(L"BUTTON", m_Mode == SaveStateMode::Save ? L"Overwrite" : L"Load", BS_PUSHBUTTON, IDOK, m_ClientWidth - 12 - 75 - 6 - 75, footer_y, 75, 24);
	create(L"BUTTON", L"Cancel", BS_PUSHBUTTON, IDCANCEL, m_ClientWidth - 12 - 75, footer_y, 75, 24);
}

std::filesystem::path SaveStateWindow::GetStatePath(const std::wstring& name) const
{
	return m_Folder / (name + StateExtension);
}

SaveStateWindow::SaveState SaveStateWindow::ReadSaveState(const std::filesystem::path& path) const
{
	SaveState state;
	state.name = path.stem().wstring();
	state.time_played = L"Unreadable";

	// The date modified and time played, from a GBA or Game Boy header
	std::time_t modified = 0;
	double played = 0;
	if (m_Application->HasGbaRom())
	{
		const auto info = Gba::GbaEmulator::ReadStateFileInfo(path);
		if (!info)
		{
			return state;
		}

		modified = std::chrono::system_clock::to_time_t(info->modified);
		played = info->timePlayed.count();
	}
	else
	{
		std::ifstream file(path, std::ios::binary);
		SaveStateHeader header;
		if (!file.read(reinterpret_cast<char*>(&header), sizeof(SaveStateHeader)))
		{
			return state;
		}

		const SaveStateHeader expected;
		if (header.version < 1 || header.version > SaveStateVersion
			|| !std::equal(std::begin(header.identifier), std::end(header.identifier), std::begin(expected.identifier)))
		{
			return state;
		}

		modified = header.date_modified;
		played = header.time_played;
	}

	std::tm date = {};
	wchar_t date_text[16] = {};
	if (localtime_s(&date, &modified) != 0 || wcsftime(date_text, std::size(date_text), L"%d/%m/%Y", &date) == 0)
	{
		return state;
	}

	state.modified = modified;
	state.time_played = FormatTimePlayed(played);
	state.last_saved = date_text;
	state.readable = true;
	return state;
}

void SaveStateWindow::RefreshList()
{
	m_SaveStates.clear();

	// Stops at the first error, such as there being no folder yet, rather than throwing
	std::error_code error;
	const std::filesystem::directory_iterator end;
	for (auto it = std::filesystem::directory_iterator(m_Folder, error); !error && it != end; it.increment(error))
	{
		std::error_code file_error;
		if (it->is_regular_file(file_error) && _wcsicmp(it->path().extension().c_str(), StateExtension) == 0)
		{
			m_SaveStates.push_back(ReadSaveState(it->path()));
		}
	}

	std::sort(m_SaveStates.begin(), m_SaveStates.end(), [](const SaveState& a, const SaveState& b)
	{
		if (a.modified != b.modified)
		{
			return a.modified > b.modified;
		}

		return lstrcmpiW(a.name.c_str(), b.name.c_str()) < 0;
	});

	ListView_DeleteAllItems(m_ListHwnd);
	for (int i = 0; i < static_cast<int>(m_SaveStates.size()); ++i)
	{
		SaveState& state = m_SaveStates[i];

		LVITEM item = {};
		item.mask = LVIF_TEXT;
		item.iItem = i;
		item.pszText = state.name.data();
		ListView_InsertItem(m_ListHwnd, &item);
		ListView_SetItemText(m_ListHwnd, i, 1, state.time_played.data());
		ListView_SetItemText(m_ListHwnd, i, 2, state.last_saved.data());
	}

	// The name fills what's left, less the scroll bar when it's shown, so there's never a horizontal one
	RECT client;
	GetClientRect(m_ListHwnd, &client);
	ListView_SetColumnWidth(m_ListHwnd, 0, client.right - ListView_GetColumnWidth(m_ListHwnd, 1) - ListView_GetColumnWidth(m_ListHwnd, 2));

	UpdateButtons();
}

void SaveStateWindow::SelectItem(int index)
{
	ListView_SetItemState(m_ListHwnd, index, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
	ListView_EnsureVisible(m_ListHwnd, index, FALSE);
}

int SaveStateWindow::GetSelectedIndex() const
{
	const int index = ListView_GetNextItem(m_ListHwnd, -1, LVNI_SELECTED);
	return index < static_cast<int>(m_SaveStates.size()) ? index : -1;
}

std::vector<std::wstring> SaveStateWindow::GetNames(int except) const
{
	std::vector<std::wstring> names;
	for (int i = 0; i < static_cast<int>(m_SaveStates.size()); ++i)
	{
		if (i != except)
		{
			names.push_back(m_SaveStates[i].name);
		}
	}

	return names;
}

int SaveStateWindow::GetDefaultButtonId() const
{
	return m_Mode == SaveStateMode::Save && GetSelectedIndex() == -1 ? m_ControlNewId : IDOK;
}

void SaveStateWindow::UpdateButtons()
{
	const int index = GetSelectedIndex();
	const bool selected = index != -1;

	// Any file can be overwritten, but only a save state can be loaded
	const bool usable = selected && (m_Mode == SaveStateMode::Save || m_SaveStates[index].readable);

	// A disabled button can't keep focus
	const HWND focus = GetFocus();
	if (!selected && (focus == m_ButtonRename || focus == m_ButtonDelete || focus == m_ButtonUse))
	{
		SetFocus(m_ListHwnd);
	}

	EnableWindow(m_ButtonRename, selected);
	EnableWindow(m_ButtonDelete, selected);
	EnableWindow(m_ButtonUse, usable);

	const int default_id = GetDefaultButtonId();
	SendMessageW(m_ButtonUse, BM_SETSTYLE, default_id == IDOK ? BS_DEFPUSHBUTTON : BS_PUSHBUTTON, TRUE);
	if (m_ButtonNew != NULL)
	{
		SendMessageW(m_ButtonNew, BM_SETSTYLE, default_id == m_ControlNewId ? BS_DEFPUSHBUTTON : BS_PUSHBUTTON, TRUE);
	}
}

void SaveStateWindow::ShowContextMenu(LPARAM lParam)
{
	POINT point = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
	int row = -1;

	if (lParam == -1)
	{
		// From the keyboard: open below the selected row
		row = GetSelectedIndex();
		if (row == -1)
		{
			return;
		}

		RECT item;
		ListView_GetItemRect(m_ListHwnd, row, &item, LVIR_LABEL);
		point = { item.left + 16, item.bottom };
		ClientToScreen(m_ListHwnd, &point);
	}
	else
	{
		// From the mouse: use the row under the cursor
		LVHITTESTINFO hit = {};
		hit.pt = point;
		ScreenToClient(m_ListHwnd, &hit.pt);
		row = ListView_SubItemHitTest(m_ListHwnd, &hit);
		if (row == -1)
		{
			return;
		}

		SelectItem(row);
	}

	const bool usable = IsWindowEnabled(m_ButtonUse) != FALSE;

	HMENU menu = CreatePopupMenu();
	AppendMenuW(menu, MF_STRING | (usable ? MF_ENABLED : MF_GRAYED), IDOK, m_Mode == SaveStateMode::Save ? L"Overwrite" : L"Load");
	AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
	AppendMenuW(menu, MF_STRING, m_ControlRenameId, L"Rename\tF2");
	AppendMenuW(menu, MF_STRING, m_ControlDeleteId, L"Delete\tDel");
	SetMenuDefaultItem(menu, IDOK, FALSE);

	const UINT command = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, point.x, point.y, 0, m_Hwnd, NULL);
	DestroyMenu(menu);

	if (command != 0)
	{
		SendMessageW(m_Hwnd, WM_COMMAND, command, 0);
	}
}

void SaveStateWindow::UseSelected()
{
	const int index = GetSelectedIndex();
	if (index == -1 || !IsWindowEnabled(m_ButtonUse))
	{
		return;
	}

	// Copied, as the list can change underneath
	const std::wstring name = m_SaveStates[index].name;
	m_Mode == SaveStateMode::Save ? Save(name) : Load(name);
}

void SaveStateWindow::SaveNew()
{
	const std::vector<std::wstring> names = GetNames();
	m_NameDialog.Show(m_Hwnd, L"New Save State", SaveStateNameDialog::GetNewName(names), L"Save", names, [this](const std::wstring& name) { Save(name); });
}

void SaveStateWindow::Save(const std::wstring& name)
{
	std::error_code error;
	std::filesystem::create_directories(m_Folder, error);

	if (m_Application->SaveState(Utilities::ConvertToString(GetStatePath(name).wstring())))
	{
		Close();
	}
}

void SaveStateWindow::Load(const std::wstring& name)
{
	if (m_Application->LoadState(Utilities::ConvertToString(GetStatePath(name).wstring())))
	{
		Close();
	}
}

void SaveStateWindow::RenameSelected()
{
	const int index = GetSelectedIndex();
	if (index == -1)
	{
		return;
	}

	const std::wstring old_name = m_SaveStates[index].name;
	m_NameDialog.Show(m_Hwnd, L"Rename Save State", old_name, L"Rename", GetNames(index), [this, old_name](const std::wstring& name)
	{
		// Unlike std::filesystem::rename, this fails rather than replace a file that has appeared since
		if (!MoveFileW(GetStatePath(old_name).c_str(), GetStatePath(name).c_str()))
		{
			Logger::Error("Failed to rename save state, error " + std::to_string(GetLastError()));
			MessageBoxW(m_Hwnd, L"Unable to rename the save state", L"Error", MB_OK | MB_ICONERROR);
		}

		RefreshList();
		for (int i = 0; i < static_cast<int>(m_SaveStates.size()); ++i)
		{
			if (m_SaveStates[i].name == name)
			{
				SelectItem(i);
			}
		}

		SetFocus(m_ListHwnd);
	});
}

void SaveStateWindow::DeleteSelected()
{
	const int index = GetSelectedIndex();
	if (index == -1)
	{
		return;
	}

	const std::wstring name = m_SaveStates[index].name;
	const std::wstring text = L"\"" + name + L"\" will be deleted. This can't be undone.";
	const TASKDIALOG_BUTTON buttons[] = { { IDOK, L"Delete" } };

	TASKDIALOGCONFIG config = { sizeof(TASKDIALOGCONFIG) };
	config.hwndParent = m_Hwnd;
	config.dwFlags = TDF_ALLOW_DIALOG_CANCELLATION | TDF_POSITION_RELATIVE_TO_WINDOW;
	config.dwCommonButtons = TDCBF_CANCEL_BUTTON;
	config.pszWindowTitle = L"Delete Save State";
	config.pszContent = text.c_str();
	config.pButtons = buttons;
	config.cButtons = static_cast<UINT>(std::size(buttons));
	config.nDefaultButton = IDCANCEL;

	int pressed = IDCANCEL;
	TaskDialogIndirect(&config, &pressed, NULL, NULL);

	// The game can stop while the question is open, which closes this window
	if (pressed != IDOK || m_Hwnd == NULL)
	{
		return;
	}

	std::error_code error;
	std::filesystem::remove(GetStatePath(name), error);
	if (error)
	{
		Logger::Error("Failed to delete save state: " + error.message());
		MessageBoxW(m_Hwnd, L"Unable to delete the save state", L"Error", MB_OK | MB_ICONERROR);
	}

	RefreshList();
	SetFocus(m_ListHwnd);
}

void SaveStateWindow::PaintBackground(HDC hdc)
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

LRESULT SaveStateWindow::HandleMessage(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
	switch (msg)
	{
		case WM_CLOSE:
			Close();
			return 0;

		case WM_DESTROY:
			ResumeGame();
			m_Hwnd = NULL;
			return 0;

		case WM_ACTIVATE:
		{
			// Remember which control had focus so it is restored when switching back
			if (LOWORD(wParam) == WA_INACTIVE)
			{
				HWND focus = GetFocus();
				m_LastFocus = IsChild(hwnd, focus) ? focus : NULL;
			}
			else
			{
				SetFocus(m_LastFocus != NULL ? m_LastFocus : m_ListHwnd);
			}

			return 0;
		}

		case DM_GETDEFID:
			// Tells IsDialogMessage which button Enter presses
			return MAKELRESULT(GetDefaultButtonId(), DC_HASDEFID);

		case WM_ERASEBKGND:
			PaintBackground(reinterpret_cast<HDC>(wParam));
			return 1;

		case WM_PRINTCLIENT:
			// Themed buttons ask the parent to draw the background behind their rounded corners
			PaintBackground(reinterpret_cast<HDC>(wParam));
			return 0;

		case WM_CONTEXTMENU:
			if (reinterpret_cast<HWND>(wParam) == m_ListHwnd)
			{
				ShowContextMenu(lParam);
				return 0;
			}
			break;

		case WM_COMMAND:
			switch (LOWORD(wParam))
			{
				case IDOK:
					UseSelected();
					return 0;
				case IDCANCEL:
					Close();
					return 0;
				case m_ControlNewId:
					SaveNew();
					return 0;
				case m_ControlRenameId:
					RenameSelected();
					return 0;
				case m_ControlDeleteId:
					DeleteSelected();
					return 0;
			}
			break;

		case WM_NOTIFY:
		{
			const NMHDR* header = reinterpret_cast<NMHDR*>(lParam);
			if (header->idFrom != m_ControlListId)
			{
				break;
			}

			switch (header->code)
			{
				case LVN_ITEMCHANGED:
				{
					const NMLISTVIEW* change = reinterpret_cast<NMLISTVIEW*>(lParam);
					if ((change->uChanged & LVIF_STATE) && ((change->uNewState ^ change->uOldState) & LVIS_SELECTED))
					{
						UpdateButtons();
					}
					break;
				}

				case NM_DBLCLK:
					if (reinterpret_cast<NMITEMACTIVATE*>(lParam)->iItem != -1)
					{
						UseSelected();
					}
					break;

				case LVN_KEYDOWN:
				{
					const WORD key = reinterpret_cast<NMLVKEYDOWN*>(lParam)->wVKey;
					if (key == VK_F2)
					{
						RenameSelected();
					}
					else if (key == VK_DELETE)
					{
						DeleteSelected();
					}
					break;
				}

				case LVN_GETEMPTYMARKUP:
				{
					// Text shown in the list when there are no save states
					NMLVEMPTYMARKUP* markup = reinterpret_cast<NMLVEMPTYMARKUP*>(lParam);
					markup->dwFlags = EMF_CENTERED;
					wcscpy_s(markup->szMarkup, L"No save states for this game yet");
					return TRUE;
				}
			}

			break;
		}
	}

	return DefWindowProc(hwnd, msg, wParam, lParam);
}
