#pragma once

#include <istream>
#include <ostream>

class PolynomialCounter
{
public:
	PolynomialCounter();

	void SetRegister(int value);
	bool Tick();

	void SaveState(std::ostream& file) const;
	void LoadState(std::istream& file);

private:
	int m_Tick = 0;
	int m_ShiftedDivisor = 0;
};