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
	const wchar_t* StateExtension = L".state";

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

	// "31/12/2026", or empty if it isn't a real date
	std::wstring FormatDate(std::time_t time)
	{
		std::tm date = {};
		wchar_t text[16] = {};
		if (localtime_s(&date, &time) != 0 || wcsftime(text, std::size(text), L"%d/%m/%Y", &date) == 0)
		{
			return {};
		}

		return text;
	}

	void ShowError(HWND owner, const wchar_t* text)
	{
		MessageBoxW(owner, text, L"Error", MB_OK | MB_ICONERROR);
	}
}

SaveStateWindow::SaveStateWindow(Application* application) : ModalWindow(L"RetroGBmSaveStateWindow", 500, 360), m_Application(application)
{
}

SaveStateWindow::~SaveStateWindow()
{
	Close();
}

void SaveStateWindow::Show(SaveStateMode mode, const std::filesystem::path& rom_path)
{
	m_Mode = mode;
	m_Folder = std::filesystem::path("SaveStates") / rom_path.filename();

	const std::wstring title = (mode == SaveStateMode::Save ? L"Save State - " : L"Load State - ") + rom_path.stem().wstring();
	Create(m_Application->GetMainWindow()->GetFrameHwnd(), title);

	m_PausedGame = !m_Application->IsGamePaused();
	if (m_PausedGame)
	{
		m_Application->SetGamePaused(true);
	}

	CreateControls();
	RefreshList();

	// Loading starts on the newest. Saving starts on New, so Enter can't overwrite a save state by accident
	if (mode == SaveStateMode::Load)
	{
		SelectItem(0);
	}

	ShowModal(mode == SaveStateMode::Save ? m_ButtonNew : m_ListHwnd);
}

void SaveStateWindow::OnClosed()
{
	if (m_PausedGame)
	{
		m_Application->SetGamePaused(false);
	}
}

bool SaveStateWindow::HandleDialogMessage(MSG* msg)
{
	return m_NameDialog.HandleDialogMessage(msg) || ModalWindow::HandleDialogMessage(msg);
}

void SaveStateWindow::CreateControls()
{
	const int buttons_y = m_ClientHeight - FooterHeight - Margin - ButtonHeight;

	m_ListHwnd = CreateControl(WC_LISTVIEW, L"", WS_TABSTOP | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS | LVS_NOSORTHEADER, m_ControlListId,
		Margin, Margin, m_ClientWidth - 2 * Margin, buttons_y - ButtonGap - Margin, WS_EX_CLIENTEDGE);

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

	int x = Margin;
	auto create_button = [&](const wchar_t* text, int id)
	{
		HWND button = CreateControl(L"BUTTON", text, WS_TABSTOP | BS_PUSHBUTTON, id, x, buttons_y, ButtonWidth, ButtonHeight);
		x += ButtonWidth + ButtonGap;
		return button;
	};

	m_ButtonNew = m_Mode == SaveStateMode::Save ? create_button(L"New", m_ControlNewId) : NULL;
	m_ButtonRename = create_button(L"Rename", m_ControlRenameId);
	m_ButtonDelete = create_button(L"Delete", m_ControlDeleteId);
	m_ButtonUse = CreateFooterButtons(GetUseText(), BS_PUSHBUTTON);
}

const wchar_t* SaveStateWindow::GetUseText() const
{
	return m_Mode == SaveStateMode::Save ? L"Overwrite" : L"Load";
}

std::filesystem::path SaveStateWindow::GetStatePath(const std::wstring& name) const
{
	return m_Folder / (name + StateExtension);
}

std::optional<SaveStateWindow::SaveStateInfo> SaveStateWindow::ReadInfo(const std::filesystem::path& path) const
{
	SaveStateInfo info;
	if (m_Application->HasGbaRom())
	{
		const auto gba_info = Gba::GbaEmulator::ReadStateFileInfo(path);
		if (!gba_info)
		{
			return std::nullopt;
		}

		info.modified = std::chrono::system_clock::to_time_t(gba_info->modified);
		info.seconds_played = gba_info->timePlayed.count();
	}
	else
	{
		std::ifstream file(path, std::ios::binary);
		SaveStateHeader header;
		if (!file.read(reinterpret_cast<char*>(&header), sizeof(SaveStateHeader)))
		{
			return std::nullopt;
		}

		const SaveStateHeader expected;
		if (header.version < 1 || header.version > SaveStateVersion
			|| !std::equal(std::begin(header.identifier), std::end(header.identifier), std::begin(expected.identifier)))
		{
			return std::nullopt;
		}

		info.modified = header.date_modified;
		info.seconds_played = header.time_played;
	}

	if (FormatDate(info.modified).empty())
	{
		return std::nullopt;
	}

	return info;
}

