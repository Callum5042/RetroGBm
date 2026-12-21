#include "GbaCore/Bus.h"
#include "GbaCore/Cartridge/CartridgeHeader.h"

#include <algorithm>
#include <bit>
#include <utility>

namespace Gba
{
	constexpr uint32_t EwramBase = 0x02000000;
	constexpr uint32_t IwramBase = 0x03000000;
	constexpr uint32_t DisplayControl = 0x04000000;
	constexpr uint32_t DisplayStatus = 0x04000004;
	constexpr uint32_t VerticalCount = 0x04000006;
	constexpr uint32_t BackgroundControl = 0x04000008; // BG0CNT-BG3CNT
	constexpr uint32_t BackgroundOffsets = 0x04000010; // BG0HOFS-BG3VOFS, write-only
	constexpr uint32_t Affine = 0x04000020; // BG2PA-BG3Y_H, write-only
	constexpr uint32_t WindowBounds = 0x04000040; // WIN0H-WIN1V, write-only
	constexpr uint32_t WindowInside = 0x04000048;
	constexpr uint32_t WindowOutside = 0x0400004A;
	constexpr uint32_t Mosaic = 0x0400004C; // Write-only
	constexpr uint32_t BlendControl = 0x04000050;
	constexpr uint32_t BlendAlpha = 0x04000052;
	constexpr uint32_t BlendBrightness = 0x04000054; // Write-only
	constexpr uint32_t Serial = 0x04000120; // SIODATA32 to SIODATA8
	constexpr uint32_t SerialControl = 0x04000128; // SIOCNT
	constexpr uint32_t KeyInput = 0x04000130;
	constexpr uint32_t KeyControl = 0x04000132;
	constexpr uint32_t SerialMode = 0x04000134; // RCNT
	constexpr uint32_t JoyControl = 0x04000140; // JOYCNT
	constexpr uint32_t Joybus = 0x04000150; // JOY_RECV, JOY_TRANS and JOYSTAT
	constexpr uint32_t WaitControl = 0x04000204; // WAITCNT
	constexpr uint32_t PostBoot = 0x04000300; // POSTFLG, then HALTCNT
	constexpr uint32_t InterruptEnable = 0x04000200;
	constexpr uint32_t InterruptFlags = 0x04000202;
	constexpr uint32_t InterruptMasterEnable = 0x04000208;
	constexpr uint32_t PaletteBase = 0x05000000;
	constexpr uint32_t VramBase = 0x06000000;
	constexpr uint32_t OamBase = 0x07000000;

	// Nothing answers between the BIOS and EWRAM, past the I/O registers or
	// past the cartridge: writes are lost and reads see the open bus.
	static bool IsUnused(uint32_t address)
	{
		return address - BiosSize < EwramBase - BiosSize || address - 0x04000400 < 0x00FFFC00 || address >= 0x10000000;
	}

	// Call with a mirrored address.
	static bool IsRom(uint32_t address)
	{
		return address - RomBase < 0x02000000;
	}

	// The BIOS and the cartridge ROM ignore stores. Call with a mirrored address.
	static bool IsReadOnly(uint32_t address)
	{
		return address < BiosSize || IsRom(address);
	}

	// The I/O halfwords the bus handles, at an even address. The rest of
	// the I/O registers are unsupported.
	static bool IsKnownIo(uint32_t address)
	{
		const uint32_t offset = address - DisplayControl;
		// Video, sound and DMA, with the unused halfwords between them.
		if (offset < 0x100) return true;
		if (Timers::Contains(address)) return true;
		if (offset - 0x120 < 0x0C) return true; // Serial data and SIOCNT
		if (offset - 0x150 < 0x0A) return true; // JOY_RECV, JOY_TRANS and JOYSTAT
		switch (offset)
		{
			case 0x130: // KEYINPUT
			case 0x132: // KEYCNT
			case 0x134: // RCNT
			case 0x140: // JOYCNT
			case 0x200: // IE
			case 0x202: // IF
			case 0x204: // WAITCNT
			case 0x208: // IME
			case 0x300: // POSTFLG and HALTCNT
			// Unused halfwords that read as zero.
			case 0x136: case 0x142: case 0x15A: case 0x206: case 0x20A: case 0x302:
				return true;
			default:
				return false;
		}
	}

	// Word accesses to I/O registers act as two halfword accesses.
	static bool IsRegisterPair(uint32_t address)
	{
		return !(address & 3) && IsKnownIo(address) && IsKnownIo(address + 2);
	}

