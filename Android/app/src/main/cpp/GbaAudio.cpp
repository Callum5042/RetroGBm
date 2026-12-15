#include "GbaAudio.h"

#include <GbaCore/Apu.h>
#include <GbaCore/Ppu.h>
#include <RetroGBm/Logger.h>

#include <algorithm>
#include <cmath>
#include <string>

namespace
{
    constexpr int32_t Channels = 2;

    // About 549 frames of stereo samples come from each GBA frame. The
    // stream holds about five GBA frames, so a late frame doesn't cut the
    // sound out but it stays close to the picture.
    constexpr int32_t FramesPerGbaFrame = Gba::Ppu::CyclesPerFrame / Gba::Apu::CyclesPerSample + 1;
    constexpr int32_t BufferFrames = 5 * FramesPerGbaFrame;

    // How long Pause waits for the stream to finish pausing before it
    // drops what was queued.
    constexpr int64_t PauseTimeoutNanos = 100'000'000;

    // After a failed open, wait this long before trying again.
    constexpr auto RetryDelay = std::chrono::seconds(1);

    // The speeds PlayFrame resamples for. Beyond these the sound is
    // too high or low to be any use.
    constexpr double MinSpeed = 0.25;
    constexpr double MaxSpeed = 8.0;
}

GbaAudio::GbaAudio()
{
    std::lock_guard lock(m_Mutex);
    Open();
}

GbaAudio::~GbaAudio()
{
    std::lock_guard lock(m_Mutex);
    Close();
}

void GbaAudio::PlayFrame(std::span<const int16_t> input, float speed)
{
    std::lock_guard lock(m_Mutex);
    if (!Playing()) return;

    Resample(input, speed);
    const std::span<const int16_t> samples = m_Resampled;
    const auto frames = static_cast<int32_t>(samples.size() / Channels);
    if (frames == 0) return;
    if (m_Stream == nullptr)
    {
        if (std::chrono::steady_clock::now() < m_RetryAt || !Open()) return;
    }

    // The writes don't wait, so once the stream's buffer is full the rest
    // of the frame is dropped. Some phones play nothing until the buffer
    // has filled once, so it has to be allowed to fill.
    const int64_t queued = AAudioStream_getFramesWritten(m_Stream) - AAudioStream_getFramesRead(m_Stream);

    // The queue ran dry, at the start or after the emulation fell behind,
    // so a frame of silence ahead of this one keeps the next late frame
    // from cutting out.
    bool ok = true;
    if (queued <= 0)
    {
        m_Silence.assign(samples.size(), 0);
        ok = Write(m_Silence.data(), frames);
    }
    if (ok) ok = Write(samples.data(), frames);

    if (!ok)
    {
        // Headphones were unplugged or the output changed, so open a
        // stream on the new device for the next frame.
        Close();
        Open();
    }
}

void GbaAudio::Pause(bool pause)
{
    std::lock_guard lock(m_Mutex);
    const bool was_playing = Playing();
    m_Paused = pause;
    PlayingChanged(was_playing);
}

void GbaAudio::SetEnabled(bool enabled)
{
    std::lock_guard lock(m_Mutex);
    const bool was_playing = Playing();
    m_Enabled = enabled;
    PlayingChanged(was_playing);
}

void GbaAudio::PlayingChanged(bool was_playing)
{
    if (Playing() == was_playing || m_Stream == nullptr) return;

    if (!Playing())
    {
        // Drop what was queued, so the sound doesn't come back old. A
        // stream can only be flushed once it has finished pausing.
        AAudioStream_requestPause(m_Stream);
        aaudio_stream_state_t state = AAUDIO_STREAM_STATE_PAUSING;
        AAudioStream_waitForStateChange(m_Stream, AAUDIO_STREAM_STATE_PAUSING, &state, PauseTimeoutNanos);
        if (state == AAUDIO_STREAM_STATE_PAUSED) AAudioStream_requestFlush(m_Stream);
    }
    else
    {
        AAudioStream_requestStart(m_Stream);
    }
}

void GbaAudio::Stop()
{
    std::lock_guard lock(m_Mutex);
    m_Paused = true;
    Close();
}

