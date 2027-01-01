#include "GbaSession.h"

#include <GbaCore/Cartridge/CartridgeHeader.h>
#include <GbaCore/Display.h>
#include <GbaCore/Keypad.h>
#include <GbaCore/Ppu.h>
#include <RetroGBm/CgbEmulator.h>
#include <RetroGBm/Logger.h>

#include <array>
#include <cstdio>
#include <sstream>
#include <thread>

using namespace std::chrono;

namespace
{
    // The GBA runs its CPU at 2^24 Hz, which makes a frame about 16.7 ms.
    const duration<double> FrameTime(Gba::Ppu::CyclesPerFrame / 16777216.0);

    // How often the frame rate goes to the log, for checking a phone keeps up.
    constexpr seconds StatsPeriod(10);

    // In Kotlin JoyPadButton order: A, B, Start, Select, Up, Down, Left, Right,
    // then L and R, which the Game Boy doesn't have.
    constexpr std::array<uint16_t, 10> Keys = {
        Gba::Key::A, Gba::Key::B, Gba::Key::Start, Gba::Key::Select,
        Gba::Key::Up, Gba::Key::Down, Gba::Key::Left, Gba::Key::Right,
        Gba::Key::L, Gba::Key::R,
    };
}

GbaSession::GbaSession(IDisplayOutput* display) : m_Display(display),
    m_Rewind(CgbEmulator::RewindSeconds * 60 / CgbEmulator::RewindFrameInterval, CgbEmulator::RewindMaxBytes)
{
}

GbaSession::~GbaSession()
{
    std::lock_guard lock(m_Mutex);
    WriteSave();
}

bool GbaSession::LoadRom(std::vector<uint8_t> rom, std::filesystem::path save_path)
{
    std::lock_guard lock(m_Mutex);

    if (const auto header = Gba::ReadCartridgeHeader(rom))
    {
        m_Title = header->title;
    }

    if (!m_Emulator.LoadRom(std::move(rom)))
    {
        Logger::Error("Not a GBA ROM: " + save_path.filename().string());
        return false;
    }

    m_SavePath = std::move(save_path);
    if (m_Emulator.LoadSaveFile(m_SavePath))
    {
        Logger::Info("Loaded GBA save: " + m_SavePath.string());
    }

    m_Rewind.Clear();
    m_FramesSinceRewindState = 0;
    m_Deadline = steady_clock::now();
    m_StatsStart = m_Deadline;
    m_Running = true;
    return true;
}

void GbaSession::Tick()
{
    {
        // Wait outside m_Mutex so the UI thread isn't blocked while paused
        std::unique_lock pause_lock(m_PauseMutex);
        if (m_Paused)
        {
            m_PauseCondition.wait_for(pause_lock, 100ms, [this] { return !m_Paused || !m_Running; });
            if (m_Paused) return;
        }
    }

    // Frame times until the next Tick
    int frames = 1;
    bool rewinding = false;
    const auto start = steady_clock::now();
    steady_clock::duration run_time{};
    {
        std::lock_guard lock(m_Mutex);
        if (!m_Running) return;

        // Go back at the speed the states were taken. With none left, wait a
        // frame rather than spin.
        rewinding = m_Rewinding;
        if (rewinding)
        {
            m_FramesSinceRewindState = 0;
            if (StepRewind()) frames = CgbEmulator::RewindFrameInterval;
        }
        else
        {
            m_Emulator.SetKeys(m_Keys);
            if (!m_Emulator.RunUntilVBlank())
            {
                // The game reached something the core can't run yet
                Logger::Error("GBA core stopped at PC " + std::to_string(m_Emulator.GetPC()));
                m_Running = false;
            }

            // Take the frame's sound even when it isn't played, so the core
            // doesn't hold on to it.
            m_Samples.clear();
            m_Emulator.TakeSamples(m_Samples);

            // A game saves over several frames, so wait a second after the first
            // change for it to finish before writing the file.
            if (m_Emulator.SaveChanged())
            {
                if (!m_SaveChanged) m_SaveChanged = steady_clock::now();
                if (!m_Running || steady_clock::now() - *m_SaveChanged >= 1s) WriteSave();
            }

            // States are taken at VBlank, so each one holds a whole picture
            if (m_Running && ++m_FramesSinceRewindState >= CgbEmulator::RewindFrameInterval)
            {
                CaptureRewindState();
                m_FramesSinceRewindState = 0;
            }
        }
        run_time = steady_clock::now() - start;

        // Draw takes a snapshot before returning. Keep the core pixels protected
        // until then instead of allocating a full-size vector on every GBA tick.
        m_Display->Draw(const_cast<uint32_t*>(m_Emulator.GetDisplay().pixels.data()),
                        Gba::Display::Width, Gba::Display::Height);
    }

    const float multiplier = m_FrameTimeMultiplier;
    if (!rewinding)
    {
        // The multiplier is frame time, so 0.5 makes sound twice as fast. As
        // fast as the phone can (0 or less) has no speed to follow.
        m_Audio.PlayFrame(m_Samples, multiplier > 0 ? 1.0f / multiplier : 1.0f);
        LogSpeed(run_time, steady_clock::now() - start);
    }

    // A multiplier of 0 or less runs as fast as the phone can, but rewinding
    // keeps to the GBA's speed so it can be followed.
    const float pace = multiplier > 0 ? multiplier : (rewinding ? 1.0f : 0.0f);
    if (pace <= 0) return;

    const auto period = duration_cast<steady_clock::duration>(FrameTime * pace);
    m_Deadline += period * frames;
    std::this_thread::sleep_until(m_Deadline);

    // After a pause or a slow frame, start timing again rather than racing to catch up
    if (steady_clock::now() > m_Deadline + period) m_Deadline = steady_clock::now();
}