	// Fold an address in a mirrored region onto the region's first copy.
	static uint32_t Mirror(uint32_t address)
	{
		switch (address >> 24)
		{
		case 0x02: return EwramBase | (address & 0x3FFFF);
		case 0x03: return IwramBase | (address & 0x7FFF);
		case 0x05: return PaletteBase | (address & 0x3FF);
		case 0x06:
		{
			// 96 KB repeats every 128 KB. The top 32 KB repeats the 32 KB below it.
			const uint32_t offset = address & 0x1FFFF;
			return VramBase | (offset >= 0x18000 ? offset - 0x8000 : offset);
		}
		case 0x07: return OamBase | (address & 0x3FF);
		case 0x08: case 0x09: case 0x0A: case 0x0B: case 0x0C: case 0x0D:
			// The cartridge ROM appears in all three wait state regions.
			return RomBase | (address & 0x01FFFFFF);
		default: return address;
		}
	}

	bool Bus::IsEeprom(uint32_t address) const
	{
		// EEPROM takes the whole 0x0D region unless the ROM reaches into it,
		// when only the top 256 bytes are left for it.
		if (Save.Type() != SaveType::Eeprom || (address >> 24) != 0x0D) return false;
		return m_Rom.size() <= 16 * 1024 * 1024 || address >= 0x0DFFFF00;
	}

	void Bus::LoadRom(std::vector<uint8_t> rom)
	{
		m_Rom = std::move(rom);
		const auto header = ReadCartridgeHeader(m_Rom);
		Save.Insert(header ? header->save_type : SaveType::None);
		Clock.Insert(header && header->has_rtc);
	}

	void Bus::Reset()
	{
		std::ranges::fill(m_Ewram, uint8_t(0));
		m_Iwram.fill(0);
		m_Dma = { DmaChannel(0), DmaChannel(1), DmaChannel(2), DmaChannel(3) };
		m_DmaLatch = 0;
		Save.Reset();
		Clock.Reset();
		m_InterruptEnable = m_InterruptFlags = m_InterruptMasterEnable = 0;
		m_TimerIrqDelay = 0;
		m_SerialMode = 0;
		m_Serial.fill(0);
		m_JoyControl = 0;
		m_Joybus.fill(0);
		m_KeyControl = m_WaitControl = 0;
		// The BIOS sets POSTFLG once it has booted.
		m_PostBoot = 1;
		Timer.Reset();
		Debug.Reset();
		m_Halted = false;
		m_HeldCycles = m_CyclesToEvent = 0;
		IntrWaitMask = 0;
		m_ExecutingBios = false;
		m_BiosLatch = BiosWord(BiosStartupExit + 8);
		Video.Reset();
		Sound.Reset();
	}

	void Bus::StartDma(int index)
	{
		auto& channel = m_Dma[index];
		channel.CurrentSource = channel.Source;
		channel.CurrentDestination = channel.Destination;
		if (channel.Timing() == 0) RunDma(index);
	}

	void Bus::TriggerDma(unsigned timing)
	{
		for (int index = 0; index < 4; ++index)
		{
			const auto& channel = m_Dma[index];
			if ((channel.Control & DmaChannel::Enable) && channel.Timing() == timing) RunDma(index);
		}
	}

	void Bus::TriggerSoundDma(uint32_t fifo)
	{
		for (int index = 1; index <= 2; ++index)
		{
			const auto& channel = m_Dma[index];
			if ((channel.Control & DmaChannel::Enable) && channel.Timing() == 3 && channel.Destination == fifo)
			{
				RunDma(index);
				return;
			}
		}
	}

	void Bus::RunDma(int index)
	{
		auto& channel = m_Dma[index];
		// DMA1 and DMA2 on special timing feed a sound FIFO: four words to
		// a fixed address, whatever the count, width and destination control say.
		const bool fifo = channel.Timing() == 3 && (index == 1 || index == 2);
		const bool words = fifo || (channel.Control & 0x400) != 0;
		const uint32_t unit = words ? 4 : 2;
		const auto step = [unit](unsigned control)
		{
			// Increment, decrement, fixed, or increment (and reload, for the destination).
			return control == 1 ? 0u - unit : control == 2 ? 0u : unit;
		};
		const unsigned destinationControl = (channel.Control >> 5) & 3;
		const uint32_t sourceStep = step((channel.Control >> 7) & 3);
		const uint32_t destinationStep = fifo ? 0 : step(destinationControl);
		uint32_t source = channel.CurrentSource & ~(unit - 1);
		uint32_t destination = channel.CurrentDestination & ~(unit - 1);
		const uint32_t count = fifo ? 4 : channel.Count ? channel.Count : (index == 3 ? 0x10000 : 0x4000);
		// The length of the first request a game sends tells the EEPROM size.
		if (IsEeprom(destination)) Save.BeginEepromTransfer(count);

		// DMA can't read the BIOS. There, and from an unreadable source, it
		// repeats the last value DMA moved. Halfwords fill both halves of it.
		for (uint32_t i = 0; i < count; ++i)
		{
			const uint32_t mirrored = Mirror(source);
			const bool readable = mirrored >= BiosSize && !IsUnused(mirrored);
			if (words)
			{
				if (const auto value = readable ? ReadWord(source) : std::nullopt) m_DmaLatch = *value;
				WriteWord(destination, m_DmaLatch);
			}
			else
			{
				if (const auto value = readable ? ReadHalfword(source) : std::nullopt) m_DmaLatch = *value * 0x10001u;
				WriteHalfword(destination, static_cast<uint16_t>(m_DmaLatch));
			}
			source += sourceStep;
			destination += destinationStep;
		}
		channel.CurrentSource = source;
		channel.CurrentDestination = destinationControl == 3 ? channel.Destination : destination;

		// A repeating channel waits for its next VBlank, HBlank or FIFO request.
		if (!(channel.Control & 0x200) || channel.Timing() == 0) channel.Control &= ~DmaChannel::Enable;
		if (channel.Control & 0x4000) m_InterruptFlags |= static_cast<uint16_t>(0x100 << index);
	}