bool GbaAudio::Open()
{
    m_RetryAt = std::chrono::steady_clock::now() + RetryDelay;

    AAudioStreamBuilder* builder = nullptr;
    aaudio_result_t result = AAudio_createStreamBuilder(&builder);
    if (result != AAUDIO_OK)
    {
        Logger::Error(std::string("GBA sound: no AAudio stream builder: ") + AAudio_convertResultToText(result));
        return false;
    }

    AAudioStreamBuilder_setDirection(builder, AAUDIO_DIRECTION_OUTPUT);
    AAudioStreamBuilder_setFormat(builder, AAUDIO_FORMAT_PCM_I16);
    AAudioStreamBuilder_setChannelCount(builder, Channels);
    // AAudio converts to the device's own rate
    AAudioStreamBuilder_setSampleRate(builder, Gba::Apu::SampleRate);
    AAudioStreamBuilder_setBufferCapacityInFrames(builder, BufferFrames);
    AAudioStreamBuilder_setUsage(builder, AAUDIO_USAGE_GAME);
    AAudioStreamBuilder_setContentType(builder, AAUDIO_CONTENT_TYPE_MUSIC);

    result = AAudioStreamBuilder_openStream(builder, &m_Stream);
    AAudioStreamBuilder_delete(builder);
    if (result != AAUDIO_OK)
    {
        Logger::Error(std::string("GBA sound: failed to open an AAudio stream: ") + AAudio_convertResultToText(result));
        m_Stream = nullptr;
        return false;
    }

    if (AAudioStream_getSampleRate(m_Stream) != Gba::Apu::SampleRate || AAudioStream_getFormat(m_Stream) != AAUDIO_FORMAT_PCM_I16
        || AAudioStream_getChannelCount(m_Stream) != Channels)
    {
        Logger::Error("GBA sound: the AAudio stream isn't 16-bit stereo at " + std::to_string(Gba::Apu::SampleRate) + " Hz");
        Close();
        return false;
    }

    // Let the whole capacity fill
    AAudioStream_setBufferSizeInFrames(m_Stream, AAudioStream_getBufferCapacityInFrames(m_Stream));

    if (Playing())
    {
        result = AAudioStream_requestStart(m_Stream);
        if (result != AAUDIO_OK)
        {
            Logger::Error(std::string("GBA sound: failed to start the AAudio stream: ") + AAudio_convertResultToText(result));
            Close();
            return false;
        }
    }
    return true;
}

void GbaAudio::Close()
{
    if (m_Stream == nullptr) return;
    AAudioStream_close(m_Stream);
    m_Stream = nullptr;
}

void GbaAudio::Resample(std::span<const int16_t> samples, float speed)
{
    const size_t frames = samples.size() / Channels;
    if (frames == 0 || speed == 1.0f)
    {
        m_Resampled.assign(samples.begin(), samples.begin() + frames * Channels);
        if (frames > 0) m_Last = { samples[2 * frames - 2], samples[2 * frames - 1] };
        m_Position = 0;
        return;
    }

    // Each output sample steps speed samples through the input, between
    // the two either side by linear interpolation. Index 0 is the previous
    // frame's last sample and 1 to frames are this frame's.
    const double step = std::clamp(static_cast<double>(speed), MinSpeed, MaxSpeed);
    const auto at = [&](size_t index, int channel) -> double
    {
        return index == 0 ? m_Last[channel] : samples[(index - 1) * Channels + channel];
    };

    m_Resampled.clear();
    double position = m_Position;
    for (; position < static_cast<double>(frames); position += step)
    {
        const auto index = static_cast<size_t>(position);
        const double fraction = position - static_cast<double>(index);
        for (int channel = 0; channel < Channels; ++channel)
        {
            const double value = at(index, channel) + (at(index + 1, channel) - at(index, channel)) * fraction;
            m_Resampled.push_back(static_cast<int16_t>(std::lround(value)));
        }
    }

    m_Position = position - static_cast<double>(frames);
    m_Last = { samples[2 * frames - 2], samples[2 * frames - 1] };
}

bool GbaAudio::Write(const int16_t* samples, int32_t frames)
{
    const aaudio_result_t result = AAudioStream_write(m_Stream, samples, frames, 0);
    if (result < 0)
    {
        Logger::Error(std::string("GBA sound: AAudio write failed: ") + AAudio_convertResultToText(result));
        return false;
    }
    return true;
}
