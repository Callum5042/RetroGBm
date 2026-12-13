#include "RetroGBm/Pch.h"
#include "RetroGBm/Ram.h"
#include "RetroGBm/VideoState.h"
#include "RetroGBm/Logger.h"

Ram::Ram()
{
	// 32KB RAM (8 banks of 4KB)
	m_WorkRam.resize(32768);
	m_HighRam.resize(0x80);

	// Set both WRAM and HRAM to default of 0
	std::fill(m_WorkRam.begin(), m_WorkRam.end(), 0x0);
	std::fill(m_HighRam.begin(), m_HighRam.end(), 0x0);
}

uint8_t Ram::ReadWorkRam(uint16_t address)
{
	if (address >= 0xC000 && address <= 0xCFFF)
	{
		return m_WorkRam[address - 0xC000];
	}
	else if (address >= 0xD000 && address <= 0xDFFF)
	{
		// Use banking
		return m_WorkRam[(address - 0xD000) + (m_Bank * 4096)];
	}
	else
	{
		std::stringstream ss;
		ss << "Unsupported ReadWorkRam: 0x" << address;
		Logger::Warning(ss.str());

		return 0xFF;
	}
}

void Ram::WriteWorkRam(uint16_t address, uint8_t value)
{
	if (address >= 0xC000 && address <= 0xCFFF)
	{
		m_WorkRam[address - 0xC000] = value;
	}
	else if (address >= 0xD000 && address <= 0xDFFF)
	{
		// Use banking
		m_WorkRam[(address - 0xD000) + (m_Bank * 4096)] = value;
	}
	else
	{
		std::stringstream ss;
		ss << "Unsupported WriteWorkRam: 0x" << address;
		Logger::Warning(ss.str());
	}
}

uint8_t Ram::ReadEchoRam(uint16_t address)
{
	return this->ReadWorkRam(address - 0x2000);
}

void Ram::WriteEchoRam(uint16_t address, uint8_t value)
{
	return this->WriteWorkRam(address - 0x2000, value);
}

uint8_t Ram::ReadHighRam(uint16_t address)
{
	address -= m_BaseHighRamAddress;
	return m_HighRam[address];
}

void Ram::WriteHighRam(uint16_t address, uint8_t value)
{
	address -= m_BaseHighRamAddress;
	m_HighRam[address] = value;
}

void Ram::SetWorkRamBank(uint8_t value)
{
	m_Bank = value & 0b111;
	if (m_Bank == 0)
	{
		m_Bank = 1;
	}
}

void Ram::SaveState(std::ostream& file)
{
	VideoState::WriteBlock(file, m_WorkRam);
	VideoState::WriteBlock(file, m_HighRam);
	VideoState::Write(file, m_Bank);
}

void Ram::LoadState(std::istream& file, int version)
{
	// Version 2 wrote the lengths as size_t, so its width depends on the build that saved it
	if (version < 3)
	{
		VideoState::ReadBlock<size_t>(file, m_WorkRam);
		VideoState::ReadBlock<size_t>(file, m_HighRam);
	}
	else
	{
		VideoState::ReadBlock(file, m_WorkRam);
		VideoState::ReadBlock(file, m_HighRam);
	}

	VideoState::Read(file, m_Bank);
}