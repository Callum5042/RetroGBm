#pragma once

#include <istream>
#include <ostream>

class Lfsr
{
public:
    Lfsr();

    void Start();
    void Reset();

    int NextBit(bool width_7bit);

    void SaveState(std::ostream& file) const;
    void LoadState(std::istream& file);

private:
    int m_Value = 0;
};