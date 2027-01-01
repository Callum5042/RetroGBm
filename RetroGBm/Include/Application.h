#pragma once

#include <memory>
#include <atomic>
#include <thread>
#include <vector>
#include <chrono>
#include <array>

#include "Windows/MainWindow.h"
#include "Windows/TileWindow.h"
#include "Windows/TileMapWindow.h"
#include "Windows/OamWindow.h"
#include "Windows/MemoryWindow.h"
#include "Windows/PropertiesWindow.h"
#include "Windows/LinkPlayWindow.h"
#include "Windows/DebuggerWindow.h"
#include "Windows/CheatsWindow.h"
#include "Windows/ControlsWindow.h"
#include "Windows/SaveStateWindow.h"

#include "Render/RenderDevice.h"
#include "Render/RenderShader.h"
#include "Render/RenderTarget.h"
#include "Render/RenderTexture.h"

#include "Audio/XAudio2Output.h"
#include "Render/DisplayOutput.h"
#include "Networking/WinNetworkOutput.h"

#include "ProfileParser.h"
#include "SettingsParser.h"

#include <RetroGBm/Joypad.h>
#include <RetroGBm/RewindBuffer.h>
#include <GbaCore/GbaEmulator.h>

class CgbEmulator;
struct CheatCode;

class Application
{
public:
	Application();
	virtual ~Application();

	static Application* Instance;

	// Opens the ROM once the window is up, unless the path is empty
	int Start(const std::filesystem::path& rom);

	inline CgbEmulator* GetEmulator() { return m_Emulator.get(); }
	inline Render::RenderDevice* GetRenderDevice() { return m_RenderDevice.get(); }

	// Throws, with a message for the player, when the file can't be played
	void LoadRom(const std::string& file);
	bool LoadGbaRom(const std::filesystem::path& file);
	struct GbaFrame
	{
		Gba::Display display;
		uint32_t pc;
		bool running;
		bool blocked;
		// Frames the core emulated over the last second
		int vps;
	};
	bool HasGbaRom() const { return m_GbaEmulator != nullptr; }
	std::shared_ptr<GbaFrame> GetGbaFrame() const { return m_GbaFrame.load(); }
	void RestartGba();
	// How many times faster than real time the GBA runs, e.g. 2 for double speed
	void SetGbaSpeed(double speed) { m_GbaSpeed = speed; }
	// The GBA thread holds the game at the frame it is on while paused
	void SetGbaPaused(bool paused) { m_GbaPaused = paused; }
	bool IsGbaPaused() const { return m_GbaPaused; }

	// The running game, whichever console it is for
	bool IsGamePaused() const;
	void SetGamePaused(bool paused);

	void StopEmulator();

	// Set when the running game stopped because of an error, with the reason
	bool HasGameFailed() const { return m_GameFailed; }
	const std::string& GetGameError() const { return m_GameError; }

	// The running game's cheats, on the Game Boy or the GBA core. They lock,
	// so the UI thread can change them while the game runs.
	std::vector<CheatCode> GetCheats() const;
	void AddCheat(const CheatCode& cheat);
	bool UpdateCheat(size_t index, const std::string& name, const std::vector<std::string>& code);
	bool RemoveCheat(size_t index);
	bool SetCheatEnabled(size_t index, bool enabled);
	// The keys the GBA cheat at index decodes with, left by DEADFACE codes in the cheats before it
	Gba::CheatSeeds GbaCheatSeedsBefore(size_t index) const;

	void CreateTileWindow();
	void CloseTileWindow();

	void CreateTileMapWindow();
	void CloseTileMapWindow();

	void CreateOamWindow();
	void CloseOamWindow();

	void CreateMemoryWindow();
	inline MemoryWindow* GetMemoryWindow() const { return m_MemoryWindow.get(); }
	void CloseMemoryWindow();

	void CreateDebuggerWindow();
	void CloseDebuggerWindow();

	// Goes up each time a ROM is loaded, as the emulator is replaced then
	inline uint64_t GetGameNumber() const { return m_GameNumber; }

	// Opens or focuses the Tile Data window with a tile pinned
	void ShowTileInTileWindow(int bank, int tile);

	// Opens the Properties window for a ROM file, or switches the open one to it
	void ShowPropertiesWindow(const std::filesystem::path& rom_path);

	// Favourites are kept in the profile, matched by file name like the ROM list
	bool IsFavourite(const std::filesystem::path& rom_path) const;
	void ToggleFavourite(const std::filesystem::path& rom_path);

	// Opens or focuses Options > Link Play
	void ShowLinkPlayWindow();
	inline LinkPlayWindow* GetLinkPlayWindow() const { return m_LinkPlayWindow.get(); }

	inline MainWindow* GetMainWindow() const { return m_MainWindow.get(); }

	// Keyboard and controller input are tracked separately and combined, so one can't cancel the other
	// The button is a binding index: JoypadButton, then the GBA's L and R
	void SetKeyboardButton(size_t button, bool state);

