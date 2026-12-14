#include "GbaCore/GbaEmulator.h"
#include "GbaCore/Cartridge/CartridgeHeader.h"

#include <fstream>
#include <utility>

namespace Gba
{
	bool GbaEmulator::LoadRom(const std::filesystem::path& path)
	{
		std::ifstream file(path, std::ios::binary | std::ios::ate);
		const std::streamoff size = file.tellg();
		if (size < std::streamoff(CartridgeHeaderEnd) || size > std::streamoff(MaxRomSize))
		{
			return false;
		}

		std::vector<uint8_t> rom(static_cast<size_t>(size));
		file.seekg(0);
		return file.read(reinterpret_cast<char*>(rom.data()), size) && LoadRom(std::move(rom));
	}

	bool GbaEmulator::LoadRom(std::vector<uint8_t> rom)
	{
		if (rom.size() < CartridgeHeaderEnd || rom.size() > MaxRomSize)
		{
			return false;
		}

		m_Bus.LoadRom(std::move(rom));
		Restart();
		return true;
	}

	void GbaEmulator::Restart()
	{
		// Skip BIOS startup. The first fetch is the cartridge header's entry word.
		m_Cpu.SkipBios();
		m_Blocked = false;
		m_Bus.Reset();
		m_Cpu.ProgramCounter = RomBase;
	}

	std::optional<uint32_t> GbaEmulator::FetchOpcode() const
	{
		// Nothing runs, not even the BIOS, until a ROM is loaded.
		if (!m_Bus.HasRom()) return std::nullopt;
		return m_Bus.Fetch(GetPC(), IsThumb());
	}

	std::optional<uint32_t> GbaEmulator::Tick()
	{
		if (m_Blocked) return std::nullopt;
		if (m_Bus.InterruptPending() && !m_Cpu.IrqDisabled())
		{
			m_Cpu.EnterIrq();
		}
		const auto opcode = FetchOpcode();
		if (!opcode)
		{
			return std::nullopt;
		}
		m_Bus.BeginInstruction(GetPC(), m_Cpu.InstructionSize());
		if (!m_Cpu.Execute(m_Bus, *opcode))
		{
			m_Blocked = true;
			return std::nullopt;
		}
		// Approximate instruction cost until CPU and bus timing are modelled.
		m_Bus.Tick(4);
		return opcode;
	}

	bool GbaEmulator::RunUntilVBlank()
	{
		const auto frame = m_Bus.Video.FrameNumber();
		while (m_Bus.Video.FrameNumber() == frame)
		{
			if (!Tick()) return false;
		}
		return true;
	}
}
