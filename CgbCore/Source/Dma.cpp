#include "RetroGBm/Pch.h"
#include "RetroGBm/Dma.h"
#include "RetroGBm/CgbEmulator.h"
#include "RetroGBm/Display.h"
#include "RetroGBm/Ppu.h"
#include "RetroGBm/VideoState.h"

Dma::Dma()
{
	m_Ppu = CgbEmulator::Instance->GetPpu();

	Reset();
}

void Dma::Start(uint8_t start)
{
	context.active = true;
	context.byte = 0;
	context.start_delay = 2;
	context.value = start;
}

void Dma::StartCGB(uint8_t value)
{
	bool previous_active = m_Active;

	if (!m_Active)
	{
		m_LengthStart = value & 0x7F;
		m_Length = (m_LengthStart + 1) << 4;
		m_HBlankMode = (value & 0x80) != 0;
		m_Active = true;
	}
	else
	{
		if ((value & 0x80) == 0)
		{
			m_HBlankMode = false;
			m_Active = false;
		}
	}

	this->RunGDMA(previous_active);
}

void Dma::Reset()
{
	context = {};
	m_Length = 0;
	m_StallCycles = 0;
	m_Source = 0;
	m_Destination = 0;
	m_HBlankMode = false;
	m_LengthStart = 0x7F;
	m_Active = false;

	m_DmaSrc = 0;
	m_DmaDest = 0;
}

void Dma::Tick()
{
	if (!context.active)
	{
		return;
	}

	if (context.start_delay)
	{
		// OAM locks on the M-cycle before the first byte copies, so the CPU's next access already sees it
		context.start_delay--;
		context.oam_locked |= context.start_delay == 0;
		return;
	}

	uint8_t data = CgbEmulator::Instance->ReadBusDirect((context.value * 0x100) + context.byte);
	m_Ppu->WriteOamDma(context.byte, data);

	context.byte++;
	context.active = context.byte < 0xA0;
	context.oam_locked = context.active;
}

void Dma::RunHDMA()
{
	if (m_Active && m_HBlankMode)
	{
		TransferBlock();
	}
}

void Dma::TransferBlock()
{
	for (int i = 0; i < 16; ++i)
	{
		m_Ppu->WriteVideoRamDma(0x8000 | (m_DmaDest & 0x1FFF), CgbEmulator::Instance->ReadBusWithoutBreakpoints(m_DmaSrc++));
		m_DmaDest = (m_DmaDest + 1) & 0x1FFF;
	}

	m_Length -= 16;
	m_Source = m_DmaSrc;
	m_Destination = m_DmaDest;
	m_StallCycles += CgbEmulator::Instance->IsDoubleSpeedMode() ? 16 : 8;

	if (!m_Length)
	{
		m_Active = false;
	}
}

void Dma::RunGDMA(bool previous_active)
{
	if (m_Active && !previous_active)
	{
		m_DmaSrc = m_Source;
		m_DmaDest = m_Destination;

		// Peform a general purpose DMA right now
		if (!m_HBlankMode || !CgbEmulator::Instance->GetDisplay()->IsLcdEnabled())
		{
			while (m_Active) TransferBlock();
		}
		else if (CgbEmulator::Instance->GetDisplay()->GetLcdMode() == LcdMode::HBlank && CgbEmulator::Instance->GetDisplay()->Read(0xFF44) < 144)
		{
			RunHDMA();
		}
	}
}

bool Dma::IsTransferring() const
{
	return context.oam_locked;
}

namespace
{
	// CGB memory buses: 0 cartridge (ROM and external RAM), 1 VRAM, 2 WRAM, -1 none
	int MemoryBus(uint16_t address)
	{
		if (address < 0x8000 || (address >= 0xA000 && address < 0xC000)) return 0;
		if (address < 0xA000) return 1;
		if (address < 0xFE00) return 2;
		return -1;
	}
}

bool Dma::GetBusConflict(uint16_t address, uint16_t* source) const
{
	if (!context.oam_locked || context.byte >= 0xA0)
	{
		return false;
	}

	uint16_t current = uint16_t(context.value * 0x100 + context.byte);
	int bus = MemoryBus(address);
	if (bus < 0 || bus != MemoryBus(current >= 0xE000 ? uint16_t(current - 0x2000) : current))
	{
		return false;
	}

	*source = current;
	return true;
}

void Dma::SetSource(uint16_t address, uint8_t value)
{
	if (address == 0xFF51)
	{
		m_Source = (value << 8) | (m_Source & 0xFF);
	}
	else if (address == 0xFF52)
	{
		m_Source = (m_Source & 0xFF00) | (value & 0xF0);
	}
}

void Dma::SetDestination(uint16_t address, uint8_t value)
{
	if (address == 0xFF53)
	{
		m_Destination = ((value & 0x1F) << 8) | (m_Destination & 0xFF);
	}
	else if (address == 0xFF54)
	{
		m_Destination = (m_Destination & 0xFF00) | (value & 0xF0);
	}
}

uint8_t Dma::GetHDMA5() const
{
	if (m_Active)
	{
		return (m_Length / 16) - 1;
	}

	return m_Length ? uint8_t(0x80 | ((m_Length / 16) - 1)) : 0xFF;
}

void Dma::SaveState(std::ostream& file)
{
	using VideoState::Write;
	Write(file, context.active);
	Write(file, context.byte);
	Write(file, context.value);
	Write(file, context.start_delay);
	Write(file, int32_t(m_StallCycles));
	Write(file, m_Source);
	Write(file, m_Destination);

	Write(file, m_Active);
	Write(file, m_HBlankMode);
	Write(file, m_Length);
	Write(file, m_LengthStart);

	Write(file, m_DmaSrc);
	Write(file, m_DmaDest);

	Write(file, context.oam_locked);
}

void Dma::LoadState(std::istream& file, int version)
{
	using VideoState::Read;
	Read(file, context.active);
	Read(file, context.byte);
	Read(file, context.value);
	Read(file, context.start_delay);

	int32_t stalls;
	Read(file, stalls);
	if (stalls < 0 || stalls > 2048) throw std::runtime_error("Invalid DMA state");
	m_StallCycles = stalls;
	Read(file, m_Source);
	Read(file, m_Destination);

	Read(file, m_Active);
	Read(file, m_HBlankMode);
	Read(file, m_Length);
	Read(file, m_LengthStart);

	Read(file, m_DmaSrc);
	Read(file, m_DmaDest);

	if (version < 3)
	{
		// Not in version 2, so work it out. A DMA restarted during its start-up delay comes back unlocked
		context.oam_locked = context.active && context.start_delay == 0;
	}
	else
	{
		Read(file, context.oam_locked);
	}
}
