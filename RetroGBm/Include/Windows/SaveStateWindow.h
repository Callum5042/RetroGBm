#pragma once

#include "ModalWindow.h"
#include "SaveStateNameDialog.h"

#include <ctime>
#include <filesystem>
#include <optional>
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
class SaveStateWindow : public ModalWindow
{
public:
	SaveStateWindow(Application* application);
	virtual ~SaveStateWindow();

	void Show(SaveStateMode mode, const std::filesystem::path& rom_path);

	bool HandleDialogMessage(MSG* msg) override;
	LRESULT HandleMessage(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) override;

private:
	Application* m_Application = nullptr;
	SaveStateMode m_Mode = SaveStateMode::Save;

	// Holds each of the game's save states as "<name>.state"
	std::filesystem::path m_Folder;
	std::filesystem::path GetStatePath(const std::wstring& name) const;

	// The game is only resumed if this window paused it
	bool m_PausedGame = false;
	void OnClosed() override;

	void CreateControls();

	// Read from the file's header
	struct SaveStateInfo
	{
		std::time_t modified = 0;
		double seconds_played = 0;
	};

	struct SaveState
	{
		std::wstring name;

		// Empty for a file that isn't a save state. It's still listed, as it takes up its name
		std::optional<SaveStateInfo> info;
	};

	// The list, newest first
	std::vector<SaveState> m_SaveStates;
	std::vector<SaveState> ReadSaveStates() const;
	std::optional<SaveStateInfo> ReadInfo(const std::filesystem::path& path) const;

	// Reads the folder again, and selects the save state with this name if there is one
	void RefreshList(const std::wstring& selected_name = {});
	void SelectItem(int index);
	int GetSelectedIndex() const;
	std::vector<std::wstring> GetNames(int except = -1) const;

	// Enables the buttons for the selection and picks the one Enter presses
	void UpdateButtons();
	int GetDefaultButtonId() const;

	// "Overwrite" or "Load"
	const wchar_t* GetUseText() const;

	void ShowContextMenu(LPARAM lParam);

	// Saves to or loads from the selected save state
	void UseSelected();
	void SaveNew();
	void RenameSelected();
	void DeleteSelected();

	// Saves or loads, and closes the window if that worked
	void SaveOrLoad(const std::wstring& name);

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