std::vector<SaveStateWindow::SaveState> SaveStateWindow::ReadSaveStates() const
{
	std::vector<SaveState> states;

	// Stops at the first error, such as there being no folder yet, rather than throwing
	std::error_code error;
	const std::filesystem::directory_iterator end;
	for (auto it = std::filesystem::directory_iterator(m_Folder, error); !error && it != end; it.increment(error))
	{
		std::error_code file_error;
		if (it->is_regular_file(file_error) && _wcsicmp(it->path().extension().c_str(), StateExtension) == 0)
		{
			states.push_back({ it->path().stem().wstring(), ReadInfo(it->path()) });
		}
	}

	std::sort(states.begin(), states.end(), [](const SaveState& a, const SaveState& b)
	{
		const std::time_t a_modified = a.info ? a.info->modified : 0;
		const std::time_t b_modified = b.info ? b.info->modified : 0;
		if (a_modified != b_modified)
		{
			return a_modified > b_modified;
		}

		return lstrcmpiW(a.name.c_str(), b.name.c_str()) < 0;
	});

	return states;
}

void SaveStateWindow::RefreshList(const std::wstring& selected_name)
{
	ListView_DeleteAllItems(m_ListHwnd);

	m_SaveStates = ReadSaveStates();
	for (int i = 0; i < static_cast<int>(m_SaveStates.size()); ++i)
	{
		SaveState& state = m_SaveStates[i];
		std::wstring time_played = state.info ? FormatTimePlayed(state.info->seconds_played) : L"Unreadable";
		std::wstring last_saved = state.info ? FormatDate(state.info->modified) : L"";

		LVITEM item = {};
		item.mask = LVIF_TEXT;
		item.iItem = i;
		item.pszText = state.name.data();
		ListView_InsertItem(m_ListHwnd, &item);
		ListView_SetItemText(m_ListHwnd, i, 1, time_played.data());
		ListView_SetItemText(m_ListHwnd, i, 2, last_saved.data());

		if (state.name == selected_name)
		{
			SelectItem(i);
		}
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
	return ListView_GetNextItem(m_ListHwnd, -1, LVNI_SELECTED);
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
	const bool usable = selected && (m_Mode == SaveStateMode::Save || m_SaveStates[index].info);

	EnableWindow(m_ButtonRename, selected);
	EnableWindow(m_ButtonDelete, selected);
	EnableWindow(m_ButtonUse, usable);

	const int default_id = GetDefaultButtonId();
	for (HWND button : { m_ButtonNew, m_ButtonRename, m_ButtonDelete, m_ButtonUse })
	{
		SendMessageW(button, BM_SETSTYLE, GetDlgCtrlID(button) == default_id ? BS_DEFPUSHBUTTON : BS_PUSHBUTTON, TRUE);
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

	HMENU menu = CreatePopupMenu();
	AppendMenuW(menu, MF_STRING | (IsWindowEnabled(m_ButtonUse) ? MF_ENABLED : MF_GRAYED), IDOK, GetUseText());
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
	if (IsWindowEnabled(m_ButtonUse))
	{
		SaveOrLoad(m_SaveStates[GetSelectedIndex()].name);
	}
}

void SaveStateWindow::SaveNew()
{
	const std::vector<std::wstring> names = GetNames();
	m_NameDialog.Show(m_Hwnd, L"New Save State", SaveStateNameDialog::GetNewName(names), L"Save", names, [this](const std::wstring& name) { SaveOrLoad(name); });
}

void SaveStateWindow::SaveOrLoad(const std::wstring& name)
{
	const std::string path = Utilities::ConvertToString(GetStatePath(name).wstring());

	bool done = false;
	if (m_Mode == SaveStateMode::Save)
	{
		std::error_code error;
		std::filesystem::create_directories(m_Folder, error);
		done = m_Application->SaveState(path);
	}
	else
	{
		done = m_Application->LoadState(path);
	}

	if (done)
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
		const bool renamed = MoveFileW(GetStatePath(old_name).c_str(), GetStatePath(name).c_str());
		if (!renamed)
		{
			Logger::Error("Failed to rename save state, error " + std::to_string(GetLastError()));
			ShowError(m_Hwnd, L"Unable to rename the save state");
		}

		RefreshList(renamed ? name : old_name);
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
		ShowError(m_Hwnd, L"Unable to delete the save state");
	}

	RefreshList();
	SetFocus(m_ListHwnd);
}

LRESULT SaveStateWindow::HandleMessage(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
	switch (msg)
	{
		case DM_GETDEFID:
			// Tells IsDialogMessage which button Enter presses
			return MAKELRESULT(GetDefaultButtonId(), DC_HASDEFID);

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
					if (reinterpret_cast<NMLISTVIEW*>(lParam)->uChanged & LVIF_STATE)
					{
						UpdateButtons();
					}
					break;

				case NM_DBLCLK:
					UseSelected();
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

	return ModalWindow::HandleMessage(hwnd, msg, wParam, lParam);
}