	void Bus::Sync() const
	{
		// Bus objects are never const themselves, only the accessors are,
		// so reads of I/O can bring the hardware up to date.
		if (m_HeldCycles) const_cast<Bus*>(this)->RunHeldCycles();
	}

	void Bus::RunHeldCycles()
	{
		// DMA and I/O reached from here find nothing held.
		unsigned cycles = std::exchange(m_HeldCycles, 0u);
		// Advance in steps shorter than HBlank, so each HBlank and VBlank
		// runs its DMA before the next line.
		constexpr unsigned MaxStep = 64;
		while (cycles)
		{
			unsigned step = std::min(cycles, MaxStep);
			const auto enabledTimers = m_InterruptEnable & TimerIrqs;
			const bool waitingForTimer = enabledTimers && !(m_InterruptFlags & enabledTimers);
			if (waitingForTimer) step = std::min(step, Timer.CyclesToOverflow());
			cycles -= step;
			const auto video = Video.Tick(step);
			const auto timers = Timer.Tick(step);
			// IF is visible immediately. The CPU samples the timer IRQ later.
			// Account for cycles already elapsed since the overflow in this batch.
			if (waitingForTimer && (timers.interrupts & m_InterruptEnable))
				m_TimerIrqDelay = TimerIrqLatency - std::min(cycles, TimerIrqLatency);
			m_InterruptFlags |= video.interrupts | timers.interrupts;
			for (int timer = 0; timer < 2; ++timer)
			{
				const unsigned requests = Sound.TimerOverflow(timer, timers.overflows[timer]);
				if (requests & 1) TriggerSoundDma(Apu::FifoA);
				if (requests & 2) TriggerSoundDma(Apu::FifoB);
			}
			Sound.Tick(step);
			if (video.vblank) TriggerDma(1);
			if (video.hblank) TriggerDma(2);
		}
		if (m_InterruptEnable & m_InterruptFlags) m_Halted = false;
		m_CyclesToEvent = std::min({ Video.CyclesToEvent(), Timer.CyclesToOverflow(), Sound.CyclesToSample() });
	}

	void Bus::BeginInstruction(uint32_t pc, uint32_t size)
	{
		m_InstructionAddress = pc;
		m_InstructionThumb = size == 2;
		// The BIOS keeps the word two instructions ahead in its prefetch.
		m_ExecutingBios = pc < BiosSize;
		if (m_ExecutingBios) m_BiosLatch = BiosWord(pc + 2 * size);
	}

	void Bus::LeaveBios(uint32_t exit)
	{
		m_BiosLatch = BiosWord(exit + 8);
	}

	std::optional<uint32_t> Bus::Fetch(uint32_t address, bool thumb) const
	{
		if (address < BiosSize)
		{
			const uint32_t word = BiosWord(address);
			return thumb ? (word >> ((address & 2) * 8)) & 0xFFFF : word;
		}
		// Code nearly always runs from the cartridge ROM or RAM, so read
		// those directly. Everything else takes the full read path.
		const uint32_t size = thumb ? 2 : 4;
		if (const uint8_t* code = (address & (size - 1)) ? nullptr : CodeAt(address, size))
		{
			if (thumb) return static_cast<uint32_t>(code[0] | (code[1] << 8));
			return uint32_t(code[0])
				| (uint32_t(code[1]) << 8)
				| (uint32_t(code[2]) << 16)
				| (uint32_t(code[3]) << 24);
		}
		if (thumb) return ReadHalfword(address);
		return ReadWord(address);
	}

	const uint8_t* Bus::CodeAt(uint32_t address, uint32_t size) const
	{
		switch (address >> 24)
		{
			case 0x02: return m_Ewram.data() + (address & 0x3FFFF);
			case 0x03: return m_Iwram.data() + (address & 0x7FFF);
			case 0x06: return Video.Vram.data() + (Mirror(address) - VramBase);
			case 0x08: case 0x09: case 0x0A: case 0x0B: case 0x0C:
			{
				// Not 0x0D, which may be EEPROM, and not the GPIO port, which
				// a clock can cover. Past the end the bus reads its address.
				const uint32_t offset = address & 0x01FFFFFF;
				const uint32_t port = Rtc::PortBase - RomBase;
				if (offset + size > m_Rom.size() || (offset < port + 6 && offset + size > port)) return nullptr;
				return m_Rom.data() + offset;
			}
			default:
				return nullptr;
		}
	}