void GbaSession::Stop()
{
    {
        std::lock_guard lock(m_Mutex);
        m_Running = false;
        WriteSave();
    }
    m_PauseCondition.notify_all();
    m_Audio.Stop();
}

void GbaSession::Pause(bool pause)
{
    {
        std::lock_guard pause_lock(m_PauseMutex);
        m_Paused = pause;
    }
    m_PauseCondition.notify_all();
    m_Audio.Pause(pause);

    // Android can close a paused app without warning, so keep the save on disk
    if (pause)
    {
        std::lock_guard lock(m_Mutex);
        WriteSave();
    }
}

void GbaSession::Restart()
{
    std::lock_guard lock(m_Mutex);
    m_Emulator.Restart();
    m_Rewind.Clear();
    m_FramesSinceRewindState = 0;
}

bool GbaSession::SaveState(const std::filesystem::path& path)
{
    std::lock_guard lock(m_Mutex);
    return m_Emulator.SaveStateFile(path);
}

void GbaSession::LoadState(const std::filesystem::path& path)
{
    std::lock_guard lock(m_Mutex);
    m_Emulator.LoadStateFile(path);
    m_Rewind.Clear();
    m_FramesSinceRewindState = 0;
}

void GbaSession::SetButton(int button, bool pressed)
{
    if (button < 0 || button >= static_cast<int>(Keys.size())) return;

    const uint16_t key = Keys[button];
    if (pressed)
    {
        m_Keys |= key;
    }
    else
    {
        m_Keys &= static_cast<uint16_t>(~key);
    }
}

std::vector<uint32_t> GbaSession::Pixels() const
{
    std::lock_guard lock(m_Mutex);
    return m_Emulator.GetDisplay().pixels;
}

void GbaSession::WriteSave()
{
    m_SaveChanged.reset();
    if (m_SavePath.empty() || !m_Emulator.SaveChanged()) return;

    if (!m_Emulator.WriteSaveFile(m_SavePath))
    {
        Logger::Error("Failed to write GBA save: " + m_SavePath.string());
    }
}

void GbaSession::CaptureRewindState()
{
    std::ostringstream state(std::ios::binary);
    m_Emulator.SaveState(state);

    const std::string& data = state.str();
    m_Rewind.Push(std::vector<uint8_t>(data.begin(), data.end()));
}

bool GbaSession::StepRewind()
{
    std::vector<uint8_t> data;
    if (!m_Rewind.Pop(data)) return false;

    try
    {
        std::istringstream state(std::string(data.begin(), data.end()), std::ios::binary);
        m_Emulator.LoadState(state);
    }
    catch (const std::exception& ex)
    {
        // The core is left as it was, so carry on from there
        Logger::Error(std::string("Unable to rewind the GBA: ") + ex.what());
        m_Rewind.Clear();
        return false;
    }

    // Drop the sound from before the state, so it doesn't play when the game
    // carries on.
    m_Samples.clear();
    m_Emulator.TakeSamples(m_Samples);
    m_Samples.clear();
    return true;
}

void GbaSession::LogSpeed(steady_clock::duration run_time, steady_clock::duration frame_time)
{
    ++m_StatsFrames;
    m_StatsRunTime += run_time;
    m_StatsFrameTime += frame_time;

    const duration<double> elapsed = steady_clock::now() - m_StatsStart;
    if (elapsed < StatsPeriod) return;

    // How long a frame takes to emulate and draw, against the time it has,
    // shows how much headroom the phone has even when the frame rate is capped.
    const double fps = m_StatsFrames / elapsed.count();
    const double run_ms = duration<double, std::milli>(m_StatsRunTime).count() / m_StatsFrames;
    const double frame_ms = duration<double, std::milli>(m_StatsFrameTime).count() / m_StatsFrames;
    const double budget_ms = duration<double, std::milli>(FrameTime).count();

    char message[160];
    std::snprintf(message, sizeof(message), "GBA: %.1f frames a second, each taking %.1f ms to run and %.1f ms with drawing, of the %.1f ms it has",
        fps, run_ms, frame_ms, budget_ms);
    Logger::Info(message);

    m_StatsStart = steady_clock::now();
    m_StatsRunTime = {};
    m_StatsFrameTime = {};
    m_StatsFrames = 0;
}
