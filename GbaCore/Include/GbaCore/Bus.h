#pragma once

#include "GbaCore/Apu.h"
#include "GbaCore/Bios.h"
#include "GbaCore/Dma.h"
#include "GbaCore/MgbaDebug.h"
#include "GbaCore/Ppu.h"
#include "GbaCore/Rtc.h"
#include "GbaCore/SaveMemory.h"
#include "GbaCore/State.h"
#include "GbaCore/Timers.h"

#include <array>
#include <cstdint>
#include <optional>
#include <vector>

namespace Gba
{
	class Bus
	{
	public:
		Ppu Video;
		Apu Sound;
		SaveMemory Save;
		// The cartridge's clock, on its GPIO port, when it has one.
		Rtc Clock;
		Timers Timer;
		MgbaDebug Debug;
		// The keys held, as Key bits. KEYINPUT shows them as clear bits.
		void SetKeys(uint16_t keys) { m_Keys = keys & 0x3FF; }
		const DmaChannel& Dma(int index) const { return m_Dma.at(index); }
		void LoadRom(std::vector<uint8_t> rom);
		bool HasRom() const { return !m_Rom.empty(); }
		// Change a halfword of the ROM, for cheats. Returns what it held, or
		// nullopt past the end of the ROM.
		std::optional<uint16_t> PatchRom(uint32_t offset, uint16_t value);
		void Reset();
		// Advance the hardware clocked alongside the CPU. The cycles are held
		// back until something that can be seen happens: HBlank, the end of a
		// line, a timer overflow or a sound sample. I/O accesses catch up first.
		void Tick(unsigned cycles)
		{
			m_HeldCycles += cycles;
			if (m_TimerIrqDelay) m_TimerIrqDelay = cycles >= m_TimerIrqDelay ? 0 : m_TimerIrqDelay - cycles;
			if (m_HeldCycles >= m_CyclesToEvent) RunHeldCycles();
		}
		// Run the held cycles, so the hardware is up to date.
		void Sync() const;
		// IME is set and an enabled interrupt has been requested.
		bool InterruptPending() const { return m_InterruptMasterEnable && (m_InterruptEnable & m_InterruptFlags); }
		bool IrqReady() const
		{
			const auto pending = m_InterruptEnable & m_InterruptFlags;
			return m_InterruptMasterEnable && (m_TimerIrqDelay ? pending & ~TimerIrqs : pending);
		}
		// Stop the CPU until an enabled interrupt is requested, even with IME clear.
		void Halt()
		{
			m_Halted = true;
			// An interrupt already requested ends it on the next tick.
			m_CyclesToEvent = 0;
		}
		bool IsHalted() const { return m_Halted; }
		// The interrupts a BIOS IntrWait is waiting for, while it waits.
		uint16_t IntrWaitMask = 0;
		// Call before each instruction. Only the BIOS can read the BIOS.
		void BeginInstruction(uint32_t pc, uint32_t size);
		// Instruction fetches read the BIOS wherever the CPU is running.
		std::optional<uint32_t> Fetch(uint32_t address, bool thumb) const;
		// The BIOS returned to the caller from the instruction at exit.
		void LeaveBios(uint32_t exit);
		bool CanWriteWords(uint32_t address, uint32_t size) const;
		bool WriteByte(uint32_t address, uint8_t value);
		std::optional<uint8_t> ReadByte(uint32_t address) const;
		bool WriteHalfword(uint32_t address, uint16_t value);
		std::optional<uint16_t> ReadHalfword(uint32_t address) const;
		bool CanReadWord(uint32_t address) const;
		std::optional<uint32_t> ReadWord(uint32_t address) const;
		bool WriteWord(uint32_t address, uint32_t value);
		std::optional<uint32_t> ReadArmData(uint32_t address, bool byte, uint32_t pc) const;

		// CPU halfword and word accesses. Most memory ignores the low address
		// bits, but save memory has an 8-bit bus: it stores the byte of the
		// value that lines up with the address, and loads repeat one byte.
		bool StoreHalfword(uint32_t address, uint16_t value);
		bool StoreWord(uint32_t address, uint32_t value);
		std::optional<uint16_t> LoadHalfword(uint32_t address) const;
		std::optional<uint32_t> LoadWord(uint32_t address) const;

		// Everything but the ROM and the keys held, which the frontend sets.
		void SaveState(State::Writer& state) const;
		void LoadState(State::Reader& state);

