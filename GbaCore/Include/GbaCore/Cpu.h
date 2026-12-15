#pragma once

#include "GbaCore/State.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace Gba
{
	class Bus;

	enum class CpuFlag : uint32_t
	{
		Negative = 1u << 31,
		Zero = 1u << 30,
		Carry = 1u << 29,
		Overflow = 1u << 28
	};

	class Cpu
	{
	public:
		std::array<uint32_t, 13> Registers = {}; // R0-R12
		uint32_t StackPointer = 0; // R13
		uint32_t ProgramCounter = 0;
		uint32_t LinkRegister = 0; // R14
		bool IsThumb() const { return (m_Cpsr & 0x20) != 0; }
		uint32_t InstructionSize() const { return IsThumb() ? 2 : 4; }
		void SetThumb(bool thumb);
		uint32_t GetCpsr() const { return m_Cpsr; }
		bool HasSpsr() const { return m_Bank != 0; }
		uint32_t GetSpsr() const { return m_Banks[m_Bank].savedStatus; }
		bool WriteStatus(bool saved, uint32_t fields, uint32_t value);
		bool RestoreStatus();
		// The registers the BIOS leaves before it jumps to the cartridge.
		void SkipBios();
		bool IrqDisabled() const { return (m_Cpsr & 0x80) != 0; }
		// Enter IRQ mode in ARM state at the IRQ vector. Returning with
		// SUBS PC, LR, #4 resumes at the current PC.
		void EnterIrq();

		uint32_t GetRegister(uint8_t index) const;
		void SetRegister(uint8_t index, uint32_t value);
		uint32_t GetUserRegister(uint8_t index) const;
		void SetUserRegister(uint8_t index, uint32_t value);
		bool GetFlag(CpuFlag flag) const;
		void SetFlag(CpuFlag flag, bool value);
		bool ConditionPassed(uint8_t condition) const;

		// False leaves PC on the instruction we couldn't execute.
		bool Execute(Bus& bus, uint32_t opcode);

		void SaveState(State::Writer& state) const;
		void LoadState(State::Reader& state);

	private:
		struct RegisterBank
		{
			uint32_t sp = 0;
			uint32_t lr = 0;
			uint32_t savedStatus = 0;
		};
		uint32_t m_Cpsr = 0x1F; // BIOS skipped, System mode in ARM state
		std::size_t m_Bank = 0;
		std::array<RegisterBank, 6> m_Banks = {};
		std::array<uint32_t, 5> m_AlternateHigh = {}; // R8-R12 across FIQ transitions
		bool SetCpsr(uint32_t value);
		// The register bank of a CPSR's mode, or nullopt for an invalid mode.
		static std::optional<std::size_t> ModeBank(uint32_t cpsr);
		template<class Self, class Archive> static void Serialize(Self& self, Archive& state);
		bool ExecuteArm(Bus& bus, uint32_t opcode);
		bool ExecuteThumb(Bus& bus, uint16_t opcode);
	};
}
