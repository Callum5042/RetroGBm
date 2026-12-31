#pragma once

#include <cstdint>
#include <vector>
#include <fstream>

class Ram
{
public:
	Ram();
	virtual ~Ram() = default;

	uint8_t ReadWorkRam(uint16_t address);
	void WriteWorkRam(uint16_t address, uint8_t value);

	uint8_t ReadEchoRam(uint16_t address);
	void WriteEchoRam(uint16_t address, uint8_t value);

	uint8_t ReadHighRam(uint16_t address);
	void WriteHighRam(uint16_t address, uint8_t value);

	void SetWorkRamBank(uint8_t value);
	// Selector 0 and 1 both map bank 1; FF70 still reports the written bits.
	inline uint8_t GetWorkRamBank() const { return m_Bank ? m_Bank : 1; }
	inline uint8_t GetWorkRamSelector() const { return m_Bank; }

	// Save state
	void SaveState(std::ostream& file);
	void LoadState(std::istream& file, int version);

	// All 8 work RAM banks, 4 KiB each, and the 127 bytes of high RAM, for the memory view and tests
	inline const std::vector<uint8_t>& GetWorkRam() const { return m_WorkRam; }
	inline const std::vector<uint8_t>& GetHighRam() const { return m_HighRam; }

	// Debug views: set a byte by its offset into the vectors above, whatever bank is mapped in.
	// Offsets past the end are ignored.
	inline void PokeWorkRam(size_t offset, uint8_t value) { if (offset < m_WorkRam.size()) m_WorkRam[offset] = value; }
	inline void PokeHighRam(size_t offset, uint8_t value) { if (offset < m_HighRam.size()) m_HighRam[offset] = value; }

private:
	std::vector<uint8_t> m_WorkRam;
	std::vector<uint8_t> m_HighRam;

	const uint16_t m_BaseWorkRamAddress = 0xC000;
	const uint16_t m_BaseWorkRamBankAddress = 0xD000;
	const uint16_t m_BaseHighRamAddress = 0xFF80;

	uint8_t m_Bank = 0;
};