	// Presses or releases the Game Boy buttons and the held hotkeys bound to a virtual key
	void OnKeyboardKey(UINT virtual_key_code, bool state);
	void ReleaseKeyboardButtons();

	// Opens Options > Controls
	void ShowControlsWindow();

	// Opens Emulation > Save State or Load State for the running game
	void ShowSaveStateWindow(SaveStateMode mode, const std::filesystem::path& rom_path);
	bool IsSaveStateWindowOpen() const { return m_SaveStateWindow != nullptr && m_SaveStateWindow->IsOpen(); }

	// Where a game's save states are kept, each as "<name>.state"
	static std::filesystem::path GetSaveStateFolder(const std::filesystem::path& rom_path);

	// Show an error and return false if it didn't work
	bool SaveState(const std::filesystem::path& path);
	bool LoadState(const std::filesystem::path& path);

	// Cheats Window
	std::unique_ptr<CheatsWindow> CheatsWindow = nullptr;

	// Profile Data
	ProfileData ProfileDataList;
	Settings AppSettings;
	std::chrono::steady_clock::time_point CurrentTimeStamp;
	std::string CurrentFilename;
	std::string Checksum;

	// Audio
	std::unique_ptr<XAudio2Output> SoundOutput = nullptr;
	std::unique_ptr<DisplayOutput> m_DisplayOutput = nullptr;
	std::unique_ptr<WinNetworkOutput> m_NetworkOutput = nullptr;

	// Rendering
	std::unique_ptr<Render::RenderDevice> m_RenderDevice = nullptr;
	std::unique_ptr<Render::RenderShader> m_RenderShader = nullptr;

private:
	void StartGame(const std::string& file, const std::vector<uint8_t>& data);
	void Init();
	void Run(const std::filesystem::path& rom);
	std::atomic_bool m_Running = true;

	// Main window
	std::unique_ptr<MainWindow> m_MainWindow = nullptr;
	void CreateMainWindow();

	// Tile window
	std::unique_ptr<TileWindow> m_TileWindow = nullptr;

	// Tile map window
	std::unique_ptr<TileMapWindow> m_TileMapWindow = nullptr;

	// OAM window
	std::unique_ptr<OamWindow> m_OamWindow = nullptr;

	// Memory window
	std::unique_ptr<MemoryWindow> m_MemoryWindow = nullptr;

	// Debugger window
	std::unique_ptr<DebuggerWindow> m_DebuggerWindow = nullptr;
	uint64_t m_GameNumber = 0;

	// Properties window
	std::unique_ptr<PropertiesWindow> m_PropertiesWindow = nullptr;

	// Controls window
	std::unique_ptr<ControlsWindow> m_ControlsWindow = nullptr;

	// Save State and Load State window
	std::unique_ptr<SaveStateWindow> m_SaveStateWindow = nullptr;

	// Link Play window
	std::unique_ptr<LinkPlayWindow> m_LinkPlayWindow = nullptr;

	// Emulator
	std::unique_ptr<CgbEmulator> m_Emulator;
	std::unique_ptr<Gba::GbaEmulator> m_GbaEmulator;
	std::atomic<std::shared_ptr<GbaFrame>> m_GbaFrame;
	std::jthread m_GbaThread;
	// The held GBA keys, as Gba::Key bits. The GBA thread applies them before each frame.
	std::atomic<uint16_t> m_GbaKeys = 0;
	// Kept across loads, so it matches the Double Speed menu tick
	std::atomic<double> m_GbaSpeed = 1.0;
	// Kept across a restart or a state load, cleared when a game is loaded or stopped
	std::atomic<bool> m_GbaPaused = false;
	void StartGbaThread();
	// GBA rewind, kept as the Game Boy core keeps it: a state every few frames. Only the GBA thread uses the history,
	// or another thread while it's stopped
	RewindBuffer m_GbaRewind;
	std::atomic<bool> m_GbaRewinding = false;
	void CaptureGbaRewindState();
	// Loads the newest state off the history, false when there are none left
	bool StepGbaRewind();
	// Where the GBA game's save memory is kept, as a raw .sav file.
	std::filesystem::path m_GbaSavePath;
	// Write the GBA save file if the game has changed its save memory.
	void WriteGbaSave();
	// Keep the GBA game's cheats in the profile, as the Game Boy's are kept when it stops.
	void SaveGbaCheats();
	std::thread m_EmulatorThread;

	// Written by the emulator thread before it finishes
	std::string m_GameError;
	std::atomic_bool m_GameFailed = false;

	// Input
	std::array<bool, JoypadButtonCount> m_KeyboardButtons = {};
	std::array<bool, JoypadButtonCount> m_ControllerButtons = {};
	std::array<bool, JoypadButtonCount> m_JoypadButtons = {};
	std::array<bool, HotkeyCount> m_ControllerHotkeys = {};
	void PollController();
	void UpdateJoypad();

	// Rewind is held on either the keyboard or the controller
	bool m_KeyboardRewind = false;
	bool m_ControllerRewind = false;
	void UpdateRewind();

	// Default codes
	void SetDefaultCheatCodes();
};