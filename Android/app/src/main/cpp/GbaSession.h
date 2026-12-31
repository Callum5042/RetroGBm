#pragma once

#include <GbaCore/GbaEmulator.h>
#include <RetroGBm/IDisplayOutput.h>
#include <RetroGBm/RewindBuffer.h>

#include "GbaAudio.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

// Runs a GBA game for the Android app. Kotlin's emulator thread calls Tick in
// a loop, as it does for the Game Boy core, so each Tick runs one frame, draws
// it and then waits until the next frame is due. The other calls come from the
// UI thread.
class GbaSession
{
public:
    explicit GbaSession(IDisplayOutput* display);
    ~GbaSession();

    // Load the game, and its save from save_path if the file is there. False
    // when the ROM is too small or too large to be a GBA game.
    bool LoadRom(std::vector<uint8_t> rom, std::filesystem::path save_path);

    void Tick();
    void Stop();
    bool IsRunning() const { return m_Running; }
    bool BatteryWriteFailed() const { return m_BatteryWriteFailed; }
    void Pause(bool pause);
    void Restart();

    // Save state files, as the Windows app writes them. False if the file
    // can't be written.
    bool SaveState(const std::filesystem::path& path);
    // Throws Gba::State::InvalidState, with a message for the player, if the
    // file can't be loaded. The game then carries on as it was.
    void LoadState(const std::filesystem::path& path);

    // While rewinding, nothing runs and each Tick goes back one state of the
    // last 10 seconds, as the Game Boy core rewinds.
    void SetRewinding(bool rewinding) { m_Rewinding = rewinding; }

    void SetAudioEnabled(bool enabled) { m_Audio.SetEnabled(enabled); }

    // A button by its Kotlin JoyPadButton code. 8 and 9 are L and R.
    void SetButton(int button, bool pressed);
    // How long each frame takes, as a multiple of the GBA's own frame time,
    // so 0.5 runs twice as fast.
    void SetFrameTimeMultiplier(float multiplier) { m_FrameTimeMultiplier = multiplier; }

    // GameShark and Action Replay cheats. They lock themselves, so the UI
    // thread can change them while the game runs.
    Gba::CheatEngine& Cheats() { return m_Emulator.Cheats(); }

    const std::string& Title() const { return m_Title; }
    std::vector<uint32_t> Pixels() const;

private:
    // Call with m_Mutex held.
    void WriteSave();
    // Call these with m_Mutex held.
    void CaptureRewindState();
    // Loads the newest state off the history, false when there are none left.
    bool StepRewind();
    void LogSpeed(std::chrono::steady_clock::duration run_time, std::chrono::steady_clock::duration frame_time);

    IDisplayOutput* m_Display;
    GbaAudio m_Audio;

    // Guards the emulator between the emulator thread and the UI thread.
    mutable std::mutex m_Mutex;
    Gba::GbaEmulator m_Emulator;
    std::filesystem::path m_SavePath;
    std::string m_Title;
    // When the game first changed its save since the file was written.
    std::optional<std::chrono::steady_clock::time_point> m_SaveChanged;

    std::atomic<bool> m_Running = false;
    std::atomic<bool> m_BatteryWriteFailed = false;
    std::atomic<uint16_t> m_Keys = 0;
    std::atomic<float> m_FrameTimeMultiplier = 1.0f;

    // Guarded by m_Mutex.
    RewindBuffer m_Rewind;
    int m_FramesSinceRewindState = 0;
    std::atomic<bool> m_Rewinding = false;

    std::mutex m_PauseMutex;
    std::condition_variable m_PauseCondition;
    bool m_Paused = false;

    // Used only by the emulator thread.
    std::chrono::steady_clock::time_point m_Deadline;
    std::vector<int16_t> m_Samples;
    std::chrono::steady_clock::time_point m_StatsStart;
    std::chrono::steady_clock::duration m_StatsRunTime{};
    std::chrono::steady_clock::duration m_StatsFrameTime{};
    int m_StatsFrames = 0;
};
