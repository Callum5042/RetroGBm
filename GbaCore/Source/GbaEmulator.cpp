#include "GbaCore/GbaEmulator.h"
#include "GbaCore/Cartridge/CartridgeHeader.h"

#include <algorithm>
#include <bit>
#include <fstream>
#include <sstream>
#include <utility>

namespace Gba
{
	namespace
	{
		using StateIdentifier = std::array<char, 8>;
		constexpr StateIdentifier GbaStateIdentifier = { 'R', 'E', 'T', 'R', 'O', 'G', 'B', 'A' };
		constexpr StateIdentifier GbStateIdentifier = { 'R', 'E', 'T', 'R', 'O', 'G', 'B', 'M' };

		// The 64 bytes before the state, at the same offsets as the Game Boy
		// core's SaveStateHeader, so slot lists read both.
		struct StateFileHeader
		{
			StateIdentifier identifier = GbaStateIdentifier;
			int32_t version = GbaEmulator::StateFileVersion;
			int64_t created = 0; // Unix time
			int64_t modified = 0;
			uint64_t timePlayed = 0; // Seconds, as a double's bits
			std::array<uint8_t, 16> romChecksum = {};
			std::array<char, 12> reserved = {};
		};

		template<class Header, class Archive>
		void SerializeHeader(Header& header, Archive& state)
		{
			state(header.identifier);
			state(header.version);
			state(header.created);
			state(header.modified);
			state(header.timePlayed);
			state(header.romChecksum);
			state(header.reserved);
		}

		int64_t UnixSeconds(std::chrono::system_clock::time_point time)
		{
			return std::chrono::duration_cast<std::chrono::seconds>(time.time_since_epoch()).count();
		}

		std::chrono::system_clock::time_point FromUnixSeconds(int64_t seconds)
		{
			return std::chrono::system_clock::time_point(std::chrono::seconds(seconds));
		}

		// FNV-1a over the ROM, then its size, both 64-bit little-endian.
		std::array<uint8_t, 16> ChecksumOf(std::span<const uint8_t> rom)
		{
			uint64_t hash = 0xCBF29CE484222325;
			for (uint8_t byte : rom) hash = (hash ^ byte) * 0x100000001B3;
			const uint64_t size = rom.size();
			std::array<uint8_t, 16> checksum = {};
			for (int i = 0; i < 8; ++i)
			{
				checksum[i] = static_cast<uint8_t>(hash >> (i * 8));
				checksum[8 + i] = static_cast<uint8_t>(size >> (i * 8));
			}
			return checksum;
		}
	}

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

		m_RomChecksum = ChecksumOf(rom);
		m_Bus.LoadRom(std::move(rom));
		m_Cheats.ForgetRomPatches();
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
		m_PlayStart = m_StateNow();
		m_PlayedBefore = {};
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

