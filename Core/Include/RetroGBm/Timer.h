#pragma once

#include <cstdint>
#include <istream>
#include <ostream>

class Cpu;

struct TimerContext
{
	uint16_t div;
	uint8_t tima;
	uint8_t tma;
	uint8_t tac;
};

class Timer
{
	Cpu* m_Cpu = nullptr;

public:
	Timer();
	Timer(Cpu* cpu);
	virtual ~Timer() = default;

	// div is the internal counter at $0100, after the boot ROM; the DIV register is its upper byte
	void Init(uint16_t div = 0xAC00);
	void Tick();

	uint8_t Read(uint16_t address);
	void Write(uint16_t address, uint8_t value);

	inline const TimerContext* GetContext() { return &m_Context; }

	// Save state
	void SaveState(std::ostream& file);
	void LoadState(std::istream& file, int version);

private:
	TimerContext m_Context = {};

	bool m_TimerHasOverflown = false;
	bool m_TimerReloading = false;
	int m_TimerOverflowTicks = 0;

	bool GetTimerInputState() const;
	void IncrementTima();
	void HandleTimerInputChange(bool previousState);
};
