#include "RetroGBm/Pch.h"
#include "RetroGBm/Cartridge/CartridgeMBC1.h"
#include "RetroGBm/VideoState.h"

CartridgeMBC1::CartridgeMBC1(CartridgeDataV2 cartridge_data) : BaseCartridge(cartridge_data)
{
	m_ExternalRam.resize(cartridge_data.ram_size);
	std::fill(m_ExternalRam.begin(), m_ExternalRam.end(), 0x0);
}

uint8_t CartridgeMBC1::Read(uint16_t address)
{
	if (address >= 0x0 && address <= 0x3FFF)
	{
		// Read from ROM
		if (m_BankMode == BankMode::ROM)
		{
			return m_CartridgeData.data[address];
		}
		else if (m_BankMode == BankMode::RAM)
		{
			uint16_t bank_number = (m_RomBank & 0x60);
			int offset = (address + (0x4000 * bank_number)) % m_CartridgeData.data.size();
			return m_CartridgeData.data[offset];
		}
	}
	else if (address >= 0x4000 && address <= 0x7FFF)
	{
		// Read from ROM
		uint8_t bank = m_RomBank;
		int offset = ((address - 0x4000) + (0x4000 * bank)) % m_CartridgeData.data.size();
		return m_CartridgeData.data[offset];
	}
	else if (address >= 0xA000 && address <= 0xBFFF)
	{
		if (this->IsRamEnabled())
		{
			if (m_BankMode == BankMode::ROM)
			{
				return m_ExternalRam[(address - 0xA000) % m_ExternalRam.size()];
			}
			else if (m_BankMode == BankMode::RAM)
			{
				uint8_t bank = (m_RomBank >> 5);
				int offset = ((address - 0xA000) + (bank * 0x2000)) % m_ExternalRam.size();
				return m_ExternalRam[offset];
			}
		}
	}

	return 0xFF;
}

MapperState CartridgeMBC1::GetMapperState() const
{
	// In RAM banking mode the upper two bits also pick the bank at $0000 and the RAM bank
	MapperState state;
	state.rom_bank0 = m_BankMode == BankMode::RAM ? WrapRomBank(m_RomBank & 0x60) : 0;
	state.rom_bank = WrapRomBank(m_RomBank);
	state.ram_enabled = IsRamEnabled();
	state.banking_mode = static_cast<int>(m_BankMode);

	const size_t ram_banks = m_ExternalRam.size() / 0x2000;
	if (m_BankMode == BankMode::RAM && ram_banks > 0)
	{
		state.ram_bank = static_cast<int>((m_RomBank >> 5) % ram_banks);
	}

	return state;
}

void CartridgeMBC1::Write(uint16_t address, uint8_t value)
{
	if (address >= 0 && address <= 0x1FFF)
	{
		m_ExternalRamEnabled = (value & 0xF) == 0xA;

		// Save to file each time we disable the ram
		if (this->HasBattery() && !m_ExternalRamEnabled)
		{
			m_WriteRamCallback();
		}
	}
	else if (address >= 0x2000 && address <= 0x3FFF)
	{
		// Cannot set rom bank to 0
		uint8_t bank_number = value & 0x1F;
		if ((bank_number & ~0b00000) == 0)
		{
			bank_number = 0b00001;
		}

		// Only write to the lower 5 bits
		m_RomBank &= ~0x1F;
		m_RomBank |= bank_number;
	}
	else if (address >= 0x4000 && address <= 0x5FFF)
	{
		// m_RomSecondBank = value & 0b11;

		m_RomBank &= ~0x60;
		m_RomBank |= (value & 0x3) << 5;
	}
	else if (address >= 0x6000 && address <= 0x7FFF)
	{
		m_BankMode = static_cast<BankMode>(value & 0x1);
	}
	else if (address >= 0xA000 && address <= 0xBFFF)
	{
		if (this->IsRamEnabled())
		{
			if (m_BankMode == BankMode::ROM)
			{
				m_ExternalRam[(address - 0xA000) % m_ExternalRam.size()] = value;
			}
			else if (m_BankMode == BankMode::RAM)
			{
				uint8_t bank = (m_RomBank >> 5);
				int offset = ((address - 0xA000) + (bank * 0x2000)) % m_ExternalRam.size();
				m_ExternalRam[offset] = value;
			}
		}
	}
}

void CartridgeMBC1::SaveState(std::ostream& file)
{
	VideoState::WriteBlock(file, m_ExternalRam);
	VideoState::Write(file, m_ExternalRamEnabled);
	VideoState::Write(file, m_RomBank);
	VideoState::Write(file, static_cast<int32_t>(m_BankMode));
}

void CartridgeMBC1::LoadState(std::istream& file, int version)
{
	VideoState::ReadBlock(file, m_ExternalRam);
	VideoState::Read(file, m_ExternalRamEnabled);
	VideoState::Read(file, m_RomBank);

	int32_t bank_mode;
	VideoState::Read(file, bank_mode);
	if (bank_mode != 0 && bank_mode != 1) throw std::runtime_error("Invalid MBC1 state");
	m_BankMode = static_cast<BankMode>(bank_mode);
}