	uint16_t Bus::RomHalfword(uint32_t offset) const
	{
		offset &= ~1u;
		// A readable GPIO port covers the ROM under it.
		if (Rtc::Contains(RomBase + offset))
		{
			if (const auto port = Clock.ReadPort(RomBase + offset)) return *port;
		}
		if (offset + 1 < m_Rom.size()) return static_cast<uint16_t>(m_Rom[offset] | (m_Rom[offset + 1] << 8));
		// Past the end the cartridge bus still holds the address it was sent.
		return static_cast<uint16_t>(offset >> 1);
	}

	std::optional<uint16_t> Bus::PatchRom(uint32_t offset, uint16_t value)
	{
		offset &= ~1u;
		if (offset + 1 >= m_Rom.size()) return std::nullopt;
		const uint16_t old = static_cast<uint16_t>(m_Rom[offset] | (m_Rom[offset + 1] << 8));
		m_Rom[offset] = static_cast<uint8_t>(value);
		m_Rom[offset + 1] = static_cast<uint8_t>(value >> 8);
		return old;
	}

	uint32_t Bus::OpenBus() const
	{
		// The last prefetched opcode (GBATEK "Unpredictable Things"). Thumb
		// fills the word with one or two halfwords, depending on the region.
		const uint32_t pc = m_InstructionAddress;
		if (!m_InstructionThumb) return Fetch(pc + 8, false).value_or(0);
		const auto half = [this](uint32_t address) { return Fetch(address, true).value_or(0); };
		switch (pc >> 24)
		{
			case 0x00: case 0x03: case 0x07:
				// BIOS, IWRAM and OAM. IWRAM really keeps an older halfword
				// in place of the one before or after.
				return (pc & 2) ? (half(pc + 4) << 16) | half(pc + 2) : (half(pc + 6) << 16) | half(pc + 4);
			default:
				return half(pc + 4) * 0x10001u;
		}
	}

	uint32_t Bus::BiosData(uint32_t address) const
	{
		return m_ExecutingBios ? BiosWord(address) : m_BiosLatch;
	}

	const uint8_t* Bus::Ram(uint32_t address, uint32_t size) const
	{
		const auto find = [=](uint32_t base, const uint8_t* data, size_t length) -> const uint8_t*
		{
			return size <= length && address - base <= length - size ? data + (address - base) : nullptr;
		};
		if (auto data = find(EwramBase, m_Ewram.data(), m_Ewram.size())) return data;
		if (auto data = find(IwramBase, m_Iwram.data(), m_Iwram.size())) return data;
		if (auto data = find(VramBase, Video.Vram.data(), Video.Vram.size())) return data;
		return find(OamBase, Video.Oam.data(), Video.Oam.size());
	}

	uint8_t* Bus::Ram(uint32_t address, uint32_t size)
	{
		return const_cast<uint8_t*>(std::as_const(*this).Ram(address, size));
	}

	bool Bus::CanWriteWords(uint32_t address, uint32_t size) const
	{
		// Each word mirrors separately, so a block may wrap within its region.
		if (address & 3) return false;
		for (uint32_t i = 0; i < size; i += 4)
		{
			if (!CanWriteWord(Mirror(address + i))) return false;
		}
		return true;
	}

	bool Bus::CanWriteWord(uint32_t address) const
	{
		return IsRegisterPair(address) || SaveMemory::Contains(address) || ((IsUnused(address) || IsReadOnly(address)) && !(address & 3)) ||
			(!(address & 3) && address - PaletteBase <= 1020) || Ram(address, 4);
	}

	bool Bus::WriteByte(uint32_t address, uint8_t value)
	{
		// EEPROM only takes halfwords.
		if (IsEeprom(address)) return true;
		address = Mirror(address);
		if (MgbaDebug::Contains(address)) Debug.WriteByte(address, value);
		if (IsUnused(address) || IsReadOnly(address)) return true;
		if (SaveMemory::Contains(address))
		{
			Save.Write(address, value);
			return true;
		}
		// Byte stores to BG VRAM and palette RAM drive both byte lanes.
		// OBJ VRAM and OAM ignore them.
		if (address - OamBase < Video.Oam.size() ||
			(address - VramBase < Video.Vram.size() && address - VramBase >= Video.ObjectVramOffset())) return true;
		if (address - VramBase < Video.Vram.size() || address - PaletteBase < 1024)
		{
			return WriteHalfword(address & ~1u, static_cast<uint16_t>(value * 0x101));
		}
		if (IsKnownIo(address & ~1u))
		{
			WriteIoByte(address, value);
			return true;
		}
		uint8_t* ram = Ram(address, 1);
		if (!ram) return false;
		*ram = value;
		return true;
	}

