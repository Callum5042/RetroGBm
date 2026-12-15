#pragma once

#include <aaudio/AAudio.h>

#include <chrono>
#include <cstdint>
#include <mutex>
#include <span>
#include <vector>

// Plays the GBA core's sound through AAudio: 16-bit stereo at the core's
// 32768 Hz. The emulator thread hands it a frame of samples at a time and
// never waits on it. Pause, SetEnabled and Stop can come from the UI thread.
class GbaAudio
{
public:
    GbaAudio();
    ~GbaAudio();

    // Queue a frame of stereo samples (left, right, left, ...). Dropped
    // when a few frames are already waiting to play.
    void PlayFrame(std::span<const int16_t> samples);
    void Pause(bool pause);
    // Enable Sound. While it's off, frames are thrown away.
    void SetEnabled(bool enabled);
    // Close the stream when the game stops. It opens again if a frame comes
    // after Pause(false).
    void Stop();

private:
    // Call these with m_Mutex held.
    bool Playing() const { return m_Enabled && !m_Paused; }
    // Pause or start the stream after Playing changed from was_playing.
    void PlayingChanged(bool was_playing);
    bool Open();
    void Close();
    // Write without waiting. False when the stream has gone, such as when
    // headphones are unplugged.
    bool Write(const int16_t* samples, int32_t frames);

    std::mutex m_Mutex;
    AAudioStream* m_Stream = nullptr;
    bool m_Paused = false;
    bool m_Enabled = true;
    // When Open may try again after it failed.
    std::chrono::steady_clock::time_point m_RetryAt;
    std::vector<int16_t> m_Silence;
};
