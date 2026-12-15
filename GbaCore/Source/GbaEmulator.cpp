#include "GbaCore/GbaEmulator.h"
#include "GbaCore/Cartridge/CartridgeHeader.h"

#include <fstream>
#include <sstream>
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

	bool GbaEmulator::LoadSaveFile(const std::filesystem::path& path)
	{
		const size_t capacity = m_Bus.Save.Capacity();
		if (!capacity) return false;

		// Read up to the memory's size and a clock after it. Anything further
		// is ignored. EEPROM takes its size from how much the file holds.
		std::ifstream file(path, std::ios::binary);
		if (!file) return false;
		std::vector<uint8_t> data(capacity + Rtc::SaveSize);
		file.read(reinterpret_cast<char*>(data.data()), static_cast<std::streamsize>(data.size()));
		if (file.bad()) return false;
		data.resize(static_cast<size_t>(file.gcount()));
		LoadSaveData(data);

		// Every save size is a multiple of 256 bytes, so the clock starts
		// right after the data, where mGBA puts it.
		const size_t size = SaveData().size();
		if (HasClock() && data.size() >= size + Rtc::SaveSize)
		{
			m_Bus.Clock.Load(std::span(data).subspan(size, Rtc::SaveSize));
		}
		return true;
	}

	bool GbaEmulator::WriteSaveFile(const std::filesystem::path& path)
	{
		const auto data = SaveData();
		if (data.empty()) return false;

		auto temporary = path;
		temporary += ".tmp";
		std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
		file.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
		if (HasClock())
		{
			const auto clock = m_Bus.Clock.Save();
			file.write(reinterpret_cast<const char*>(clock.data()), static_cast<std::streamsize>(clock.size()));
		}
		file.close();
		if (!file) return false;

		std::error_code error;
		std::filesystem::rename(temporary, path, error);
		if (error) return false;
		m_Bus.Save.ClearChanged();
		m_Bus.Clock.ClearChanged();
		return true;
	}

	void GbaEmulator::Restart()
	{
		// Skip BIOS startup. The first fetch is the cartridge header's entry word.
		m_Cpu.SkipBios();
		m_Blocked = false;
		m_Pipeline.reset();
		m_Bus.Reset();
		m_Cpu.ProgramCounter = RomBase;
	}

	std::optional<uint32_t> GbaEmulator::FetchOpcode() const
	{
		// Nothing runs, not even the BIOS, until a ROM is loaded.
		if (!m_Bus.HasRom()) return std::nullopt;
		if (PipelineHolds(GetPC(), IsThumb())) return m_Pipeline->opcodes[0];
		return m_Bus.Fetch(GetPC(), IsThumb());
	}

	bool GbaEmulator::PipelineHolds(uint32_t pc, bool thumb) const
	{
		// A jump, BX or exception moves PC away from the pipeline.
		return m_Pipeline && m_Pipeline->address == pc && m_Pipeline->thumb == thumb;
	}

	std::optional<uint32_t> GbaEmulator::Tick()
	{
		if (m_Blocked) return std::nullopt;
		if (m_Bus.IsHalted())
		{
			// The hardware runs on while the CPU waits for an interrupt.
			m_Bus.Tick(4);
			return FetchOpcode();
		}
		if (m_Bus.InterruptPending() && !m_Cpu.IrqDisabled())
		{
			m_Cpu.EnterIrq();
		}
		if (!m_Bus.HasRom()) return std::nullopt;
		const uint32_t pc = GetPC();
		const bool thumb = IsThumb();
		const uint32_t size = m_Cpu.InstructionSize();
		if (!PipelineHolds(pc, thumb))
		{
			m_Pipeline = Pipeline{ pc, thumb, { m_Bus.Fetch(pc, thumb), m_Bus.Fetch(pc + size, thumb) } };
		}
		const auto opcode = m_Pipeline->opcodes[0];
		if (!opcode)
		{
			return std::nullopt;
		}

		// Fetch two ahead before this instruction runs. A failed fetch only
		// matters if that instruction is reached.
		const Pipeline next = { pc + size, thumb, { m_Pipeline->opcodes[1], m_Bus.Fetch(pc + 2 * size, thumb) } };
		m_Bus.BeginInstruction(pc, size);
		if (!m_Cpu.Execute(m_Bus, *opcode))
		{
			m_Blocked = true;
			return std::nullopt;
		}
		m_Pipeline = next;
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

	void GbaEmulator::SaveState(std::ostream& out) const
	{
		State::Writer state(out);
		WriteState(state);
	}

	void GbaEmulator::LoadState(std::istream& in)
	{
		if (!m_Bus.HasRom()) throw State::InvalidState("No game is loaded");

		// Keep what is running, so a state that fails partway can be undone.
		std::stringstream backup;
		SaveState(backup);
		const bool saveChanged = m_Bus.Save.Changed();
		const bool clockChanged = m_Bus.Clock.Changed();
		try
		{
			State::Reader state(in);
			ReadState(state);
		}
		catch (...)
		{
			State::Reader restore(backup);
			ReadState(restore);
			if (!saveChanged) m_Bus.Save.ClearChanged();
			if (!clockChanged) m_Bus.Clock.ClearChanged();
			throw;
		}
	}

	void GbaEmulator::WriteState(State::Writer& state) const
	{
		m_Cpu.SaveState(state);
		state(m_Blocked);
		state(m_Pipeline.has_value());
		if (m_Pipeline)
		{
			state(m_Pipeline->address);
			state(m_Pipeline->thumb);
			state(m_Pipeline->opcodes);
		}
		m_Bus.SaveState(state);
	}

	void GbaEmulator::ReadState(State::Reader& state)
	{
		m_Cpu.LoadState(state);
		state(m_Blocked);
		bool hasPipeline = false;
		state(hasPipeline);
		m_Pipeline.reset();
		if (hasPipeline)
		{
			Pipeline pipeline;
			state(pipeline.address);
			state(pipeline.thumb);
			state(pipeline.opcodes);
			m_Pipeline = pipeline;
		}
		m_Bus.LoadState(state);
	}
}