	std::optional<uint8_t> Bus::ReadByte(uint32_t address) const
	{
		if (IsEeprom(address)) return static_cast<uint8_t>(address & 1 ? 0 : Save.ReadEeprom());
		address = Mirror(address);
		if (address < BiosSize) return static_cast<uint8_t>(BiosData(address) >> ((address & 3) * 8));
		if (SaveMemory::Contains(address)) return Save.Read(address);
		if (IsUnused(address)) return Debug.ReadByte(address).value_or(static_cast<uint8_t>(OpenBus() >> ((address & 3) * 8)));
		if (const uint8_t* ram = Ram(address, 1)) return *ram;
		if (address - PaletteBase < 1024 || IsKnownIo(address & ~1u))
		{
			const auto value = ReadHalfword(address & ~1u);
			if (value) return static_cast<uint8_t>(*value >> ((address & 1) * 8));
		}
		if (IsRom(address)) return static_cast<uint8_t>(RomHalfword(address - RomBase) >> ((address & 1) * 8));
		return std::nullopt;
	}

	bool Bus::WriteHalfword(uint32_t address, uint16_t value)
	{
		if (IsEeprom(address))
		{
			Save.WriteEeprom(value);
			return true;
		}
		address = Mirror(address);
		if (address & 1)
		{
			return false;
		}
		if (SaveMemory::Contains(address))
		{
			Save.Write(address, static_cast<uint8_t>(value));
		}
		else if (MgbaDebug::Contains(address))
		{
			Debug.WriteHalfword(address, value);
		}
		else if (Rtc::Contains(address))
		{
			Clock.WritePort(address, value);
		}
		else if (IsUnused(address) || IsReadOnly(address))
		{
			// Nothing is there to store it.
		}
		else if (IsKnownIo(address))
		{
			WriteIo(address, value);
		}
		else if ((address - PaletteBase) / 2 < Video.Palette.size())
		{
			Video.Palette[(address - PaletteBase) / 2] = value;
		}
		else if (uint8_t* ram = Ram(address, 2))
		{
			ram[0] = static_cast<uint8_t>(value);
			ram[1] = static_cast<uint8_t>(value >> 8);
		}
		else
		{
			return false;
		}
		return true;
	}

	void Bus::WriteIo(uint32_t address, uint16_t value)
	{
		// The write lands at the right time, and may move the next event.
		Sync();
		m_CyclesToEvent = 0;
		if (address == DisplayControl)
		{
			Video.WriteControl(value);
		}
		else if (address == DisplayControl + 2)
		{
			Video.GreenSwap = value & 1;
		}
		else if (address == DisplayStatus)
		{
			Video.StatusControl = value & 0xFF38;
		}
		else if (address - BackgroundControl < 8)
		{
			// Bit 13 selects affine wraparound, so only BG2 and BG3 keep it.
			const size_t background = (address - BackgroundControl) / 2;
			Video.BackgroundControl[background] = value & (background < 2 ? 0xDFFF : 0xFFFF);
		}
		else if (address - BackgroundOffsets < 16)
		{
			const size_t background = (address - BackgroundOffsets) / 4;
			auto& offsets = (address & 2) ? Video.VerticalOffset : Video.HorizontalOffset;
			offsets[background] = value & 0x1FF;
		}
		else if (address - Affine < 32)
		{
			Video.WriteAffine((address - Affine) / 2, value);
		}
		else if (address - WindowBounds < 8)
		{
			Video.WindowBounds[(address - WindowBounds) / 2] = value;
		}
		else if (address == WindowInside)
		{
			Video.WindowInside = value & 0x3F3F;
		}
		else if (address == WindowOutside)
		{
			Video.WindowOutside = value & 0x3F3F;
		}
		else if (address == Mosaic)
		{
			Video.Mosaic = value;
		}
		else if (address == BlendControl)
		{
			Video.BlendControl = value & 0x3FFF;
		}
		else if (address == BlendAlpha)
		{
			Video.BlendAlpha = value & 0x1F1F;
		}
		else if (address == BlendBrightness)
		{
			Video.BlendBrightness = value & 0x1F;
		}
		else if (Apu::Contains(address))
		{
			Sound.WriteHalfword(address, value);
		}
		else if (address - DmaChannel::Base < 4 * DmaChannel::Size)
		{
			const uint32_t offset = address - DmaChannel::Base;
			auto& channel = m_Dma[offset / DmaChannel::Size];
			const bool enabled = channel.Control & DmaChannel::Enable;
			channel.WriteRegister(offset % DmaChannel::Size, value);
			if (!enabled && (channel.Control & DmaChannel::Enable))
			{
				StartDma(static_cast<int>(offset / DmaChannel::Size));
			}
		}
		else if (Timers::Contains(address))
		{
			Timer.WriteHalfword(address, value);
		}
		else if (address - Serial < 2 * m_Serial.size())
		{
			// No link cable is connected. A normal mode transfer that the GBA
			// clocks itself (SIOCNT bits 0 and 7) finishes at once.
			const bool normalMode = !(m_SerialMode & 0x8000) && !(value & 0x2000);
			if (address == SerialControl && normalMode && (value & 0x81) == 0x81)
			{
				value &= ~0x80;
				if (value & 0x4000) m_InterruptFlags |= 0x80;
			}
			m_Serial[(address - Serial) / 2] = value;
		}
		else if (address == JoyControl)
		{
			m_JoyControl = value & 0x47;
		}
		else if (address - Joybus < 2 * m_Joybus.size())
		{
			m_Joybus[(address - Joybus) / 2] = value;
		}
		else if (address == KeyControl)
		{
			m_KeyControl = value & 0xC3FF;
		}
		else if (address == WaitControl)
		{
			// Bit 15 is read-only, and clear for a GBA cartridge.
			m_WaitControl = value & 0x5FFF;
		}
		else if (address == PostBoot)
		{
			m_PostBoot = value & 1;
			// The high byte is HALTCNT. Halt and stop both wait for an interrupt here.
			Halt();
		}
		else if (address == SerialMode)
		{
			// Bits 9-13 are unused.
			m_SerialMode = value & 0xC1FF;
		}
		else if (address == InterruptEnable)
		{
			m_InterruptEnable = value & 0x3FFF;
		}
		else if (address == InterruptFlags)
		{
			// Writing a 1 acknowledges that request.
			m_InterruptFlags &= ~value;
		}
		else if (address == InterruptMasterEnable)
		{
			m_InterruptMasterEnable = value & 1;
		}
		// VCOUNT and KEYINPUT are read-only, and nothing stores the unused halfwords.
	}

