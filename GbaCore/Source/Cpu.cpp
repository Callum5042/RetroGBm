#include "GbaCore/Cpu.h"
#include "GbaCore/Bios.h"
#include "GbaCore/Instructions.h"

#include <utility>

namespace Gba
{
	uint32_t Cpu::GetRegister(uint8_t index) const
	{
		switch (index)
		{
			case 13: return StackPointer;
			case 14: return LinkRegister;
			case 15: return ProgramCounter;
			default: return Registers.at(index);
		}
	}

	void Cpu::SetRegister(uint8_t index, uint32_t value)
	{
		switch (index)
		{
			case 13: StackPointer = value; break;
			case 14: LinkRegister = value; break;
			case 15: ProgramCounter = value & (IsThumb() ? ~1u : ~3u); break;
			default: Registers.at(index) = value; break;
		}
	}

	// LDM/STM with the S bit can access the User bank without changing mode.
	uint32_t Cpu::GetUserRegister(uint8_t index) const
	{
		if (m_Bank == 1 && index >= 8 && index <= 12) return m_AlternateHigh[index - 8];
		if (m_Bank != 0 && index == 13) return m_Banks[0].sp;
		if (m_Bank != 0 && index == 14) return m_Banks[0].lr;
		return GetRegister(index);
	}

	void Cpu::SetUserRegister(uint8_t index, uint32_t value)
	{
		if (m_Bank == 1 && index >= 8 && index <= 12) m_AlternateHigh[index - 8] = value;
		else if (m_Bank != 0 && index == 13) m_Banks[0].sp = value;
		else if (m_Bank != 0 && index == 14) m_Banks[0].lr = value;
		else SetRegister(index, value);
	}

	bool Cpu::GetFlag(CpuFlag flag) const
	{
		return (m_Cpsr & static_cast<uint32_t>(flag)) != 0;
	}

	void Cpu::SetFlag(CpuFlag flag, bool value)
	{
		const auto mask = static_cast<uint32_t>(flag);
		m_Cpsr = value ? m_Cpsr | mask : m_Cpsr & ~mask;
	}

	void Cpu::SetThumb(bool thumb)
	{
		m_Cpsr = thumb ? m_Cpsr | 0x20u : m_Cpsr & ~0x20u;
	}

	std::optional<size_t> Cpu::ModeBank(uint32_t cpsr)
	{
		switch (cpsr & 0x1F)
		{
			case 0x10: // User and System share registers.
			case 0x1F: return 0;
			case 0x11: return 1; // FIQ
			case 0x12: return 2; // IRQ
			case 0x13: return 3; // Supervisor
			case 0x17: return 4; // Abort
			case 0x1B: return 5; // Undefined
			default: return std::nullopt;
		}
	}

	template<class Self, class Archive>
	void Cpu::Serialize(Self& self, Archive& state)
	{
		state(self.Registers);
		state(self.StackPointer);
		state(self.ProgramCounter);
		state(self.LinkRegister);
		state(self.m_Cpsr);
		for (auto& bank : self.m_Banks)
		{
			state(bank.sp);
			state(bank.lr);
			state(bank.savedStatus);
		}
		state(self.m_AlternateHigh);
	}

	void Cpu::SaveState(State::Writer& state) const
	{
		Serialize(*this, state);
	}

	void Cpu::LoadState(State::Reader& state)
	{
		Serialize(*this, state);
		// The bank in use follows from the mode.
		const auto bank = ModeBank(m_Cpsr);
		if (!bank) throw State::InvalidState("Invalid CPU mode in the save state");
		m_Bank = *bank;
	}

	bool Cpu::SetCpsr(uint32_t value)
	{
		const auto mode = ModeBank(value);
		if (!mode) return false;
		const size_t bank = *mode;

		if (bank != m_Bank)
		{
			if (bank == 1 || m_Bank == 1)
			{
				for (size_t i = 0; i < m_AlternateHigh.size(); ++i)
				{
					std::swap(Registers[8 + i], m_AlternateHigh[i]);
				}
			}
			m_Banks[m_Bank].sp = StackPointer;
			m_Banks[m_Bank].lr = LinkRegister;
			m_Bank = bank;
			StackPointer = m_Banks[bank].sp;
			LinkRegister = m_Banks[bank].lr;
		}
		m_Cpsr = value;
		return true;
	}

	bool Cpu::WriteStatus(bool saved, uint32_t fields, uint32_t value)
	{
		if (saved && !HasSpsr()) return false;

		uint32_t mask = (fields & 8) ? 0xF0000000u : 0;
		if ((fields & 1) && (m_Cpsr & 0x1F) != 0x10)
		{
			// Only BX and exception returns can change the active T bit.
			mask |= saved ? 0xFFu : 0xDFu;
		}
		if (saved)
		{
			m_Banks[m_Bank].savedStatus = (GetSpsr() & ~mask) | (value & mask);
			return true;
		}
		return SetCpsr((m_Cpsr & ~mask) | (value & mask));
	}

	bool Cpu::RestoreStatus()
	{
		return HasSpsr() && SetCpsr(GetSpsr());
	}

	void Cpu::SkipBios()
	{
		*this = {};
		m_Banks[2].sp = 0x03007FA0; // IRQ
		m_Banks[3].sp = 0x03007FE0; // Supervisor
		StackPointer = 0x03007F00; // System
	}