	private:
		std::vector<uint8_t> m_Rom;
		std::vector<uint8_t> m_Ewram = std::vector<uint8_t>(256 * 1024);
		std::array<uint8_t, 32 * 1024> m_Iwram = {};
		std::array<DmaChannel, 4> m_Dma = { DmaChannel(0), DmaChannel(1), DmaChannel(2), DmaChannel(3) };
		// Load a DMA channel's addresses once it is enabled, and run it if it
		// is immediate. Channels timed to VBlank or HBlank wait for them,
		// and DMA1 and DMA2 on special timing wait for a sound FIFO to ask.
		// Video capture on DMA3 isn't requested yet.
		void StartDma(int index);
		// Copy a DMA channel's data. A repeating timed channel stays enabled.
		void RunDma(int index);
		// Run the enabled channels waiting for this timing.
		void TriggerDma(unsigned timing);
		// Run the sound channel (DMA1 or DMA2) that feeds the FIFO at this address.
		void TriggerSoundDma(uint32_t fifo);
		// The last value DMA moved, shared by the channels.
		uint32_t m_DmaLatch = 0;
		uint16_t m_SerialMode = 0;
		// SIODATA32 (or SIOMULTI0-3), SIOCNT and SIODATA8 at 0x04000120-0x0400012B.
		std::array<uint16_t, 6> m_Serial = {};
		// JOYCNT at 0x04000140, then JOY_RECV, JOY_TRANS and JOYSTAT at 0x04000150-0x04000159.
		uint16_t m_JoyControl = 0;
		std::array<uint16_t, 5> m_Joybus = {};
		uint16_t m_KeyControl = 0;
		uint16_t m_WaitControl = 0;
		uint8_t m_PostBoot = 1; // The BIOS sets POSTFLG once it has booted
		uint16_t m_Keys = 0; // Pressed keys, bit set when held
		uint16_t m_InterruptEnable = 0;
		uint16_t m_InterruptFlags = 0;
		static constexpr uint16_t TimerIrqs = 0x78;
		static constexpr unsigned TimerIrqLatency = 5;
		unsigned m_TimerIrqDelay = 0;
		uint16_t m_InterruptMasterEnable = 0;
		bool m_Halted = false;
		// Cycles Tick has taken but not yet run, and how many it can take
		// before something happens. Zero runs them on the next tick.
		unsigned m_HeldCycles = 0;
		unsigned m_CyclesToEvent = 0;
		void RunHeldCycles();
		bool m_ExecutingBios = false;
		uint32_t m_InstructionAddress = 0;
		bool m_InstructionThumb = false;
		// The halfword at this offset into the ROM, or past its end, the
		// halfword offset itself (GBATEK "GBA Cart Unused Memory").
		uint16_t RomHalfword(uint32_t offset) const;
		// Whether an address, before mirroring, reaches the cartridge's EEPROM.
		bool IsEeprom(uint32_t address) const;
		// What reads of unused addresses see: the prefetched opcodes.
		uint32_t OpenBus() const;
		uint32_t m_BiosLatch = BiosWord(BiosStartupExit + 8);
		// The BIOS word containing a data read: its contents while the BIOS
		// runs, otherwise the word it last prefetched.
		uint32_t BiosData(uint32_t address) const;
		// I/O register halfwords, at a known even address. A read of nullopt
		// sees the open bus.
		void WriteIo(uint32_t address, uint16_t value);
		// A byte store to an I/O register, which keeps the register's other byte.
		void WriteIoByte(uint32_t address, uint8_t value);
		// What an I/O register holds, write-only bits included.
		uint16_t IoLatch(uint32_t address) const;
		std::optional<uint16_t> ReadIo(uint32_t address) const;
		// Whether a word store to an already mirrored address is supported.
		bool CanWriteWord(uint32_t address) const;
		// The bytes for an access that fits inside EWRAM, IWRAM, VRAM or OAM.
		const uint8_t* Ram(uint32_t address, uint32_t size) const;
		uint8_t* Ram(uint32_t address, uint32_t size);
		// The bytes of an aligned instruction fetch from ROM, EWRAM, IWRAM or
		// VRAM that no device covers, or nullptr to take the full read path.
		const uint8_t* CodeAt(uint32_t address, uint32_t size) const;
		template<class Self, class Archive> static void Serialize(Self& self, Archive& state);
	};
}