	void Bus::WriteIoByte(uint32_t address, uint8_t value)
	{
		Sync();
		m_CyclesToEvent = 0;
		const uint32_t even = address & ~1u;
		const unsigned shift = (address & 1) * 8;
		if (even == InterruptFlags)
		{
			// Only the bits written as 1 are acknowledged.
			WriteIo(even, static_cast<uint16_t>(value << shift));
		}
		else if (even == PostBoot)
		{
			if (address & 1) Halt(); // HALTCNT
			else m_PostBoot = value & 1;
		}
		else if (address - Apu::FifoA < 8)
		{
			// A FIFO takes the byte alone, not the halfword around it.
			Sound.WriteFifoByte(address, value);
		}
		else
		{
			const uint16_t mask = static_cast<uint16_t>(0xFF << shift);
			WriteIo(even, static_cast<uint16_t>((IoLatch(even) & ~mask) | (value << shift)));
		}
	}

	uint16_t Bus::IoLatch(uint32_t address) const
	{
		if (address - BackgroundOffsets < 16)
		{
			const auto& offsets = (address & 2) ? Video.VerticalOffset : Video.HorizontalOffset;
			return offsets[(address - BackgroundOffsets) / 4];
		}
		if (address - Affine < 32) return Video.Affine[(address - Affine) / 2];
		if (address - WindowBounds < 8) return Video.WindowBounds[(address - WindowBounds) / 2];
		if (address == Mosaic) return Video.Mosaic;
		if (address == BlendBrightness) return Video.BlendBrightness;
		if (Apu::Contains(address)) return Sound.Written(address);
		// The low half of a timer reads its counter, not the reload value.
		if (Timers::Contains(address) && !(address & 2)) return Timer.Reload(address);
		if (address - DmaChannel::Base < 4 * DmaChannel::Size)
		{
			const uint32_t offset = address - DmaChannel::Base;
			const auto& channel = m_Dma[offset / DmaChannel::Size];
			switch (offset % DmaChannel::Size)
			{
				case 0: return static_cast<uint16_t>(channel.Source);
				case 2: return static_cast<uint16_t>(channel.Source >> 16);
				case 4: return static_cast<uint16_t>(channel.Destination);
				case 6: return static_cast<uint16_t>(channel.Destination >> 16);
				case 8: return channel.Count;
				default: return channel.Control;
			}
		}
		return ReadIo(address).value_or(0);
	}

