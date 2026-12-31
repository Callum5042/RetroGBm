#include "Application.h"
#include <thread>
#include <exception>

#include <format>
#include <string>
#include <filesystem>
#include <fstream>
#include <chrono>
#include <optional>
#include <sstream>

#define WIN32_LEAN_AND_MEAN
#include <Windows.h>

#include <Xinput.h>

#include <RetroGBm/Cartridge/CartridgeHeader.h>
#include <RetroGBm/CgbEmulator.h>
#include <RetroGBm/Joypad.h>
#include <RetroGBm/Logger.h>
#include <Utilities/Utilities.h>

#include "hashpp.h"

namespace
{
	std::wstring ConvertCodeToMultiline(std::vector<std::string> codes)
	{
		std::string result;
		for (auto& code : codes)
		{
			if (!code.empty())
			{
				if (!result.empty())
				{
					// Add newline between codes
					result += "\r\n";
				}

				// Append the code
				result += code;
			}
		}

		return Utilities::ConvertToWString(result);
	}

	std::vector<std::string> SplitString(std::string code);

	std::vector<uint8_t> ReadRomFile(const std::filesystem::path& path)
	{
		std::ifstream file(path, std::ios::binary);
		std::vector<uint8_t> data((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
		if (!file)
		{
			throw std::runtime_error("The file couldn't be read. Check that it still exists and isn't open in another app.");
		}

		return data;
	}

	// The cheats a game's profile entry holds, found by the ROM's checksum
	std::vector<CheatCode> ProfileCheatCodes(const ProfileData& profile, const std::string& checksum)
	{
		std::vector<CheatCode> codes;
		for (const auto& profileData : profile.gameData)
		{
			if (profileData.checksum == checksum)
			{
				for (const auto& cheat : profileData.cheats)
				{
					CheatCode code;
					code.name = cheat.name;
					code.enabled = cheat.enabled;

					// Skip blank lines, which would otherwise be applied as an empty code
					for (const std::string& line : SplitString(cheat.code))
					{
						if (line.find_first_not_of(" \t") != std::string::npos)
						{
							code.code.push_back(line);
						}
					}

					codes.push_back(code);
				}

				break;
			}
		}

		return codes;
	}

	std::vector<ProfileCheats> ToProfileCheats(const std::vector<CheatCode>& codes)
	{
		std::vector<ProfileCheats> cheats;
		for (const auto& code : codes)
		{
			ProfileCheats cheat;
			cheat.name = code.name;
			cheat.code = Utilities::ConvertToString(ConvertCodeToMultiline(code.code));
			cheat.enabled = code.enabled;

			cheats.push_back(cheat);
		}

		return cheats;
	}

	CheatCode ToCheatCode(const Gba::Cheat& cheat)
	{
		return { cheat.name, cheat.codes, cheat.enabled };
	}

	Gba::Cheat ToGbaCheat(const CheatCode& cheat)
	{
		return { cheat.name, cheat.code, cheat.enabled };
	}

	std::vector<std::string> SplitString(std::string code)
	{
		std::vector<std::string> tokens;
		size_t pos = 0;

		std::string token;
		const std::string delimiter = "\r\n";
		while ((pos = code.find(delimiter)) != std::string::npos)
		{
			token = code.substr(0, pos);
			tokens.push_back(token);
			code.erase(0, pos + delimiter.length());
		}

		tokens.push_back(code);
		return tokens;
	}

	std::string getISODateTime()
	{
		using namespace std::chrono;

		// Get current time
		auto now = system_clock::now();

		// Extract milliseconds
		auto ms = duration_cast<milliseconds>(now.time_since_epoch()) % 1000;

		// Convert to time_t for formatting
		auto in_time_t = system_clock::to_time_t(now);

		// Get local time
		std::tm buf;
#ifdef _WIN32
		localtime_s(&buf, &in_time_t); // Windows
#else
		localtime_r(&in_time_t, &buf); // POSIX (Linux/macOS)
#endif

		std::ostringstream ss;
		ss << std::put_time(&buf, "%Y-%m-%dT%H:%M:%S");
		ss << '.' << std::setw(3) << std::setfill('0') << ms.count();

		// Get timezone offset (e.g. +0100)
		char tz[6];
		std::strftime(tz, sizeof(tz), "%z", &buf);
		ss << tz;

		return ss.str();
	}

	// Sleeps until a frame's deadline. Windows' default timer ticks every
	// 15.6 ms, so a plain sleep overshoots the 8.4 ms frame of double speed
	// and frames are dropped. A high resolution timer wakes on time.
	class FrameTimer
	{
	public:
		FrameTimer() : m_Timer(CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS)) {}
		~FrameTimer() { if (m_Timer) CloseHandle(m_Timer); }
		FrameTimer(const FrameTimer&) = delete;
		FrameTimer& operator=(const FrameTimer&) = delete;

		void SleepUntil(std::chrono::steady_clock::time_point deadline)
		{
			using namespace std::chrono;
			const auto left = deadline - steady_clock::now();
			if (left <= steady_clock::duration::zero()) return;

			// A negative due time is relative, in 100 ns units.
			LARGE_INTEGER due;
			due.QuadPart = -duration_cast<duration<LONGLONG, std::ratio<1, 10'000'000>>>(left).count();
			if (m_Timer && SetWaitableTimer(m_Timer, &due, 0, nullptr, nullptr, FALSE))
			{
				WaitForSingleObject(m_Timer, INFINITE);
				return;
			}
			std::this_thread::sleep_until(deadline);
		}

	private:
		HANDLE m_Timer;
	};
}

Application* Application::Instance = nullptr;

Application::Application()
{
	if (Instance != nullptr)
	{
		throw std::exception("There can only be 1 instance created");
	}

	Instance = this;
}

Application::~Application()
{
}

int Application::Start(const std::filesystem::path& rom)
{
	try
	{
		Logger::Initialise(LOG_INFO);
		Logger::Info("RetroGBm starting");

		Init();
		Run(rom);
	}
	catch (const std::exception& e)
	{
		// Log the error
		uint8_t opcode = (m_Emulator != nullptr ? m_Emulator->GetOpCode() : 0);
		Logger::Critical(std::format("Fatal error (0x{:x}): {}", opcode, e.what()));

		// Display error window
		MessageBoxA(NULL, e.what(), "Error", MB_OK);

		return -1;
	}

	Logger::Info("RetroGBm closed");
	return 0;
}

void Application::LoadRom(const std::string& file)
{
	// Checked first, so a file that can't be played leaves the running game alone
	const std::vector<uint8_t> data = ReadRomFile(file);
	const std::string error = CartridgeLoadError(data);
	if (!error.empty())
	{
		throw std::runtime_error(error);
	}

	StopEmulator();

	try
	{
		StartGame(file, data);
	}
	catch (...)
	{
		// Leave no half loaded game behind
		m_Emulator = std::make_unique<CgbEmulator>(m_DisplayOutput.get(), SoundOutput.get(), m_NetworkOutput.get());
		throw;
	}
}

void Application::StartGame(const std::string& file, const std::vector<uint8_t>& data)
{
	m_Emulator = std::make_unique<CgbEmulator>(m_DisplayOutput.get(), SoundOutput.get(), m_NetworkOutput.get());

	// The debugger lets go of the old emulator now, before it handles another message
	++m_GameNumber;
	if (m_DebuggerWindow != nullptr)
	{
		m_DebuggerWindow->Update();
	}

	// The new joypad starts with nothing pressed
	m_JoypadButtons = {};

	bool enable_bootrom = !AppSettings.skip_boot_rom;
	m_Emulator->SetBootRom(enable_bootrom);
	m_Emulator->SetDmgColourisation(AppSettings.dmg_colourisation);
	m_Emulator->SetSgbBorderEnabled(AppSettings.sgb_border);

	std::filesystem::path battery_path = "RomData";
	std::filesystem::create_directories(battery_path);
	std::string filename = std::filesystem::path(file).filename().string();
	battery_path.append(filename + ".save");

	m_Emulator->SetBatteryPath(battery_path.string());
	Logger::Info("Loading ROM file: " + file);
	m_Emulator->LoadRom(data);

	// Set start time
	CurrentTimeStamp = std::chrono::high_resolution_clock::now();
	CurrentFilename = std::filesystem::path(file).filename().string();

	// Calculate hash
	Checksum = hashpp::get::getFileHash(hashpp::ALGORITHMS::SHA2_256, file).getString();

	// Set cheat codes from saved cheats
	m_Emulator->SetGamesharkCodes(ProfileCheatCodes(ProfileDataList, Checksum));

	// Automatically set some default cheat codes - Currently not enabled
	// SetDefaultCheatCodes();

	// Emulator runs on a background thread
	m_EmulatorThread = std::thread([&]
	{
		try
		{
			while (m_Emulator->IsRunning())
			{
				m_Emulator->Tick();
			}
		}
		catch (const std::exception& ex)
		{
			m_Emulator->Stop();
			Logger::Critical(std::format("Fatal error (0x{:x}): {}", m_Emulator->GetOpCode(), ex.what()));

			// The window closes the game and says why, as this thread has to finish first
			m_GameError = ex.what();
			m_GameFailed = true;
			PostMessageW(m_MainWindow->GetFrameHwnd(), WM_APP_GAME_FAILED, 0, 0);
		}
	});
}

bool Application::LoadGbaRom(const std::filesystem::path& file)
{
	auto gba = std::make_unique<Gba::GbaEmulator>();
	if (!gba->LoadRom(file))
	{
		return false;
	}

	StopEmulator();

	// The profile keeps the game's cheats, by the ROM's checksum as on the Game Boy
	CurrentTimeStamp = std::chrono::high_resolution_clock::now();
	CurrentFilename = file.filename().string();
	try
	{
		Checksum = hashpp::get::getFileHash(hashpp::ALGORITHMS::SHA2_256, file.string()).getString();
	}
	catch (const std::exception& e)
	{
		Checksum.clear();
		Logger::Warning("Could not hash " + CurrentFilename + ": " + e.what());
	}

	std::vector<Gba::Cheat> cheats;
	if (!Checksum.empty())
	{
		for (const CheatCode& code : ProfileCheatCodes(ProfileDataList, Checksum))
		{
			cheats.push_back(ToGbaCheat(code));
		}
	}
	gba->Cheats().SetCheats(std::move(cheats));

	// Saves sit with the Game Boy battery saves, in the raw .sav layout other
	// emulators use, so their saves can be copied in.
	std::filesystem::path save_path = "RomData";
	std::filesystem::create_directories(save_path);
	save_path /= file.filename();
	save_path += ".sav";
	m_GbaSavePath = save_path;
	if (gba->LoadSaveFile(m_GbaSavePath))
	{
		Logger::Info("Loaded GBA save: " + m_GbaSavePath.string());
	}

	m_GbaEmulator = std::move(gba);
	m_GbaRewind.SetLimits(CgbEmulator::RewindSeconds * 60 / CgbEmulator::RewindFrameInterval, CgbEmulator::RewindMaxBytes);
	m_GbaRewind.Clear();
	m_GbaPaused = false;
	++m_GameNumber;
	StartGbaThread();
	return true;
}

void Application::WriteGbaSave()
{
	if (!m_GbaEmulator || !m_GbaEmulator->SaveChanged())
	{
		return;
	}

	if (!m_GbaEmulator->WriteSaveFile(m_GbaSavePath))
	{
		Logger::Error("Failed to write GBA save: " + m_GbaSavePath.string());
	}
}

void Application::SaveGbaCheats()
{
	if (!m_GbaEmulator || Checksum.empty())
	{
		return;
	}

	const std::vector<ProfileCheats> cheats = ToProfileCheats(GetCheats());

	ProfileGameData* entry = nullptr;
	for (auto& profileData : ProfileDataList.gameData)
	{
		if (profileData.checksum == Checksum)
		{
			entry = &profileData;
			break;
		}
	}

	// A game without cheats doesn't need an entry
	if (entry == nullptr)
	{
		if (cheats.empty())
		{
			return;
		}

		ProfileGameData new_data;
		new_data.filename = CurrentFilename;
		new_data.checksum = Checksum;
		ProfileDataList.gameData.push_back(new_data);
		entry = &ProfileDataList.gameData.back();
	}

	entry->cheats = cheats;
	SaveProfile("profile.json", ProfileDataList);
}

std::vector<CheatCode> Application::GetCheats() const
{
	if (m_GbaEmulator)
	{
		std::vector<CheatCode> codes;
		for (const Gba::Cheat& cheat : m_GbaEmulator->Cheats().GetCheats())
		{
			codes.push_back(ToCheatCode(cheat));
		}

		return codes;
	}

	return m_Emulator->GetGamesharkCodes();
}

void Application::AddCheat(const CheatCode& cheat)
{
	if (m_GbaEmulator)
	{
		m_GbaEmulator->Cheats().AddCheat(ToGbaCheat(cheat));
		return;
	}

	m_Emulator->AddGamesharkCode(cheat);
}

bool Application::UpdateCheat(size_t index, const std::string& name, const std::vector<std::string>& code)
{
	if (m_GbaEmulator)
	{
		return m_GbaEmulator->Cheats().UpdateCheat(index, name, code);
	}

	return m_Emulator->UpdateGamesharkCode(index, name, code);
}

bool Application::RemoveCheat(size_t index)
{
	if (m_GbaEmulator)
	{
		return m_GbaEmulator->Cheats().RemoveCheat(index);
	}

	return m_Emulator->RemoveGamesharkCode(index);
}

bool Application::SetCheatEnabled(size_t index, bool enabled)
{
	if (m_GbaEmulator)
	{
		return m_GbaEmulator->Cheats().SetCheatEnabled(index, enabled);
	}

	return m_Emulator->SetGamesharkCodeEnabled(index, enabled);
}

Gba::CheatSeeds Application::GbaCheatSeedsBefore(size_t index) const
{
	return m_GbaEmulator ? m_GbaEmulator->Cheats().SeedsBefore(index) : Gba::CheatSeeds{};
}

void Application::StartGbaThread()
{
	m_GbaThread = std::jthread([this](std::stop_token stop)
	{
		using namespace std::chrono;
		const duration<double> frame_time(Gba::Ppu::CyclesPerFrame / 16777216.0);
		FrameTimer timer;
		auto deadline = steady_clock::now();
		// When the game first changed its save since the file was written.
		std::optional<steady_clock::time_point> save_changed;
		auto vps_start = steady_clock::now();
		int vps = 0, frame_count = 0;
		int frames_since_rewind_state = 0;
		std::vector<int16_t> samples;
		// The thread starts again after a state load, so a paused game shows the loaded picture once
		bool shown_paused_frame = false;
		while (!stop.stop_requested())
		{
			// Read each frame, so a speed change applies straight away
			const auto period = duration_cast<steady_clock::duration>(frame_time / m_GbaSpeed.load());

			// Paused, nothing runs, rewind included as on the Game Boy. Carry on from now, not the missed frames.
			if (m_GbaPaused)
			{
				if (!shown_paused_frame)
				{
					m_GbaFrame.store(std::make_shared<GbaFrame>(m_GbaEmulator->GetDisplay(),
						m_GbaEmulator->GetPC(), true, m_GbaEmulator->IsBlocked(), vps));
					shown_paused_frame = true;
				}

				std::this_thread::sleep_for(10ms);
				deadline = steady_clock::now();
				vps_start = steady_clock::now();
				frame_count = 0;
				continue;
			}

			// While rewinding, nothing runs and each step goes back one state, at the speed the states were taken.
			// With none left, wait a frame rather than spin
			if (m_GbaRewinding)
			{
				frames_since_rewind_state = 0;
				const int frames = StepGbaRewind() ? CgbEmulator::RewindFrameInterval : 1;
				m_GbaFrame.store(std::make_shared<GbaFrame>(m_GbaEmulator->GetDisplay(),
					m_GbaEmulator->GetPC(), true, m_GbaEmulator->IsBlocked(), vps));

				deadline += period * frames;
				timer.SleepUntil(deadline);
				if (steady_clock::now() > deadline + period) deadline = steady_clock::now();
				continue;
			}

			m_GbaEmulator->SetKeys(m_GbaKeys.load());
			const bool running = m_GbaEmulator->RunUntilVBlank();

			// Take the frame's sound even when it isn't played, so the core
			// doesn't hold on to it.
			samples.clear();
			m_GbaEmulator->TakeSamples(samples);
			SoundOutput->PlayGbaFrame(samples, m_GbaSpeed.load());

			++frame_count;
			const duration<double> vps_elapsed = steady_clock::now() - vps_start;
			if (vps_elapsed.count() >= 1)
			{
				vps = int(frame_count / vps_elapsed.count());
				frame_count = 0;
				vps_start = steady_clock::now();
			}

			// Only publish snapshots. The next scanline can change the core's buffer.
			m_GbaFrame.store(std::make_shared<GbaFrame>(m_GbaEmulator->GetDisplay(),
				m_GbaEmulator->GetPC(), running, m_GbaEmulator->IsBlocked(), vps));

			// A game saves over several frames, so wait a second after the
			// first change for it to finish before writing the file.
			if (m_GbaEmulator->SaveChanged())
			{
				if (!save_changed) save_changed = steady_clock::now();
				if (steady_clock::now() - *save_changed >= seconds(1))
				{
					WriteGbaSave();
					save_changed.reset();
				}
			}
			if (!running) break;

			// States are taken at VBlank, so each one holds a whole picture
			if (++frames_since_rewind_state >= CgbEmulator::RewindFrameInterval)
			{
				CaptureGbaRewindState();
				frames_since_rewind_state = 0;
			}

			deadline += period;
			timer.SleepUntil(deadline);
			if (steady_clock::now() > deadline + period) deadline = steady_clock::now();
		}
	});
}

void Application::CaptureGbaRewindState()
{
	std::ostringstream state(std::ios::binary);
	m_GbaEmulator->SaveState(state);

	const std::string& data = state.str();
	m_GbaRewind.Push(std::vector<uint8_t>(data.begin(), data.end()));
}

bool Application::StepGbaRewind()
{
	std::vector<uint8_t> data;
	if (!m_GbaRewind.Pop(data))
	{
		return false;
	}

	try
	{
		std::istringstream state(std::string(data.begin(), data.end()), std::ios::binary);
		m_GbaEmulator->LoadState(state);
	}
	catch (const std::exception& ex)
	{
		// The core is left as it was, so carry on from there
		Logger::Error(std::string("Unable to rewind the GBA: ") + ex.what());
		m_GbaRewind.Clear();
		return false;
	}

	// Drop the sound from before the state, so it doesn't play when the game carries on
	std::vector<int16_t> samples;
	m_GbaEmulator->TakeSamples(samples);
	return true;
}

void Application::RestartGba()
{
	if (!m_GbaEmulator) return;
	m_GbaThread = {}; // Request stop and join before resetting the core.
	m_GbaFrame.store(nullptr);
	m_GbaEmulator->Restart();
	m_GbaRewind.Clear();
	// Restarting plays the game, as on the Game Boy
	m_GbaPaused = false;
	StartGbaThread();
}

bool Application::IsGamePaused() const
{
	return HasGbaRom() ? IsGbaPaused() : m_Emulator->IsPaused();
}

void Application::SetGamePaused(bool paused)
{
	HasGbaRom() ? SetGbaPaused(paused) : m_Emulator->Pause(paused);
}

void Application::StopEmulator()
{
	// It holds the running game, so let go before the game stops
	if (m_SaveStateWindow != nullptr)
	{
		m_SaveStateWindow->Close();
	}

	m_GbaThread = {};
	WriteGbaSave();
	SaveGbaCheats();
	m_GbaFrame.store(nullptr);
	m_GbaEmulator.reset();
	m_GbaRewind.Clear();
	m_GbaPaused = false;

	// The cheats window edits the running game's cheats, so close it with the game
	if (CheatsWindow != nullptr)
	{
		CheatsWindow->Destroy();
	}

	// Each game has a thread, which has to be joined even if the game stopped by itself
	if (!m_EmulatorThread.joinable())
	{
		return;
	}

	m_Emulator->Stop();
	m_EmulatorThread.join();
	m_GameFailed = false;

	Logger::Info("Emulator stopped");

	// Calculate play time
	auto end_time = std::chrono::high_resolution_clock::now();
	int play_time_minutes = std::chrono::duration_cast<std::chrono::minutes>(end_time - CurrentTimeStamp).count();

	// Set last played date
	std::string today_date = getISODateTime();

	// Find the game profile entry
	bool found_entry = false;
	for (auto& profileData : ProfileDataList.gameData)
	{
		if (profileData.checksum == Checksum)
		{
			profileData.totalPlayTimeMinutes += play_time_minutes;
			profileData.lastPlayed = today_date;
			found_entry = true;
			break;
		}
	}

	// If we don't find a profile entry then add one
	if (!found_entry)
	{
		ProfileGameData new_data;
		new_data.filename = CurrentFilename;
		new_data.totalPlayTimeMinutes += play_time_minutes;
		new_data.lastPlayed = today_date;
		new_data.checksum = Checksum;

		ProfileDataList.gameData.push_back(new_data);
	}

	// Update the cheats
	for (auto& profileData : ProfileDataList.gameData)
	{
		if (profileData.checksum == Checksum)
		{
			profileData.cheats = ToProfileCheats(m_Emulator->GetGamesharkCodes());
			break;
		}
	}

	// Save profile
	SaveProfile("profile.json", ProfileDataList);
}

void Application::Run(const std::filesystem::path& rom)
{
	m_Emulator = std::make_unique<CgbEmulator>(m_DisplayOutput.get(), SoundOutput.get(), m_NetworkOutput.get());

	if (!rom.empty())
	{
		m_MainWindow->OpenRom(rom);
	}

	// UI runs on main thread
	while (m_Running)
	{
		MSG msg = {};
		if (PeekMessage(&msg, NULL, 0, 0, PM_REMOVE))
		{
			if (msg.message == WM_QUIT)
			{
				m_Running = false;
			}

			// Let the controls window capture keys and handle Tab, Enter and Esc
			if (m_ControlsWindow != nullptr && m_ControlsWindow->HandleDialogMessage(&msg))
			{
				continue;
			}

			// Let the save state window handle Tab, Enter and Esc
			if (m_SaveStateWindow != nullptr && m_SaveStateWindow->HandleDialogMessage(&msg))
			{
				continue;
			}

			// Let the cheats window handle Tab, Enter and Esc
			if (CheatsWindow != nullptr && CheatsWindow->HandleDialogMessage(&msg))
			{
				continue;
			}

			// Let the tile data window handle Tab and Esc
			if (m_TileWindow != nullptr && m_TileWindow->HandleDialogMessage(&msg))
			{
				continue;
			}

			// Let the tile map window handle Tab and Esc
			if (m_TileMapWindow != nullptr && m_TileMapWindow->HandleDialogMessage(&msg))
			{
				continue;
			}

			// Let the OAM window handle Tab and Esc
			if (m_OamWindow != nullptr && m_OamWindow->HandleDialogMessage(&msg))
			{
				continue;
			}

			// Let the memory window handle Tab and Esc
			if (m_MemoryWindow != nullptr && m_MemoryWindow->HandleDialogMessage(&msg))
			{
				continue;
			}

			// Let the debugger window handle its keys, Tab and Esc
			if (m_DebuggerWindow != nullptr && m_DebuggerWindow->HandleDialogMessage(&msg))
			{
				continue;
			}

			// Let the properties window handle Tab and Esc
			if (m_PropertiesWindow != nullptr && m_PropertiesWindow->HandleDialogMessage(&msg))
			{
				continue;
			}

			// Let the link play window handle Tab, Enter and Esc
			if (m_LinkPlayWindow != nullptr && m_LinkPlayWindow->HandleDialogMessage(&msg))
			{
				continue;
			}

			TranslateMessage(&msg);
			DispatchMessageW(&msg);
		}
		else
		{
			// Apply shader
			m_RenderShader->Use();

			if (m_Emulator->IsRunning())
			{
				// Update main window
				m_MainWindow->Update();

				// Control audio playback speed
				if (m_Emulator->GetFPS() < 60)
				{
					float playback_ratio = m_Emulator->GetFPS() / 60.0f;
					SoundOutput->SetFrequencyRatio(playback_ratio);
				}
				else
				{
					SoundOutput->SetFrequencyRatio(1.0f);
				}

				// Tile data window
				if (m_TileWindow != nullptr)
				{
					m_TileWindow->Update();
				}

				// Tile map window
				if (m_TileMapWindow != nullptr)
				{
					m_TileMapWindow->Update();
				}

				// OAM window
				if (m_OamWindow != nullptr)
				{
					m_OamWindow->Update();
				}

				// Memory window
				if (m_MemoryWindow != nullptr)
				{
					m_MemoryWindow->Update();
				}

				PollController();
			}
			else
			{
				m_MainWindow->Update();
				if (HasGbaRom())
				{
					PollController();
				}
			}

			// The debugger shows when the game has closed too
			if (m_DebuggerWindow != nullptr)
			{
				m_DebuggerWindow->Update();
			}
		}
	}

	this->StopEmulator();
}

void Application::SetKeyboardButton(size_t button, bool state)
{
	m_KeyboardButtons[button] = state;
	UpdateJoypad();
}

void Application::OnKeyboardKey(UINT virtual_key_code, bool state)
{
	for (size_t i = 0; i < JoypadButtonCount; ++i)
	{
		if (AppSettings.keyboard_buttons[i] != 0 && AppSettings.keyboard_buttons[i] == static_cast<int>(virtual_key_code))
		{
			SetKeyboardButton(i, state);
		}
	}

	const int rewind = AppSettings.keyboard_hotkeys[static_cast<size_t>(Hotkey::Rewind)];
	if (rewind != 0 && rewind == static_cast<int>(virtual_key_code))
	{
		m_KeyboardRewind = state;
		UpdateRewind();
	}
}

void Application::ReleaseKeyboardButtons()
{
	m_KeyboardButtons = {};
	UpdateJoypad();

	m_KeyboardRewind = false;
	UpdateRewind();
}

void Application::UpdateRewind()
{
	const bool rewinding = m_KeyboardRewind || m_ControllerRewind;
	m_GbaRewinding = rewinding;
	if (m_Emulator != nullptr)
	{
		m_Emulator->SetRewinding(rewinding);
	}
}

void Application::ShowControlsWindow()
{
	if (m_ControlsWindow == nullptr)
	{
		m_ControlsWindow = std::make_unique<ControlsWindow>(this);
	}

	m_ControlsWindow->Show(m_MainWindow->GetHwnd());
}

void Application::ShowSaveStateWindow(SaveStateMode mode, const std::filesystem::path& rom_path)
{
	if (m_SaveStateWindow == nullptr)
	{
		m_SaveStateWindow = std::make_unique<SaveStateWindow>(this);
	}

	m_SaveStateWindow->Show(mode, rom_path);
}

void Application::PollController()
{
	// The controls window reads the controller itself while it is open, so presses there don't reach the game
	const bool controls_open = m_ControlsWindow != nullptr && m_ControlsWindow->IsOpen();

	XINPUT_STATE state = {};
	if (controls_open || XInputGetState(AppSettings.controller_index, &state) != ERROR_SUCCESS)
	{
		// Release anything the controller was holding when it was unplugged
		if (m_ControllerButtons != std::array<bool, JoypadButtonCount>{})
		{
			m_ControllerButtons = {};
			UpdateJoypad();
		}

		m_ControllerHotkeys = {};
		if (m_ControllerRewind)
		{
			m_ControllerRewind = false;
			UpdateRewind();
		}

		return;
	}

	const XINPUT_GAMEPAD& pad = state.Gamepad;

	const int held = GetHeldControllerButtons(pad);

	auto is_held = [held](int binding) { return binding != 0 && (held & binding) == binding; };

	for (size_t i = 0; i < JoypadButtonCount; ++i)
	{
		m_ControllerButtons[i] = is_held(AppSettings.controller_buttons[i]);
	}

	if (AppSettings.stick_as_dpad)
	{
		const int deadzone = 32767 * AppSettings.stick_deadzone / 100;
		m_ControllerButtons[static_cast<size_t>(JoypadButton::Up)] |= pad.sThumbLY > deadzone;
		m_ControllerButtons[static_cast<size_t>(JoypadButton::Down)] |= pad.sThumbLY < -deadzone;
		m_ControllerButtons[static_cast<size_t>(JoypadButton::Left)] |= pad.sThumbLX < -deadzone;
		m_ControllerButtons[static_cast<size_t>(JoypadButton::Right)] |= pad.sThumbLX > deadzone;
	}

	UpdateJoypad();

	// Hotkeys fire once when their button goes down
	for (size_t i = 0; i < HotkeyCount; ++i)
	{
		bool pressed = is_held(AppSettings.controller_hotkeys[i]);
		if (pressed && !m_ControllerHotkeys[i])
		{
			m_MainWindow->RunHotkey(static_cast<Hotkey>(i));
		}

		m_ControllerHotkeys[i] = pressed;
	}

	const bool rewind = m_ControllerHotkeys[static_cast<size_t>(Hotkey::Rewind)];
	if (rewind != m_ControllerRewind)
	{
		m_ControllerRewind = rewind;
		UpdateRewind();
	}
}

void Application::UpdateJoypad()
{
	// The GBA has the Game Boy's buttons, plus L and R
	constexpr std::array<uint16_t, JoypadButtonCount> gba_keys = {
		Gba::Key::A, Gba::Key::B, Gba::Key::Start, Gba::Key::Select,
		Gba::Key::Up, Gba::Key::Down, Gba::Key::Left, Gba::Key::Right,
		Gba::Key::L, Gba::Key::R
	};
	uint16_t held = 0;
	for (size_t i = 0; i < JoypadButtonCount; ++i)
	{
		if (m_KeyboardButtons[i] || m_ControllerButtons[i])
		{
			held |= gba_keys[i];
		}
	}
	m_GbaKeys = held;

	if (m_Emulator == nullptr)
	{
		return;
	}

	// Only pass on changes, so a button held on one device isn't released by the other. L and R are GBA only
	for (size_t i = 0; i < GameBoyButtonCount; ++i)
	{
		bool pressed = m_KeyboardButtons[i] || m_ControllerButtons[i];
		if (pressed != m_JoypadButtons[i])
		{
			m_JoypadButtons[i] = pressed;
			m_Emulator->GetJoypad()->SetJoypad(static_cast<JoypadButton>(i), pressed);
		}
	}
}

void Application::Init()
{
	// Load the profile json
	ProfileDataList = ParseProfile("profile.json");

	// Load the device settings, moving them out of an older profile if needed
	AppSettings = ParseSettings("settings.json", "profile.json");

	// Render device
	m_RenderDevice = std::make_unique<Render::RenderDevice>();
	m_RenderDevice->Create();

	m_RenderShader = std::make_unique<Render::RenderShader>(m_RenderDevice.get());
	m_RenderShader->Create();
	m_RenderShader->UseLinearFiltering = AppSettings.linear_filtering;

	// Create windows
	CreateMainWindow();

	// Initialize audio
	SoundOutput = std::make_unique<XAudio2Output>();
	SoundOutput->EnableAudio = AppSettings.enable_audio;

	// Initialize network
	m_NetworkOutput = std::make_unique<WinNetworkOutput>();
	m_NetworkOutput->SetNotifyWindow(m_MainWindow->GetFrameHwnd());

	// Initialize controller
	XINPUT_STATE state;
	DWORD dwResult = XInputGetState(AppSettings.controller_index, &state);

	if (dwResult == ERROR_SUCCESS)
	{
		Logger::Info("Controller is connected");
	}
	else
	{
		Logger::Info("Controller is not connected");
	}
}

void Application::CreateMainWindow()
{
	// Window
	m_MainWindow = std::make_unique<MainWindow>();
	m_MainWindow->Create("RetroGBm", 800, 600);
}

void Application::CreateTileWindow()
{
	if (m_TileWindow == nullptr)
	{
		m_TileWindow = std::make_unique<TileWindow>(this);
	}

	if (m_TileWindow->IsOpen())
	{
		m_TileWindow->Focus();
	}
	else
	{
		m_TileWindow->Create();
	}
}

void Application::CloseTileWindow()
{
	m_TileWindow.reset();
	m_TileWindow = nullptr;
}

void Application::CreateTileMapWindow()
{
	if (m_TileMapWindow == nullptr)
	{
		m_TileMapWindow = std::make_unique<TileMapWindow>(this);
	}

	if (m_TileMapWindow->IsOpen())
	{
		m_TileMapWindow->Focus();
	}
	else
	{
		m_TileMapWindow->Create();
	}
}

void Application::CloseTileMapWindow()
{
	m_TileMapWindow.reset();
}

void Application::CreateOamWindow()
{
	if (m_OamWindow == nullptr)
	{
		m_OamWindow = std::make_unique<OamWindow>(this);
	}

	if (m_OamWindow->IsOpen())
	{
		m_OamWindow->Focus();
	}
	else
	{
		m_OamWindow->Create();
	}
}

void Application::CloseOamWindow()
{
	m_OamWindow.reset();
}

void Application::CreateMemoryWindow()
{
	if (m_MemoryWindow == nullptr)
	{
		m_MemoryWindow = std::make_unique<MemoryWindow>(this);
	}

	if (m_MemoryWindow->IsOpen())
	{
		m_MemoryWindow->Focus();
	}
	else
	{
		m_MemoryWindow->Create();
	}
}

void Application::CloseMemoryWindow()
{
	m_MemoryWindow.reset();
}

void Application::CreateDebuggerWindow()
{
	if (m_DebuggerWindow == nullptr)
	{
		m_DebuggerWindow = std::make_unique<DebuggerWindow>(this);
	}

	if (m_DebuggerWindow->IsOpen())
	{
		m_DebuggerWindow->Focus();
	}
	else
	{
		m_DebuggerWindow->Create();
	}
}

void Application::CloseDebuggerWindow()
{
	m_DebuggerWindow.reset();
}

void Application::ShowTileInTileWindow(int bank, int tile)
{
	CreateTileWindow();
	m_MainWindow->ToggleTileWindowMenuItem(true);
	m_TileWindow->SelectTile(bank, tile);
}

void Application::ShowPropertiesWindow(const std::filesystem::path& rom_path)
{
	if (m_PropertiesWindow == nullptr)
	{
		m_PropertiesWindow = std::make_unique<PropertiesWindow>(this);
	}

	m_PropertiesWindow->Show(rom_path);
}

bool Application::IsFavourite(const std::filesystem::path& rom_path) const
{
	for (const auto& game : ProfileDataList.gameData)
	{
		if (rom_path.filename() == std::filesystem::path(game.filename))
		{
			return game.favourite;
		}
	}

	return false;
}

void Application::ToggleFavourite(const std::filesystem::path& rom_path)
{
	ProfileGameData* entry = nullptr;
	for (auto& game : ProfileDataList.gameData)
	{
		if (rom_path.filename() == std::filesystem::path(game.filename))
		{
			entry = &game;
			break;
		}
	}

	// A game that has never been played has no entry yet. Give it the checksum, as playing it looks the entry up by checksum
	if (entry == nullptr)
	{
		ProfileGameData new_data;
		new_data.filename = rom_path.filename().string();

		try
		{
			new_data.checksum = hashpp::get::getFileHash(hashpp::ALGORITHMS::SHA2_256, rom_path.string()).getString();
		}
		catch (const std::exception& e)
		{
			Logger::Warning("Could not hash " + new_data.filename + ": " + e.what());
		}

		ProfileDataList.gameData.push_back(new_data);
		entry = &ProfileDataList.gameData.back();
	}

	entry->favourite = !entry->favourite;
	SaveProfile("profile.json", ProfileDataList);
}

void Application::ShowLinkPlayWindow()
{
	if (m_LinkPlayWindow == nullptr)
	{
		m_LinkPlayWindow = std::make_unique<LinkPlayWindow>(this);
	}

	m_LinkPlayWindow->Show();
}

std::filesystem::path Application::GetSaveStateFolder(const std::filesystem::path& rom_path)
{
	return std::filesystem::path("SaveStates") / rom_path.filename();
}

bool Application::SaveState(const std::string& path)
{
	std::error_code error;
	std::filesystem::create_directories(std::filesystem::path(path).parent_path(), error);

	bool saved = false;
	if (HasGbaRom())
	{
		// The core belongs to the GBA thread while it runs.
		m_GbaThread = {};
		saved = m_GbaEmulator->SaveStateFile(path);
		if (!saved)
		{
			Logger::Error("Failed to write GBA save state: " + path);
		}
		StartGbaThread();
	}
	else if (m_Emulator->IsRunning())
	{
		try
		{
			m_Emulator->SaveState(path);
			saved = true;
		}
		catch (const std::exception& ex)
		{
			Logger::Error(ex.what());
		}
	}

	if (!saved)
	{
		MessageBoxA(GetActiveWindow(), "Unable to write the save state", "Error", MB_OK | MB_ICONERROR);
	}

	return saved;
}

bool Application::LoadState(const std::string& path)
{
	bool loaded = false;
	std::string error;
	if (HasGbaRom())
	{
		m_GbaThread = {};
		try
		{
			m_GbaEmulator->LoadStateFile(path);
			m_GbaRewind.Clear();
			loaded = true;
		}
		catch (const std::exception& ex)
		{
			error = ex.what();
		}
		// A stopped game runs again from the state.
		StartGbaThread();
	}
	else if (m_Emulator->IsRunning())
	{
		try
		{
			m_Emulator->LoadState(path);
			loaded = true;
		}
		catch (const std::exception& ex)
		{
			error = ex.what();
		}
	}

	if (!loaded)
	{
		MessageBoxA(GetActiveWindow(), error.c_str(), "Error", MB_OK | MB_ICONERROR);
	}

	return loaded;
}

void Application::SetDefaultCheatCodes()
{
	std::map<std::string, std::vector<CheatCode>> default_codes;

	// Pokemon Crystal
	default_codes["fdcc3c8c43813cf8731fc037d2a6d191bac75439c34b24ba1c27526e6acdc8a2"] =
	{
		{
			"Shiny Pokemon",
			{ 
				"910730D2",
			},
		},
	};

	if (default_codes.find(Checksum) != default_codes.end())
	{
		if (m_Emulator->GetGamesharkCodes().empty())
		{
			m_Emulator->SetGamesharkCodes(default_codes[Checksum]);
		}
	}
}