	void Cpu::EnterIrq()
	{
		const uint32_t status = m_Cpsr;
		SetCpsr((status & ~0x3Fu) | 0x80u | 0x12u);
		m_Banks[m_Bank].savedStatus = status;
		LinkRegister = ProgramCounter + 4;
		ProgramCounter = IrqVector;
	}

	bool Cpu::ConditionPassed(uint8_t condition) const
	{
		const bool n = GetFlag(CpuFlag::Negative);
		const bool z = GetFlag(CpuFlag::Zero);
		const bool c = GetFlag(CpuFlag::Carry);
		const bool v = GetFlag(CpuFlag::Overflow);
		switch (condition)
		{
			case 0x0: return z;              // EQ
			case 0x1: return !z;             // NE
			case 0x2: return c;              // CS
			case 0x3: return !c;             // CC
			case 0x4: return n;              // MI
			case 0x5: return !n;             // PL
			case 0x6: return v;              // VS
			case 0x7: return !v;             // VC
			case 0x8: return c && !z;        // HI
			case 0x9: return !c || z;        // LS
			case 0xA: return n == v;         // GE
			case 0xB: return n != v;         // LT
			case 0xC: return !z && n == v;   // GT
			case 0xD: return z || n != v;    // LE
			case 0xE: return true;           // AL
			default: return false;
		}
	}

	bool Cpu::ExecuteThumb(Bus& bus, uint16_t opcode)
	{
		if ((opcode & 0xFF87) == 0x4700)
		{
			Op::BranchExchange(*this, (opcode >> 3) & 15);
			return true;
		}
		if ((opcode & 0xF000) == 0xA000)
		{
			Op::ThumbLoadAddress(*this, opcode);
			return true;
		}
		if ((opcode & 0xF800) == 0x4800)
		{
			return Op::ThumbLoadPCRelative(*this, bus, opcode);
		}
		if ((opcode & 0xFF00) == 0xB000)
		{
			Op::ThumbAdjustStack(*this, opcode);
			return true;
		}
		if ((opcode & 0xFF00) == 0xDF00)
		{
			return Op::SoftwareInterrupt(*this, bus, static_cast<uint8_t>(opcode));
		}
		if ((opcode & 0xF000) == 0xD000)
		{
			return Op::ThumbConditionalBranch(*this, opcode);
		}
		if ((opcode & 0xF800) == 0xE000)
		{
			Op::ThumbBranch(*this, opcode);
			return true;
		}
		if ((opcode & 0xF000) == 0xF000)
		{
			Op::ThumbBranchWithLink(*this, opcode);
			return true;
		}

		const auto arm = Op::ThumbToArm(opcode);
		return arm && ExecuteArm(bus, *arm);
	}

	bool Cpu::Execute(Bus& bus, uint32_t opcode)
	{
		if (IsThumb())
		{
			return ExecuteThumb(bus, static_cast<uint16_t>(opcode));
		}

		const uint8_t condition = static_cast<uint8_t>(opcode >> 28);
		if (condition == 0xF) // Reserved on ARMv4T
		{
			return false;
		}
		if (!ConditionPassed(condition))
		{
			ProgramCounter += 4;
			return true;
		}
		return ExecuteArm(bus, opcode);
	}

	bool Cpu::ExecuteArm(Bus& bus, uint32_t opcode)
	{
		opcode &= 0x0FFFFFFF;
		if ((opcode >> 24) == 0xF) // SWI, with the function in the comment's top byte
		{
			return Op::SoftwareInterrupt(*this, bus, static_cast<uint8_t>(opcode >> 16));
		}
		if ((opcode & 0x0FFFFFF0) == 0x012FFF10)
		{
			Op::BranchExchange(*this, opcode & 15);
			return true;
		}
		if ((opcode & 0x0FBF0FFF) == 0x010F0000)
		{
			return Op::ReadStatus(*this, opcode);
		}
		if ((opcode & 0x0FB0FFF0) == 0x0120F000 || (opcode & 0x0FB0F000) == 0x0320F000)
		{
			return Op::WriteStatus(*this, opcode);
		}

		if ((opcode & 0x0FC000F0) == 0x00000090)
		{
			return Op::Multiply(*this, opcode);
		}
		if ((opcode & 0x0F8000F0) == 0x00800090)
		{
			return Op::MultiplyLong(*this, opcode);
		}

		// Bits 7 and 4 both set in the register form select other instruction
		// families (including halfword transfers and multiplies).
		const bool immediate = (opcode >> 25) == 1;
		const bool shiftedRegister = (opcode >> 25) == 0 && (opcode & 0x90) != 0x90;
		if (immediate || shiftedRegister)
		{
			return Op::DataProcessing(*this, opcode);
		}

		if ((opcode >> 26) == 1)
		{
			return Op::SingleDataTransfer(*this, bus, opcode);
		}

		if ((opcode & 0x0FB00FF0) == 0x01000090)
		{
			return Op::Swap(*this, bus, opcode);
		}

		if ((opcode & 0x0E000090) == 0x90 && (opcode & 0x60))
		{
			return Op::HalfwordTransfer(*this, bus, opcode);
		}

		// LDM / STM, including POP and PUSH.
		if ((opcode >> 25) == 4)
		{
			return Op::BlockDataTransfer(*this, bus, opcode);
		}

		switch (opcode >> 24)
		{
			case 0xA:
				Op::Branch(*this, opcode);
				return true;
			case 0xB:
				Op::BranchWithLink(*this, opcode);
				return true;
			default:
				return false;
		}
	}
}
