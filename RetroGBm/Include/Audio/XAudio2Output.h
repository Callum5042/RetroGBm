#pragma once

#include "RetroGBm/Audio/ISoundOutput.h"

#include <xaudio2.h>

#include <array>
#include <cstdint>
#include <span>
#include <vector>

static constexpr int AudioBufferCount = 4;
static constexpr int SamplesPerBuffer = 1024;

struct AudioBuffer
{
    std::vector<uint8_t> buffer;
    bool inUse = false;
};

class XAudio2Output : public ISoundOutput, private IXAudio2VoiceCallback
{
public:
    XAudio2Output();
    virtual ~XAudio2Output();

    void Start() override;
    void Stop() override;
    void Play(int left, int right) override;

    void SetFrequencyRatio(float ratio);

    // Plays a frame of GBA sound: 16-bit stereo samples (left, right, ...)
    // at Gba::Apu::SampleRate, sped up or slowed down with the emulation.
    // Call from one thread. A frame that doesn't fit in the queue is dropped.
    void PlayGbaFrame(std::span<const int16_t> samples, double speed);

    bool EnableAudio = true;

private:
    const int BufferSize = 1024;
    const int SampleRate = 22050;

    // Audio buffer
    AudioBuffer m_RingBuffers[AudioBufferCount];
    int m_CurrentBuffer = 0;
    int m_CurrentSampleOffset = 0;

    int m_Tick = 0;
    int m_Divider = 0;

    // XAudio2
    IXAudio2* m_Audio = nullptr;
    IXAudio2MasteringVoice* m_MasteringVoice = nullptr;
    IXAudio2SourceVoice* m_SourceVoice = nullptr;

    // GBA sound has its own voice, as it comes at another rate and width.
    // Buffers are played in order, so with fewer queued than there are
    // buffers the next one is free to fill.
    static constexpr int GbaBufferCount = 6;
    static constexpr UINT32 GbaMaxQueued = 4; // About 67 ms
    IXAudio2SourceVoice* m_GbaVoice = nullptr;
    std::array<std::vector<int16_t>, GbaBufferCount> m_GbaBuffers;
    int m_GbaNextBuffer = 0;
    float m_GbaRatio = 1.0f;
    // Queue samples, or as many zeros when samples is null.
    void SubmitGba(const int16_t* samples, size_t count);

    void Initialise();

    // Inherited via IXAudio2VoiceCallback
    void __stdcall OnVoiceProcessingPassStart(UINT32 BytesRequired) override;
    void __stdcall OnVoiceProcessingPassEnd(void) override;
    void __stdcall OnStreamEnd(void) override;
    void __stdcall OnBufferStart(void* pBufferContext) override;
    void __stdcall OnBufferEnd(void* pBufferContext) override;
    void __stdcall OnLoopEnd(void* pBufferContext) override;
    void __stdcall OnVoiceError(void* pBufferContext, HRESULT Error) override;
};