	std::optional<uint16_t> Bus::ReadIo(uint32_t address) const
	{
		Sync();
		if (address == DisplayControl) return Video.Control;
		if (address == DisplayControl + 2) return Video.GreenSwap;
		if (address == DisplayStatus) return Video.Status();
		if (address == VerticalCount) return Video.Line();
		if (address - BackgroundControl < 8) return Video.BackgroundControl[(address - BackgroundControl) / 2];
		if (address == WindowInside) return Video.WindowInside;
		if (address == WindowOutside) return Video.WindowOutside;
		if (address == BlendControl) return Video.BlendControl;
		if (address == BlendAlpha) return Video.BlendAlpha;
		// The other video registers are write-only, and the gaps between them unused.
		if (address - DisplayControl < 0x60) return std::nullopt;
		if (Apu::Contains(address)) return Sound.ReadHalfword(address);
		if (address - DmaChannel::Base < 4 * DmaChannel::Size)
		{
			const uint32_t offset = address - DmaChannel::Base;
			return m_Dma[offset / DmaChannel::Size].ReadRegister(offset % DmaChannel::Size);
		}
		if (address - DisplayControl < 0x100) return std::nullopt; // Unused after DMA3
		if (Timers::Contains(address)) return Timer.ReadHalfword(address);
		if (address - Serial < 2 * m_Serial.size()) return m_Serial[(address - Serial) / 2];
		if (address == JoyControl) return m_JoyControl;
		if (address - Joybus < 2 * m_Joybus.size()) return m_Joybus[(address - Joybus) / 2];
		if (address == KeyInput) return static_cast<uint16_t>(~m_Keys & 0x3FF);
		if (address == KeyControl) return m_KeyControl;
		if (address == WaitControl) return m_WaitControl;
		if (address == PostBoot) return m_PostBoot;
		if (address == SerialMode) return m_SerialMode;
		if (address == InterruptEnable) return m_InterruptEnable;
		if (address == InterruptFlags) return m_InterruptFlags;
		if (address == InterruptMasterEnable) return m_InterruptMasterEnable;
		return uint16_t(0);
	}

	std::optional<uint16_t> Bus::ReadHalfword(uint32_t address) const
	{
		if (IsEeprom(address)) return Save.ReadEeprom();
		address = Mirror(address);
		if (address & 1)
		{
			return std::nullopt;
		}
		if (address < BiosSize) return static_cast<uint16_t>(BiosData(address) >> ((address & 2) * 8));
		if (SaveMemory::Contains(address)) return static_cast<uint16_t>(Save.Read(address) * 0x0101);
		if (IsUnused(address))
		{
			const auto low = Debug.ReadByte(address);
			const auto high = Debug.ReadByte(address + 1);
			if (low && high) return static_cast<uint16_t>(*low | (*high << 8));
			return static_cast<uint16_t>(OpenBus() >> ((address & 2) * 8));
		}
		if (IsRom(address)) return RomHalfword(address - RomBase);
		if (IsKnownIo(address)) return ReadIo(address).value_or(static_cast<uint16_t>(OpenBus() >> ((address & 2) * 8)));
		if ((address - PaletteBase) / 2 < Video.Palette.size())
		{
			return Video.Palette[(address - PaletteBase) / 2];
		}
		if (const uint8_t* ram = Ram(address, 2))
		{
			return static_cast<uint16_t>(ram[0] | (ram[1] << 8));
		}
		return std::nullopt;
	}

	bool Bus::CanReadWord(uint32_t address) const
	{
		address = Mirror(address);
		if (address < BiosSize) return !(address & 3);
		if (SaveMemory::Contains(address)) return true;
		if (IsUnused(address)) return !(address & 3);
		if (IsRegisterPair(address) || (address - PaletteBase <= 1020 && !(address & 3))) return true;
		if (Ram(address, 4))
		{
			return true;
		}

		return IsRom(address);
	}

	std::optional<uint32_t> Bus::ReadWord(uint32_t address) const
	{
		// A word is two halfword accesses to EEPROM, low half first.
		if (IsEeprom(address))
		{
			const uint32_t low = Save.ReadEeprom();
			return low | (uint32_t(Save.ReadEeprom()) << 16);
		}
		address = Mirror(address);
		if (!CanReadWord(address))
		{
			return std::nullopt;
		}

		if (address < BiosSize) return BiosData(address);
		if (SaveMemory::Contains(address)) return Save.Read(address) * 0x01010101u;
		if (IsUnused(address))
		{
			return uint32_t(ReadHalfword(address).value()) | (uint32_t(ReadHalfword(address + 2).value()) << 16);
		}
		if (IsRegisterPair(address) || address - PaletteBase <= 1020)
		{
			return uint32_t(ReadHalfword(address).value()) | (uint32_t(ReadHalfword(address + 2).value()) << 16);
		}
		const uint8_t* data = Ram(address, 4);
		if (!data)
		{
			const uint32_t offset = address - RomBase;
			return RomHalfword(offset) | (uint32_t(RomHalfword(offset + 2)) << 16);
		}
		return uint32_t(data[0])
			| (uint32_t(data[1]) << 8)
			| (uint32_t(data[2]) << 16)
			| (uint32_t(data[3]) << 24);
	}

