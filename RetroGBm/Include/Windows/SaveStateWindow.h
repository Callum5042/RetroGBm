#pragma once

#define WIN32_LEAN_AND_MEAN
#include <Windows.h>

#include "SaveStateNameDialog.h"

#include <ctime>
#include <filesystem>
#include <string>
#include <vector>

class Application;

enum class SaveStateMode
{
	Save,
	Load,
};

// Emulation > Save State and Load State: the game's save states, to save to or load from, rename or delete.
// Disables the main window and holds the game while open.
class SaveStateWindow
{
public:
	SaveStateWindow(Application* application);
	virtual ~SaveStateWindow();

	void Show(SaveStateMode mode, const std::filesystem::path& rom_path);
	void Close();

	inline bool IsOpen() const { return m_Hwnd != NULL; }

	// Handles Tab, Enter and Esc for this window. Returns true if the message was consumed.
	bool HandleDialogMessage(MSG* msg);

	LRESULT HandleMessage(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);

private:
	Application* m_Application = nullptr;
	HWND m_Hwnd = NULL;
	HWND m_Owner = NULL;
	SaveStateMode m_Mode = SaveStateMode::Save;

	// Holds each of the game's save states as "<name>.state"
	std::filesystem::path m_Folder;
	std::filesystem::path GetStatePath(const std::wstring& name) const;

	// The game is only resumed if this window paused it
	bool m_PausedGame = false;
	void PauseGame();
	void ResumeGame();

	static const int m_ClientWidth = 500;
	static const int m_ClientHeight = 360;
	static const int m_FooterHeight = 44;

	HFONT m_Font = NULL;
	HWND m_LastFocus = NULL;

	void CreateControls();
	void PaintBackground(HDC hdc);

	// The list, newest first
	struct SaveState
	{
		std::wstring name;
		std::wstring time_played;
		std::wstring last_saved;
		std::time_t modified = 0;

		// A file that isn't a save state is still listed, as it takes up its name
		bool readable = false;
	};

	std::vector<SaveState> m_SaveStates;
	SaveState ReadSaveState(const std::filesystem::path& path) const;
	void RefreshList();
	void SelectItem(int index);
	int GetSelectedIndex() const;
	std::vector<std::wstring> GetNames(int except = -1) const;

	// Enables the buttons for the selection and picks the one Enter presses
	void UpdateButtons();
	int GetDefaultButtonId() const;

	void ShowContextMenu(LPARAM lParam);

	// Saves to or loads from the selected save state
	void UseSelected();
	void SaveNew();
	void RenameSelected();
	void DeleteSelected();

	// Saves or loads, and closes the window if that worked
	void Save(const std::wstring& name);
	void Load(const std::wstring& name);

	SaveStateNameDialog m_NameDialog;

	HWND m_ListHwnd = NULL;
	HWND m_ButtonNew = NULL;
	HWND m_ButtonRename = NULL;
	HWND m_ButtonDelete = NULL;
	HWND m_ButtonUse = NULL;

	static const int m_ControlListId = 1000;
	static const int m_ControlNewId = 1001;
	static const int m_ControlRenameId = 1002;
	static const int m_ControlDeleteId = 1003;
};