	// BIOS and IWRAM fetch a whole instruction in one cycle. Assume
	// single-cycle data accesses until external bus waits are modelled.
	static unsigned FastInstructionCycles(uint32_t op, bool thumb, bool& store)
	{
		bool load = false;
		unsigned transfers = 1;
		if (thumb)
		{
			if ((op & 0xF800) == 0x4800) load = true;
			else if ((op & 0xF000) == 0x5000) load = ((op >> 9) & 7) >= 3;
			else if (op >= 0x6000 && op < 0xA000) load = op & 0x800;
			else if ((op & 0xF000) == 0xC000 || (op & 0xF600) == 0xB400)
			{
				load = op & 0x800;
				transfers = std::popcount(op & (op < 0xC000 ? 0x1FFu : 0xFFu));
			}
			else return 1;
		}
		else
		{
			if ((op & 0x0E000000) == 0x08000000) transfers = std::popcount(op & 0xFFFF);
			else if ((op & 0x0C000000) != 0x04000000 &&
				!((op & 0x0E000090) == 0x90 && (op & 0x60))) return 1;
			load = op & 0x100000;
		}
		store = !load;
		return 1 + transfers + load;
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
		if (m_Bus.IrqReady() && !m_Cpu.IrqDisabled())
		{
			m_Cpu.EnterIrq();
			m_Bus.Tick(3);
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
		const bool fast = (pc >> 24) == 3 || pc < 0x4000;
		unsigned cycles = 4;
		bool store = false;
		if (fast)
		{
			cycles = thumb || m_Cpu.ConditionPassed(static_cast<uint8_t>(*opcode >> 28))
				? FastInstructionCycles(*opcode, thumb, store) : 1;
		}
		// The fetch cycle precedes the store, so an overflow on that
		// cycle still uses the previous timer reload value.
		if (store) m_Bus.Tick(1);
		if (!m_Cpu.Execute(m_Bus, *opcode))
		{
			m_Blocked = true;
			return std::nullopt;
		}
		m_Pipeline = next;
		m_Bus.Tick(cycles - store);
		if (fast && !PipelineHolds(GetPC(), IsThumb())) m_Bus.Tick(2);
		return opcode;
	}

	bool GbaEmulator::RunUntilVBlank()
	{
		const auto frame = m_Bus.Video.FrameNumber();
		while (m_Bus.Video.FrameNumber() == frame)
		{
			if (!Tick()) return false;
		}
		ApplyCheats();
		return true;
	}

	void GbaEmulator::ApplyCheats()
	{
		// Cheats reach memory as the CPU's loads and stores do, but keep off
		// EEPROM, which reads move on, and don't store to the cartridge, where
		// the clock's port is.
		class BusMemory : public CheatMemory
		{
		public:
			explicit BusMemory(Bus& bus) : m_Bus(bus) {}

			std::optional<uint32_t> Read(uint32_t address, int width) override
			{
				if ((address >> 24) == 0x0D) return std::nullopt;
				switch (width)
				{
					case 1: return m_Bus.ReadByte(address);
					case 2: return m_Bus.ReadHalfword(address & ~1u);
					default: return m_Bus.ReadWord(address & ~3u);
				}
			}

			void Write(uint32_t address, int width, uint32_t value) override
			{
				if (IsCartridge(address)) return;
				switch (width)
				{
					case 1: m_Bus.WriteByte(address, static_cast<uint8_t>(value)); break;
					case 2: m_Bus.WriteHalfword(address & ~1u, static_cast<uint16_t>(value)); break;
					default: m_Bus.WriteWord(address & ~3u, value); break;
				}
			}

			std::optional<uint16_t> PatchRom(uint32_t address, uint16_t value) override
			{
				return m_Bus.PatchRom((address - RomBase) & 0x01FFFFFF, value);
			}

		private:
			static bool IsCartridge(uint32_t address)
			{
				const uint32_t region = address >> 24;
				return region >= 0x08 && region <= 0x0D;
			}

			Bus& m_Bus;
		};

		BusMemory memory(m_Bus);
		m_Cheats.Apply(memory);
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

	void GbaEmulator::PausePlayTime(bool pause)
	{
		if (pause == m_PlayTimePaused) return;
		if (pause) m_PlayedBefore = TimePlayed();
		else m_PlayStart = m_StateNow();
		m_PlayTimePaused = pause;
	}

	std::chrono::duration<double> GbaEmulator::TimePlayed() const
	{
		if (m_PlayTimePaused) return m_PlayedBefore;
		return m_PlayedBefore + std::max(std::chrono::duration<double>(m_StateNow() - m_PlayStart), std::chrono::duration<double>::zero());
	}

	bool GbaEmulator::SaveStateFile(const std::filesystem::path& path)
	{
		if (!m_Bus.HasRom()) return false;

		const auto now = m_StateNow();
		StateFileHeader header;
		header.created = UnixSeconds(now);
		const auto existing = ReadStateFileInfo(path);
		if (existing && existing->romChecksum == m_RomChecksum) header.created = UnixSeconds(existing->created);
		header.modified = UnixSeconds(now);
		header.timePlayed = std::bit_cast<uint64_t>(TimePlayed().count());
		header.romChecksum = m_RomChecksum;

		auto temporary = path;
		temporary += ".tmp";
		std::error_code error;
		try
		{
			std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
			if (!file) return false;
			State::Writer state(file);
			SerializeHeader(header, state);
			WriteState(state);
			file.close();
			if (!file) throw std::runtime_error("Unable to write the save state");
		}
		catch (const std::exception&)
		{
			std::filesystem::remove(temporary, error);
			return false;
		}

		std::filesystem::rename(temporary, path, error);
		if (error)
		{
			std::filesystem::remove(temporary, error);
			return false;
		}
		return true;
	}

	void GbaEmulator::LoadStateFile(const std::filesystem::path& path)
	{
		if (!m_Bus.HasRom()) throw State::InvalidState("No game is loaded");

		std::ifstream file(path, std::ios::binary);
		if (!file) throw State::InvalidState("Unable to open the save state");
		StateFileHeader header;
		State::Reader reader(file);
		SerializeHeader(header, reader);

		if (header.identifier == GbStateIdentifier) throw State::InvalidState("This save state is for a Game Boy game");
		if (header.identifier != GbaStateIdentifier) throw State::InvalidState("This file isn't a save state");
		if (header.version > StateFileVersion) throw State::InvalidState("This save state was made by a newer version of RetroGBm");
		if (header.version < StateFileVersion) throw State::InvalidState("This save state was made by an older version of RetroGBm and can't be loaded");
		if (header.romChecksum != m_RomChecksum) throw State::InvalidState("This save state is for a different game");

		LoadState(file);

		const double played = std::bit_cast<double>(header.timePlayed);
		m_PlayedBefore = std::chrono::duration<double>(played >= 0 ? played : 0);
		m_PlayStart = m_StateNow();
	}

	std::optional<StateFileInfo> GbaEmulator::ReadStateFileInfo(const std::filesystem::path& path)
	{
		std::ifstream file(path, std::ios::binary);
		if (!file) return std::nullopt;
		StateFileHeader header;
		try
		{
			State::Reader reader(file);
			SerializeHeader(header, reader);
		}
		catch (const State::InvalidState&)
		{
			return std::nullopt;
		}
		if (header.identifier != GbaStateIdentifier) return std::nullopt;

		StateFileInfo info;
		info.version = header.version;
		info.created = FromUnixSeconds(header.created);
		info.modified = FromUnixSeconds(header.modified);
		const double played = std::bit_cast<double>(header.timePlayed);
		info.timePlayed = std::chrono::duration<double>(played >= 0 ? played : 0);
		info.romChecksum = header.romChecksum;
		return info;
	}
}