	std::optional<uint32_t> Bus::ReadArmData(uint32_t address, bool byte, uint32_t pc) const
	{
		// On the unused bus, ARM data reads see the prefetched instruction.
		// Keep unmapped peripherals and missing cartridge data unsupported.
		const bool unused = (address >= 0x00004000 && address < 0x02000000) || address >= 0x10000000;
		if (byte && !unused)
		{
			return ReadByte(address);
		}
		if (SaveMemory::Contains(address)) return Save.Read(address) * 0x01010101u;
		const auto word = ReadWord(unused ? pc + 8 : address & ~3u);
		if (!word) return std::nullopt;

		// LDR rotates an aligned word according to the original address.
		const uint32_t rotated = std::rotr(*word, static_cast<int>((address & 3) * 8));
		return byte ? rotated & 0xFF : rotated;
	}

	bool Bus::WriteWord(uint32_t address, uint32_t value)
	{
		if (IsEeprom(address))
		{
			Save.WriteEeprom(static_cast<uint16_t>(value));
			Save.WriteEeprom(static_cast<uint16_t>(value >> 16));
			return true;
		}
		address = Mirror(address);
		if (!CanWriteWord(address)) return false;
		if (Rtc::Contains(address))
		{
			return WriteHalfword(address, static_cast<uint16_t>(value)) &&
				WriteHalfword(address + 2, static_cast<uint16_t>(value >> 16));
		}
		if (IsReadOnly(address)) return true;
		if (IsUnused(address))
		{
			return WriteHalfword(address, static_cast<uint16_t>(value)) &&
				WriteHalfword(address + 2, static_cast<uint16_t>(value >> 16));
		}
		if (SaveMemory::Contains(address))
		{
			Save.Write(address, static_cast<uint8_t>(value));
			return true;
		}
		if (IsRegisterPair(address) || address - PaletteBase <= 1020)
		{
			return WriteHalfword(address, static_cast<uint16_t>(value)) &&
				WriteHalfword(address + 2, static_cast<uint16_t>(value >> 16));
		}
		uint8_t* data = Ram(address, 4);

		for (size_t i = 0; i < 4; ++i)
		{
			data[i] = static_cast<uint8_t>(value >> (8 * i));
		}
		return true;
	}

	bool Bus::StoreHalfword(uint32_t address, uint16_t value)
	{
		if (SaveMemory::Contains(address)) return WriteByte(address, static_cast<uint8_t>(value >> ((address & 1) * 8)));
		return WriteHalfword(address & ~1u, value);
	}

	bool Bus::StoreWord(uint32_t address, uint32_t value)
	{
		if (SaveMemory::Contains(address)) return WriteByte(address, static_cast<uint8_t>(value >> ((address & 3) * 8)));
		return WriteWord(address & ~3u, value);
	}

	std::optional<uint32_t> Bus::LoadWord(uint32_t address) const
	{
		if (SaveMemory::Contains(address)) return Save.Read(address) * 0x01010101u;
		return ReadWord(address & ~3u);
	}

	std::optional<uint16_t> Bus::LoadHalfword(uint32_t address) const
	{
		if (SaveMemory::Contains(address)) return static_cast<uint16_t>(Save.Read(address) * 0x0101);
		return ReadHalfword(address & ~1u);
	}

	template<class Self, class Archive>
	void Bus::Serialize(Self& self, Archive& state)
	{
		state(self.m_Ewram);
		state(self.m_Iwram);
		state(self.m_DmaLatch);
		state(self.m_SerialMode);
		state(self.m_Serial);
		state(self.m_JoyControl);
		state(self.m_Joybus);
		state(self.m_KeyControl);
		state(self.m_WaitControl);
		state(self.m_PostBoot);
		state(self.m_InterruptEnable);
		state(self.m_InterruptFlags);
		state(self.m_TimerIrqDelay);
		state(self.m_InterruptMasterEnable);
		state(self.m_Halted);
		state(self.IntrWaitMask);
		state(self.m_ExecutingBios);
		state(self.m_InstructionAddress);
		state(self.m_InstructionThumb);
		state(self.m_BiosLatch);
	}

	void Bus::SaveState(State::Writer& state) const
	{
		// Held cycles aren't in the state, so run them first.
		Sync();
		Serialize(*this, state);
		for (const auto& channel : m_Dma) channel.SaveState(state);
		Video.SaveState(state);
		Sound.SaveState(state);
		Save.SaveState(state);
		Clock.SaveState(state);
		Timer.SaveState(state);
		Debug.SaveState(state);
	}

	void Bus::LoadState(State::Reader& state)
	{
		Serialize(*this, state);
		for (auto& channel : m_Dma) channel.LoadState(state);
		Video.LoadState(state);
		Sound.LoadState(state);
		Save.LoadState(state);
		Clock.LoadState(state);
		Timer.LoadState(state);
		Debug.LoadState(state);
		m_HeldCycles = m_CyclesToEvent = 0;
	}
}
