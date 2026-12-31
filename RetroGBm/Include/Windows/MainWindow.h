#pragma once

#include <string>
#include <memory>
#include <filesystem>
#include <RetroGBm/HighTimer.h>

#define WIN32_LEAN_AND_MEAN
#include <Windows.h>

#include "Render/RenderTarget.h"
#include "Render/RenderTexture.h"

#include "SettingsParser.h"

class Application;

// Posted by the emulator thread when a game stops because of an error
constexpr UINT WM_APP_GAME_FAILED = WM_APP + 2;

class MainWindow
{
	Application* m_Application = nullptr;

public:
	MainWindow();
	virtual ~MainWindow();

	void Create(const std::string& title, int width, int height);
	void Update();

	// Opens a ROM passed to the app, or says so when it isn't there
	void OpenRom(const std::filesystem::path& path);

	LRESULT HandleMessage(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
	inline HWND GetHwnd() { return m_RenderHwnd; }
	inline HWND GetFrameHwnd() { return m_Hwnd; }

	void ToggleTileWindowMenuItem(bool checked);
	void ToggleTileMapWindowMenuItem(bool checked);
	void ToggleOamWindowMenuItem(bool checked);
	void ToggleMemoryWindowMenuItem(bool checked);
	void ToggleDebuggerWindowMenuItem(bool checked);

	// Opens Properties for the running game
	void ShowGameProperties();

	void SetStatusBarTitle(const std::string& text);
	void SetStatusBarStats(const std::string& text);
	void SetStatusBarState(const std::string& text);
	void SetStatusBarLink(const std::string& text);

	// Shown in place of the stats for a couple of seconds
	void ShowStatusBarMessage(const std::string& text);

	// Called when the link state changes
	void OnLinkChanged();

	// Runs the emulator action for a keyboard or controller hotkey
	void RunHotkey(Hotkey hotkey);

protected:
	void OnClose();
	void OnKeyPressed(UINT virtual_key_code);

private:
	void CreateMainWindow(const std::string& title, int width, int height);
	HWND m_Hwnd = NULL;
	std::wstring m_RegisterClassName;

	HighTimer m_Timer;
	float m_TimeElapsed = 0;
	int m_FrameCount = 0;
	int m_FramesPerSecond = 0;

	static const UINT m_RenderTimer = 555;

	void LoadRom(const std::string& path);

	// Closes the game, if there is one, and shows the ROM list
	void CloseGame();

	// Closes a game that stopped because of an error, and says why
	void OnGameFailed();

	// ROM list window
	void CreateRomListWindow();
	HWND m_ListHwnd = NULL;
	static const UINT m_ListMenuId = 4001;

	// Shown in place of the list when there are no ROMs to list
	void ShowListMessage(const std::wstring& message);
	std::wstring m_ListMessage;

	// ROM list right-click menu
	static const UINT m_ListMenuPlay = 4101;
	static const UINT m_ListMenuOpenLocation = 4102;
	static const UINT m_ListMenuProperties = 4103;
	static const UINT m_ListMenuFavourite = 4104;
	void ShowRomListContextMenu(LPARAM lParam);
	void SelectRomListItem(const std::wstring& filename);
	void ShowRomListProperties();
	std::filesystem::path GetRomListItemPath(int row);
	static LRESULT CALLBACK RomListSubclassProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR id, DWORD_PTR data);

	// Render window
	void CreateRenderWindow();
	void ComputeRenderWindowSize(int* width, int* height);
	HWND m_RenderHwnd = NULL;
	std::unique_ptr<Render::RenderTarget> m_MainRenderTarget = nullptr;
	std::unique_ptr<Render::RenderTexture> m_MainRenderTexture = nullptr;

	// Menu bar
	void CreateMenuBar();
	void HandleMenu(UINT msg, WPARAM wParam, LPARAM lParam);

	// Shows a menu item with the key set for it in Controls
	void SetMenuHotkeyText(HMENU menu, UINT id, std::wstring text, Hotkey hotkey);

	HMENU m_MenuBar = NULL;

	HMENU m_FileMenuItem = NULL;
	static const UINT m_MenuFileOpenId = 101;
	static const UINT m_MenuFileCloseId = 102;
	static const UINT m_MenuFileRestartId = 104;
	static const UINT m_MenuFileExitId = 103;
	static const UINT m_MenuFileOpenRomDirectoryId = 105;
	static const UINT m_MenuFileRefreshId = 106;

	HMENU m_ToolsMenuItem = NULL;
	static const UINT m_MenuToolsTileData = 201;
	static const UINT m_MenuToolsProperties = 203;
	static const UINT m_MenuToolsDebugger = 204;
	static const UINT m_MenuToolsCheats = 205;
	static const UINT m_MenuToolsExportAssembly = 206;
	static const UINT m_MenuToolsTileMap = 207;
	static const UINT m_MenuToolsOam = 208;
	static const UINT m_MenuToolsMemory = 209;
	static const UINT m_MenuToolsFrameAdvance = 210;
	static const UINT m_MenuToolsStepAdvance = 211;

	HMENU m_EmulationMenuItem = NULL;
	static const UINT m_MenuEmulationPausePlay = 301;
	static const UINT m_MenuEmulationSaveState = 302;
	static const UINT m_MenuEmulationLoadState = 303;
	static const UINT m_MenuEmulationDoubleSpeed = 304;
	static const UINT m_MenuEmulationScreenshot = 305;
	static const UINT m_MenuEmulationQuickSave = 306;
	static const UINT m_MenuEmulationQuickLoad = 307;

	HMENU m_OptionsMenuItem = NULL;
	static const UINT m_MenuOptionsEnableAudio = 401;
	static const UINT m_MenuOptionsStretchDisplay = 402;
	static const UINT m_MenuOptionsLinearFilter = 403;
	static const UINT m_MenuOptionsLinkPlay = 404;
	static const UINT m_MenuOptionsSkipBootRom = 407;
	static const UINT m_MenuOptionsDmgColours = 408;
	static const UINT m_MenuOptionsControls = 409;
	static const UINT m_MenuOptionsSgbBorder = 410;
	static const UINT m_MenuOptionsFullScreen = 411;

	HMENU m_GameBoyMenuItem = NULL;

	// Status bar
	void CreateStatusBar();
	void ComputeStatusBarSections();
	HWND m_HwndStatusbar = NULL;
	HMENU m_StatusBar = NULL;

	// Full screen, a borderless window over the whole monitor without the menu or status bar
	void SetFullScreen(bool full_screen);
	bool m_FullScreen = false;
	WINDOWPLACEMENT m_WindowPlacement = { sizeof(WINDOWPLACEMENT) };

	// Other unknown atm
	bool m_DoubleSpeed = false;

	void OpenDialog();
	void OpenDialogRomDirectory();
	bool OpenFileDialog(std::string* filepath);
	bool OpenFileDialogRomDirectory(std::string* filepath);
	void ExportAssembly();
	void Refresh();

	void ToggleEmulationPaused();
	void ToggleEmulationDoubleSpeed();
	void TakeScreenshot();

	std::string m_FilePath;

	// What the status bar says, so it follows the debugger pausing the game
	bool m_StatusPaused = false;
	int m_StatusMessageSeconds = 0;
	void RestartEmulation();
	void QuickSave();
	void QuickLoad();

	void HandleKeyboardEvent(UINT msg, WPARAM wParam, LPARAM lParam);
	void HandleKey(bool state, WORD scancode);
	void OnResized(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);

	// ROM Directories
	std::filesystem::path GetRomDirectory() const;
	void RefreshRomList();
};
