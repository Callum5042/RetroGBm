#pragma once

#include <cstdint>
#include <fstream>

class IBus;
class Ppu;

struct DmaContext
{
	bool active;
	uint8_t byte;
	uint8_t value;
	uint8_t start_delay;
	bool oam_locked;
};

class Dma
{
	IBus* m_Bus = nullptr;
	Ppu* m_Ppu = nullptr;

public:
	Dma();
	virtual ~Dma() = default;

	void Start(uint8_t start);
	void Tick();

	void RunHDMA();
	void RunGDMA(bool previous_active);
	int TakeStallCycles() { int cycles = m_StallCycles; m_StallCycles = 0; return cycles; }

	void Reset();

	bool IsTransferring() const;

	// OAM DMA bus conflicts: while it runs, a CPU read on the bus DMA is reading from gets the
	// byte DMA is transferring instead. Returns true and that byte's source address if so.
	bool GetBusConflict(uint16_t address, uint16_t* source) const;

	uint8_t GetHDMA5() const;

	// Gameboy colour
	void StartCGB(uint8_t value);
	void SetSource(uint16_t address, uint8_t value);
	void SetDestination(uint16_t address, uint8_t value);

	// Save state
	void SaveState(std::ostream& file);
	void LoadState(std::istream& file, int version);

private:
	void TransferBlock();
	int m_StallCycles = 0;
	DmaContext context = {};

	// Gameboy colour
	uint16_t m_Source = 0;
	uint16_t m_Destination = 0;

	// HDMA
	bool m_Active = false;
	bool m_HBlankMode;
	uint16_t m_Length;
	uint8_t m_LengthStart;

	uint16_t m_DmaSrc;
	uint16_t m_DmaDest;
};
