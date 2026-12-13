#pragma once

#include <istream>
#include <ostream>

class VolumeEnvelope
{
public:
	VolumeEnvelope();

    void SetRegister(int reg);
    bool IsEnabled();
    void Start();
    void Trigger();

    void Tick();
    int GetVolume();

    void SaveState(std::ostream& file) const;
    void LoadState(std::istream& file);

private:
    int m_Tick = 0;

    int m_InitialVolume = 0;
    int m_EnvelopeDirection = 0;
    int m_Sweep = 0;
    int m_Volume = 0;
    bool m_Finished = false;
};