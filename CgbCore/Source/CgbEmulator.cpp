#include "RetroGBm/Pch.h"
#include "RetroGBm/CgbEmulator.h"
#include "RetroGBm/Cpu.h"

#include <vector>
#include <thread>
#include <mutex>
#include <fstream>
#include <chrono>
#include <sstream>

#include "RetroGBm/Cpu.h"
#include "RetroGBm/Ram.h"
#include "RetroGBm/Dma.h"
#include "RetroGBm/Timer.h"
#include "RetroGBm/Joypad.h"
#include "RetroGBm/Sgb.h"
#include "RetroGBm/Display.h"
#include "RetroGBm/Ppu.h"
#include "RetroGBm/Apu.h"
#include "RetroGBm/HighTimer.h"
#include "RetroGBm/SaveStateHeader.h"
#include "RetroGBm/VideoState.h"
#include "RetroGBm/Cheats.h"
#include "RetroGBm/Bootrom.h"

#include "RetroGBm/Cartridge/BaseCartridge.h"
#include "RetroGBm/Cartridge/CartridgeMBC3.h"
#include "RetroGBm/INetworkOutput.h"

#include "RetroGBm/Logger.h"

#include "RetroGBm/md5.h"

using namespace std::chrono_literals;
using namespace std::chrono;

namespace
{
	uint16_t BootDiv(BaseCartridge* cartridge)
	{
		return cartridge && !cartridge->IsColourModeDMG() ? 0x1E2C : 0x2678;
	}
}

CgbEmulator* CgbEmulator::Instance = nullptr;

CgbEmulator::CgbEmulator(IDisplayOutput* display_output, ISoundOutput* sound_output, INetworkOutput* network_output, GbHardwareModel hardware)
	: m_Hardware(hardware)
{
	m_DisplayOutput = display_output;
	m_SoundOutput = sound_output;
	m_NetworkOutput = network_output;

	Instance = this;

	m_Cpu = std::make_unique<Cpu>(m_Cartridge.get());
	m_Timer = std::make_unique<Timer>();
	m_Ram = std::make_unique<Ram>();
	m_Display = std::make_unique<Display>(m_Cartridge.get(), m_DisplayOutput);
	m_Joypad = std::make_unique<Joypad>();

	m_Ppu = std::make_unique<Ppu>(this, m_Cpu.get(), m_Display.get(), m_Cartridge.get());
	m_Dma = std::make_unique<Dma>();
	m_Apu = std::make_unique<Apu>(m_SoundOutput);

	m_Context.cpu = m_Cpu.get();
	m_Context.bus = this;
}

CgbEmulator::CgbEmulator(std::unique_ptr<BaseCartridge> cartridge, ISoundOutput* soundOutput)
{
	// Think this constructor can be removed??

	m_SoundOutput = soundOutput;

	Instance = this;

	m_Cartridge = std::move(cartridge);
	m_Cpu = std::make_unique<Cpu>(m_Cartridge.get());
	m_Timer = std::make_unique<Timer>();
	m_Ram = std::make_unique<Ram>();
	m_Display = std::make_unique<Display>(m_Cartridge.get(), m_DisplayOutput);
	m_Ppu = std::make_unique<Ppu>(this, m_Cpu.get(), m_Display.get(), m_Cartridge.get());
	m_Dma = std::make_unique<Dma>();
	m_Joypad = std::make_unique<Joypad>();
	m_Apu = std::make_unique<Apu>(m_SoundOutput);
	m_Sgb = m_Cartridge && m_Cartridge->SupportsSgb() ? std::make_unique<Sgb>() : nullptr;
	m_Display->AttachSgb(m_Sgb.get());
	m_Display->SetSgbBorderEnabled(m_SgbBorderEnabled);

	m_Context.cpu = m_Cpu.get();
	m_Context.bus = this;
}

CgbEmulator::~CgbEmulator()
{
}

bool CgbEmulator::LoadRom(const std::string& path)
{
	std::ifstream file(path, std::ios::binary);
	if (!file.is_open())
	{
		return false;
	}

	std::vector<uint8_t> data;
	data.clear();
	data.assign(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());

	return LoadRom(data);
}

bool CgbEmulator::LoadRom(const std::vector<uint8_t>& filedata)
{
	Logger::Info("Attempting to load ROM data");

	m_DoubleSpeedMode = 0;
	m_Halted = false;
	m_HaltBug = false;
	m_HaltNoJump = false;
	m_UndocumentedRegisters = {};
	ResetRewind();

	// Allocate memory
	m_Cartridge = LoadCartridgeFromMemory(filedata);
	m_Cpu = std::make_unique<Cpu>(m_Cartridge.get());
	m_Timer = std::make_unique<Timer>();
	m_Ram = std::make_unique<Ram>();
	m_Display = std::make_unique<Display>(m_Cartridge.get(), m_DisplayOutput);
	m_Joypad = std::make_unique<Joypad>();

	m_Ppu = std::make_unique<Ppu>(this, m_Cpu.get(), m_Display.get(), m_Cartridge.get());
	m_Dma = std::make_unique<Dma>();
	m_Apu = std::make_unique<Apu>(m_SoundOutput);
	m_Sgb = m_Cartridge && m_Cartridge->SupportsSgb() ? std::make_unique<Sgb>() : nullptr;
	m_Display->AttachSgb(m_Sgb.get());
	m_Display->SetSgbBorderEnabled(m_SgbBorderEnabled);

	m_Context.cpu = m_Cpu.get();
	m_Context.bus = this;

	ResetStartup();

	// Load RAM if cartridge has a battery
	if (m_Cartridge->HasBattery())
	{
		{
			std::string filename = m_Cartridge->GetCartridgeData().title + ".save";
			if (!m_BatteryPath.empty())
			{
				filename = m_BatteryPath;
			}

			std::ifstream battery(filename, std::ios::in | std::ios::binary);

			// Discard is currently required it will break current battery saves if removed
			uint8_t discard = 0;
			battery.read(reinterpret_cast<char*>(&discard), 1);

			std::vector<uint8_t> external_ram;
			external_ram.resize(m_Cartridge->GetExternalRam().size());

			battery.read(reinterpret_cast<char*>(external_ram.data()), external_ram.size());
			m_Cartridge->SetExternalRam(std::move(external_ram));

			// Save RTC
			CartridgeMBC3* mbc3 = dynamic_cast<CartridgeMBC3*>(m_Cartridge.get());
			if (mbc3 != nullptr && CartridgeHasRTC(mbc3))
			{
				mbc3->ReadBatteryRtc(battery);

				Logger::Info("MBC3 - Last unix epoch: " + std::to_string(mbc3->m_RtcData.m_UnixEpoch));

				// Catch the clock up on the real time passed since it was saved
				mbc3->LatchRTC();
			}

			battery.close();
		}

		// Set write
		m_Cartridge->SetWriteRamCallback([&]
		{
			std::string filename = m_Cartridge->GetCartridgeData().title + ".save";
			if (!m_BatteryPath.empty())
			{
				filename = m_BatteryPath;
			}

			std::ofstream battery(filename, std::ios::out | std::ios::binary);

			uint8_t discard = 0;
			battery.write(reinterpret_cast<char*>(&discard), 1);

			std::vector<uint8_t> external_ram = m_Cartridge->GetExternalRam();
			battery.write(reinterpret_cast<char*>(external_ram.data()), external_ram.size());

			// Save RTC
			CartridgeMBC3* mbc3 = dynamic_cast<CartridgeMBC3*>(m_Cartridge.get());
			if (mbc3 != nullptr && CartridgeHasRTC(mbc3))
			{
				mbc3->WriteBatteryRtc(battery);
			}

			battery.close();
		});
	}

	// Store current savestate start time
	m_CurrentTimeStamp = std::chrono::steady_clock::now();

	m_Running = true;

	// Calculate the MD5 checksum
	Chocobo1::MD5 md5;
	md5.addData(filedata);
	m_FileChecksum = md5.toVector();

	Logger::Info("ROM loaded successfully");
	return true;
}

void CgbEmulator::Stop()
{
	m_Running = false;
}

void CgbEmulator::SetSpeedMode()
{
	if (m_Display->IsColour())
	{
		if ((m_DoubleSpeedMode & 0x1) == 1)
		{
			// Enter double speed mode
			m_DoubleSpeedMode = 0x80;
		}
		else
		{
			// Enter single speed mode
			m_DoubleSpeedMode = 0x0;
		}
	}
}

void CgbEmulator::SetHalt(bool value)
{
	m_Halted = value;
}

int CgbEmulator::GetFPS()
{
	return m_Ppu->GetFPS();
}

void CgbEmulator::Pause(bool pause)
{
	{
		std::lock_guard<std::mutex> lock(m_PauseMutex);
		m_Paused = pause;
		m_Advance = AdvanceMode::None;
		m_PauseInfo.reason = PauseReason::None;
	}

	m_PauseCondition.notify_all();
}

void CgbEmulator::StepAdvance()
{
	RequestAdvance(AdvanceMode::Step);
}

void CgbEmulator::FrameAdvance()
{
	RequestAdvance(AdvanceMode::Frame);
}

void CgbEmulator::RequestAdvance(AdvanceMode mode)
{
	{
		std::lock_guard<std::mutex> lock(m_PauseMutex);
		if (!m_Paused || m_Advance != AdvanceMode::None)
		{
			return;
		}

		m_Advance = mode;
		m_PauseInfo.reason = PauseReason::None;
	}

	m_PauseCondition.notify_all();
}

void CgbEmulator::RequestDebugAdvanceLocked(AdvanceMode mode, const AdvanceTarget& target)
{
	{
		std::lock_guard<std::mutex> lock(m_PauseMutex);
		if (!m_Paused || m_Advance != AdvanceMode::None)
		{
			return;
		}

		m_Advance = mode;
		m_AdvanceTarget = target;
		m_PauseInfo.reason = PauseReason::None;

		// A step from here runs the instruction at PC, breakpoint or not
		m_SkipExecuteAt = m_Cpu->ProgramCounter;
	}

	m_PauseCondition.notify_all();
}

void CgbEmulator::PauseForDebugger(PauseInfo info)
{
	{
		std::lock_guard<std::mutex> lock(m_PauseMutex);
		m_Paused = true;
		m_Advance = AdvanceMode::None;

		info.sequence = ++m_PauseSequence;
		m_PauseInfo = info;
	}

	// Called from Tick, with m_EmulatorMutex held. Resuming runs the instruction it stopped on.
	m_SkipExecuteAt = m_Cpu->ProgramCounter;
	m_PauseCondition.notify_all();
}

// Load and restart must make the same decision. The setting controls the *next*
// reset; changing it cannot remap ROM underneath a game already running.
void CgbEmulator::ResetStartup()
{
	m_MapBootRom = m_EnableBootRom;
	const bool cgb = m_Hardware == GbHardwareModel::Cgb;
	m_Cpu->Init(m_MapBootRom, cgb);
	const bool nativeColour = cgb && !m_Cartridge->IsColourModeDMG();
	const auto handoffDiv = cgb ? BootDiv(m_Cartridge.get()) : 0xABCC;
	m_Timer->Init(m_MapBootRom ? 0 : handoffDiv);
	m_SerialData[0] = 0;
	m_SerialData[1] = !m_MapBootRom && nativeColour ? 3 : 0;
	m_Joypad->Write(!m_MapBootRom && cgb && !nativeColour ? 0x30 : 0);
	m_Ram->SetWorkRamBank(0);
	m_Display->Init(m_MapBootRom, cgb);
	m_Display->SetDmgColourisation(m_DmgColourisation);
	m_Ppu->Init();

	if (!m_MapBootRom)
	{
		// CH1 is active at hand-off, but its digital sample is silent.
		m_Apu->Write(0xFF26, 0x80);
		m_Apu->Write(0xFF11, 0x80);
		m_Apu->Write(0xFF12, 0x09);
		m_Apu->Write(0xFF14, 0x80);
		m_Apu->Write(0xFF12, 0xF3);
		m_Apu->Write(0xFF24, 0x77);
		m_Apu->Write(0xFF25, 0xF3);
	}
}

void CgbEmulator::Restart()
{
	this->Pause(true);
	std::lock_guard<std::mutex> lock(m_EmulatorMutex);

	// Retain cartridge RAM and the current mapper, as before.
	m_DoubleSpeedMode = 0;
	m_Halted = false;
	m_HaltBug = false;
	m_HaltNoJump = false;
	m_UndocumentedRegisters = {};
	m_CallStack.Clear();
	m_BreakPending = false;
	m_InterruptsDeferred = false;
	m_SkipExecuteAt = -1;
	m_FrameNumber = 0;

	m_Dma->Reset();
	m_Joypad = std::make_unique<Joypad>();
	m_Apu = std::make_unique<Apu>(m_SoundOutput);
	m_Sgb = m_Cartridge && m_Cartridge->SupportsSgb() ? std::make_unique<Sgb>() : nullptr;
	m_Display->AttachSgb(m_Sgb.get());
	m_Display->SetSgbBorderEnabled(m_SgbBorderEnabled);
	ResetStartup();
	ResetRewind();

	this->Pause(false);
}

void CgbEmulator::Tick()
{
	// Wait outside the lock so the UI thread isn't blocked while paused
	// A frame/step advance request or unpausing wakes the wait early
	AdvanceMode advance = AdvanceMode::None;
	AdvanceTarget target;
	if (m_Paused)
	{
		std::unique_lock<std::mutex> pause_lock(m_PauseMutex);
		m_PauseCondition.wait_for(pause_lock, 100ms, [this] { return !m_Paused || m_Advance != AdvanceMode::None; });

		advance = m_Advance;
		target = m_AdvanceTarget;
		if (m_Paused && advance == AdvanceMode::None)
		{
			return;
		}
	}

	std::lock_guard<std::mutex> lock(m_EmulatorMutex);

	if (m_Rewinding)
	{
		RewindStep();
		return;
	}

	if (advance == AdvanceMode::Frame)
	{
		if (!m_FrameAdvancing)
		{
			m_FrameAdvancing = true;
			m_FrameAdvanceDone = false;
			m_FrameAdvanceCycles = 0;
		}
	}
	else
	{
		m_FrameAdvancing = false;
	}

	// Interrupts held back by a read or write breakpoint are dispatched before the next instruction, as they would have been
	if (m_InterruptsDeferred)
	{
		m_InterruptsDeferred = false;
		RunInterrupts();

		// Pushing PC hit a write breakpoint
		if (m_BreakPending)
		{
			m_BreakPending = false;
			PauseForDebugger(m_PendingBreak);
			return;
		}
	}

	const uint16_t pc_before = m_Cpu->ProgramCounter;
	const uint16_t sp_before = m_Cpu->StackPointer;
	const bool executing = !m_Halted;

	// The instruction the debugger stopped on runs, rather than hitting its breakpoint again
	bool skip_breakpoint = false;
	if (executing && m_SkipExecuteAt >= 0)
	{
		skip_breakpoint = m_SkipExecuteAt == pc_before;
		m_SkipExecuteAt = -1;
	}

	if (executing && !skip_breakpoint)
	{
		// Run to: stop before the instruction at the address
		if (advance == AdvanceMode::RunTo && pc_before == target.address && (target.bank < 0 || GetBankAtLocked(pc_before) == target.bank))
		{
			PauseInfo info;
			info.reason = PauseReason::Step;
			info.address = pc_before;
			PauseForDebugger(info);
			return;
		}

		if (m_HasExecuteBreakpoints && CheckExecuteBreakpoints(pc_before))
		{
			return;
		}
	}

	// Fetch
	const uint8_t opcode = this->ReadBus(m_Cpu->ProgramCounter);
	Cycle(1);

	m_CurrentOpCode = opcode;

	// Execute
	if (executing)
	{
		if (m_HaltBug)
		{
			m_Cpu->ProgramCounter -= 1;
			m_HaltBug = false;
		}

		m_InstructionAddress = m_Cpu->ProgramCounter;
		m_InstructionLength = DebugOpcodes::InstructionLength(opcode);
		m_CpuAccess = true;
		m_Cpu->Execute(&m_Context, opcode);
		m_CpuAccess = false;
		m_InstructionLength = 0;

		m_CallStack.OnInstruction(opcode, pc_before, sp_before, m_Cpu->ProgramCounter, m_Cpu->StackPointer);

		// A read or write breakpoint: pause here, before an interrupt moves PC to its vector
		if (m_BreakPending)
		{
			m_BreakPending = false;
			m_InterruptsDeferred = true;
			PauseForDebugger(m_PendingBreak);
			return;
		}
	}
	else
	{
		// Check if we have interrupts
		if (!m_Cpu->GetInterruptMasterFlag())
		{
			uint8_t flags = m_Cpu->GetInterruptFlags();
			uint8_t enabled = m_Cpu->GetInterruptEnable();

			if (flags != 0 && ((flags & enabled) != 0))
			{
				m_Halted = false;
			}
		}
	}

	// Check flag
	RunInterrupts();

	// Rewind states are taken between instructions, every few frames or a frame's worth of cycles when the LCD is off
	if (m_RewindEnabled)
	{
		if (m_FrameEnded)
		{
			m_FrameEnded = false;
			++m_FramesSinceRewindState;
		}

		const int interval_cycles = (70224 / 4) * (IsDoubleSpeedMode() ? 2 : 1) * RewindFrameInterval;
		if (m_FramesSinceRewindState >= RewindFrameInterval || m_CyclesSinceRewindState >= interval_cycles)
		{
			CaptureRewindState();
		}
	}
	else
	{
		// Also stops the cycle count growing without bound
		ResetRewind();
	}

	// A write breakpoint hit pushing PC for an interrupt
	if (m_BreakPending)
	{
		m_BreakPending = false;
		PauseForDebugger(m_PendingBreak);
		return;
	}

	// Finish the advance: a step is one pass of this loop. A frame ends at the start of VBlank, or
	// after a frame's worth of cycles when the LCD is off and no frame is drawn.
	if (advance == AdvanceMode::Frame)
	{
		const int frame_cycles = (70224 / 4) * (IsDoubleSpeedMode() ? 2 : 1);
		if (m_FrameAdvanceDone || m_FrameAdvanceCycles >= frame_cycles)
		{
			m_FrameAdvancing = false;
			FinishAdvance(advance);
		}
	}
	else if (advance == AdvanceMode::Step)
	{
		FinishAdvance(advance);
	}
	else if (advance == AdvanceMode::StepInto || advance == AdvanceMode::StepOver || advance == AdvanceMode::StepOut)
	{
		// Into: the next instruction is ready to run, so a HALT is waited out. Over: back from the call
		// at the instruction after it. Out: a return took SP above where it was.
		bool done = false;
		if (advance == AdvanceMode::StepInto)
		{
			done = !m_Halted;
		}
		else if (advance == AdvanceMode::StepOver)
		{
			done = !m_Halted && m_Cpu->ProgramCounter == target.address && m_Cpu->StackPointer >= target.stack_pointer;
		}
		else
		{
			done = executing && DebugOpcodes::IsReturn(opcode) && m_Cpu->StackPointer > target.stack_pointer && !m_Halted;
		}

		if (done)
		{
			PauseInfo info;
			info.reason = PauseReason::Step;
			info.address = m_Cpu->ProgramCounter;
			PauseForDebugger(info);
		}
	}
}

void CgbEmulator::RunInterrupts()
{
	// Pushing PC for an interrupt counts as the CPU's write
	const uint16_t pc_interrupted = m_Cpu->ProgramCounter;
	const uint16_t sp_interrupted = m_Cpu->StackPointer;
	m_CpuAccess = true;
	m_Cpu->HandleInterrupts();
	m_CpuAccess = false;
	m_CallStack.OnInterrupts(pc_interrupted, sp_interrupted, m_Cpu->ProgramCounter, m_Cpu->StackPointer);
}

void CgbEmulator::FinishAdvance(AdvanceMode mode)
{
	// Leave it alone if Pause() was called meanwhile, which already cleared it
	std::lock_guard<std::mutex> lock(m_PauseMutex);
	if (m_Advance == mode)
	{
		m_Advance = AdvanceMode::None;
	}
}

void CgbEmulator::Cycle(int machine_cycles)
{
	// This is powered mainly by the CPU - so when the CPU does something like access the bus it will trigger the bus cycle
	// Bus will run at 1.05 MHz
	// CPU will run at 4.20 MHz

	for (int i = 0; i < machine_cycles; ++i)
	{
		for (int n = 0; n < 4; ++n)
		{
			m_Timer->Tick();

			// In double speed mode the PPU and APU run at half the CPU rate
			if (!IsDoubleSpeedMode() || (n & 1))
			{
				m_Ppu->Tick();
				if (m_Ppu->ConsumeHBlank())
				{
					m_Dma->RunHDMA();
				}

				if (m_Ppu->ConsumeFrame())
				{
					++m_FrameNumber;
					m_FrameAdvanceDone = m_FrameAdvancing;
					m_FrameEnded = true;

					// Gameshark codes are applied once per frame at the start of VBlank
					ApplyCheats();
					if (m_FramePacingEnabled)
					{
						m_Ppu->PaceFrame();
					}
				}

				m_Apu->Tick();
			}
		}

		m_Dma->Tick();

		if (m_FrameAdvancing)
		{
			++m_FrameAdvanceCycles;
		}

		++m_CyclesSinceRewindState;

		// DMA owns pending bus time. Advance devices iteratively, never from inside Ppu::Tick.
		machine_cycles += m_Dma->TakeStallCycles();
	}
}

void CgbEmulator::SetDmgColourisation(bool enabled)
{
	std::lock_guard<std::mutex> lock(m_EmulatorMutex);
	m_DmgColourisation = enabled;
	if (m_Display) m_Display->SetDmgColourisation(enabled);
}

uint8_t CgbEmulator::GetOpCode() const
{
	return m_CurrentOpCode;
}

uint8_t CgbEmulator::ReadIO(uint16_t address)
{
	if (address == 0xFF00)
	{
		uint8_t output = m_Joypad->GamepadGetOutput();

		// In Super Game Boy multiplayer, with neither select line low the low bits give the controller number
		// (F for the first). Only the first controller has buttons.
		if (m_Sgb && m_Sgb->IsMultiplayer())
		{
			if ((output & 0x30) == 0x30)
			{
				output = uint8_t(0xF0 | (0x0F - m_Sgb->GetCurrentPlayer()));
			}
			else if (m_Sgb->GetCurrentPlayer() != 0)
			{
				output |= 0x0F;
			}
		}

		return output;
	}
	else if (address == 0xFF01)
	{
		return m_SerialData[0];
	}
	else if (address == 0xFF02)
	{
		return m_SerialData[1] | (m_Display->IsColour() ? 0x7C : 0x7E);
	}
	else if (((address >= 0xFF04) && (address <= 0xFF07)))
	{
		return m_Timer->Read(address);
	}
	else if (address == 0xFF0F)
	{
		return m_Cpu->GetInterruptFlags();
	}
	else if (((address >= 0xFF10) && (address <= 0xFF3F)))
	{
		return m_Apu->Read(address);
	}
	else if (((address >= 0xFF40) && (address <= 0xFF4B)))
	{
		return m_Display->Read(address);
	}
	else if (address == 0xFF4C || address == 0xFF50)
	{
		// Write-only boot controls. Inspect the mapping, not their readback.
		return 0xFF;
	}
	else if (address == 0xFF4D)
	{
		if (m_Display->IsColour())
		{
			return uint8_t(0x7E | m_DoubleSpeedMode);
		}

		return 0xFF;
	}
	else if (address == 0xFF4F)
	{
		return m_Ppu->GetVideoRamBank();
	}
	else if (address >= 0xFF51 && address <= 0xFF54)
	{
		return 0xFF;
	}
	else if (address == 0xFF55)
	{
		return m_Display->IsColour() ? m_Dma->GetHDMA5() : 0xFF;
	}
	else if (address >= 0xFF68 && address <= 0xFF6B)
	{
		return m_Display->Read(address);
	}
	else if (address == 0xFF6C)
	{
		return m_Display->GetObjectPriorityMode();
	}
	else if (address == 0xFF70)
	{
		return m_Display->IsColour() ? uint8_t(0xF8 | m_Ram->GetWorkRamSelector()) : 0xFF;
	}
	else if (address >= 0xFF72 && address <= 0xFF75)
	{
		if (m_Hardware == GbHardwareModel::Dmg) return 0xFF;
		// $FF72/$FF73 are read/write on CGB hardware in either mode, $FF74 only in CGB mode,
		// and $FF75 has only bits 4-6 writable
		uint8_t value = m_UndocumentedRegisters[address - 0xFF72];
		if (address == 0xFF74 && !m_Display->IsColour()) return 0xFF;
		if (address == 0xFF75) return uint8_t(0x8F | value);
		return value;
	}

	if (address == 0xFF76 || address == 0xFF77)
		return m_Hardware == GbHardwareModel::Cgb ? m_Apu->Read(address) : 0xFF;

	std::stringstream ss;
	ss << "Unsupported ReadIO: 0x" << std::hex << address;
	Logger::Warning(ss.str());

	return 0xFF;
}

void CgbEmulator::WriteIO(uint16_t address, uint8_t value)
{
	if (address == 0xFF00)
	{
		m_Joypad->Write(value);
		if (m_Sgb)
		{
			m_Sgb->WriteJoypad(value);
		}
		return;
	}
	else if (address == 0xFF01)
	{
		m_SerialData[0] = value;
		return;
	}
	else if (address == 0xFF02)
	{
		m_SerialData[1] = value & (m_Display->IsColour() ? 0x83 : 0x81);

		// Transfer started
		if ((value & 0x80) && m_NetworkOutput)
		{
			m_NetworkOutput->SendData(m_SerialData[0]);
		}

		return;
	}
	else if (((address >= 0xFF04) && (address <= 0xFF07)))
	{
		m_Timer->Write(address, value);
		return;
	}
	else if (address == 0xFF0F)
	{
		m_Cpu->SetInterrupt(value);
		return;
	}
	else if (((address >= 0xFF10) && (address <= 0xFF3F)))
	{
		m_Apu->Write(address, value);
		return;
	}
	else if (((address >= 0xFF40) && (address <= 0xFF4B)))
	{
		m_Display->Write(address, value);
		if (address == 0xFF46) m_Dma->Start(value);
		return;
	}
	else if (address == 0xFF4C)
	{
		// KEY0 can only select CGB or compatibility mode before the one-way lock.
		if (m_MapBootRom && m_Hardware == GbHardwareModel::Cgb)
		{
			m_Display->SetColourMode((value & 4) == 0);
			if (!m_Display->IsColour())
			{
				m_Ppu->SetVideoRamBank(0);
				m_Ram->SetWorkRamBank(0);
				m_DoubleSpeedMode = 0;
			}
		}
		return;
	}
	else if (address == 0xFF4D)
	{
		if (m_Display->IsColour())
		{
			m_DoubleSpeedMode = uint8_t((m_DoubleSpeedMode & 0x80) | (value & 1));
		}

		return;
	}
	else if (address == 0xFF4F)
	{
		m_Ppu->SetVideoRamBank(value);
		return;
	}
	else if (address == 0xFF50)
	{
		if (m_MapBootRom && (value & 1))
		{
			m_MapBootRom = false;
			m_Display->FinishBoot();
		}
		return;
	}
	else if (address == 0xFF51 || address == 0xFF52)
	{
		if (m_Display->IsColour()) m_Dma->SetSource(address, value);
		return;
	}
	else if (address == 0xFF53 || address == 0xFF54)
	{
		if (m_Display->IsColour()) m_Dma->SetDestination(address, value);
		return;
	}
	else if (address == 0xFF55)
	{
		if (m_Display->IsColour()) m_Dma->StartCGB(value);
		return;
	}
	else if (address >= 0xFF68 && address <= 0xFF6B)
	{
		m_Display->Write(address, value);
		return;
	}
	else if (address == 0xFF6C)
	{
		m_Display->SetObjectPriorityMode(value);
		return;
	}
	else if (address == 0xFF70)
	{
		if (m_Display->IsColour()) m_Ram->SetWorkRamBank(value);
		return;
	}
	else if (address >= 0xFF72 && address <= 0xFF75)
	{
		if (m_Hardware == GbHardwareModel::Dmg || (address == 0xFF74 && !m_Display->IsColour())) return;
		m_UndocumentedRegisters[address - 0xFF72] = address == 0xFF75 ? uint8_t(value & 0x70) : value;
		return;
	}

	std::stringstream ss;
	ss << "Unsupported WriteIO: 0x" << std::hex << address;
	Logger::Warning(ss.str());
}

uint8_t CgbEmulator::ReadBus(uint16_t address)
{
	const uint8_t value = ReadBusWithoutBreakpoints(address);

	// Reading the instruction's own operand bytes isn't a read of data
	const bool operand = static_cast<uint16_t>(address - m_InstructionAddress) < m_InstructionLength;
	if (m_CpuAccess && m_HasMemoryBreakpoints && !operand)
	{
		CheckMemoryBreakpoints(address, value, false);
	}

	return value;
}

uint8_t CgbEmulator::ReadBusWithoutBreakpoints(uint16_t address)
{
	uint16_t source = 0;
	if (m_Dma->GetBusConflict(address, &source))
	{
		return ReadBusDirect(source);
	}

	return ReadBusDirect(address);
}

uint8_t CgbEmulator::ReadBusDirect(uint16_t address)
{
	if (address >= 0x0000 && address <= 0x7FFF)
	{
		// Both chips expose the cartridge header; only CGB has the second boot window.
		if (m_MapBootRom && m_Hardware == GbHardwareModel::Dmg && address < 0x0100)
			return RetroGBmBoot::Dmg[address];
		if (m_MapBootRom && m_Hardware == GbHardwareModel::Cgb && (address < 0x0100 || (address >= 0x0200 && address < 0x0900)))
		{
			return RetroGBmBoot::Cgb[address];
		}

		// ROM Data, which Game Genie codes can replace
		const uint8_t value = m_Cartridge->Read(address);
		if (!m_GameGenieTokens.empty())
		{
			return ApplyGameGenie(address, value);
		}

		return value;
	}
	else if (address >= 0x8000 && address <= 0x9FFF)
	{
		// VRAM (Video RAM)
		return m_Ppu->ReadVideoRam(address);
	}
	else if (address >= 0xA000 && address <= 0xBFFF)
	{
		// Cartridge RAM
		return m_Cartridge->Read(address);
	}
	else if (address >= 0xC000 && address <= 0xDFFF)
	{
		// WRAM (Work RAM)
		return m_Ram->ReadWorkRam(address);
	}
	else if (address >= 0xE000 && address <= 0xFDFF)
	{
		// Reserved echo RAM
		return m_Ram->ReadEchoRam(address);
	}
	else if (address >= 0xFE00 && address <= 0xFE9F)
	{
		// OAM
		if (m_Dma->IsTransferring())
		{
			return 0xFF;
		}

		return m_Ppu->ReadOam(address);
	}
	else if (address >= 0xFEA0 && address <= 0xFEFF)
	{
		// Reserved unusable
		uint8_t high_nibble = address & 0xF0;
		return (high_nibble | high_nibble >> 4);
	}
	else if (address >= 0xFF00 && address <= 0xFF7F)
	{
		// IO Registers
		return this->ReadIO(address);
	}
	else if (address >= 0xFF80 && address <= 0xFFFE)
	{
		// HRAM (High RAM)
		return m_Ram->ReadHighRam(address);
	}
	else if (address == 0xFFFF)
	{
		// CPU interrupts
		return m_Cpu->GetInterruptEnable();
	}

	std::stringstream ss;
	ss << "Unsupported ReadBus: 0x" << std::hex << address;
	Logger::Warning(ss.str());

	return 0xFF;
}

void CgbEmulator::WriteBus(uint16_t address, uint8_t value)
{
	if (m_CpuAccess && m_HasMemoryBreakpoints)
	{
		CheckMemoryBreakpoints(address, value, true);
	}

	if (address >= 0x0000 && address <= 0x7FFF)
	{
		// ROM Data
		m_Cartridge->Write(address, value);
		return;
	}
	else if (address >= 0x8000 && address <= 0x9FFF)
	{
		// VRAM (Video RAM)
		m_Ppu->WriteVideoRam(address, value);
		return;
	}
	else if (address >= 0xA000 && address <= 0xBFFF)
	{
		// Cartridge RAM
		m_Cartridge->Write(address, value);
		return;
	}
	else if (address >= 0xC000 && address <= 0xDFFF)
	{
		// WRAM (Work RAM)
		m_Ram->WriteWorkRam(address, value);
		return;
	}
	else if (address >= 0xE000 && address <= 0xFDFF)
	{
		// Reserved echo ram
		m_Ram->WriteEchoRam(address, value);
		return;
	}
	else if (address >= 0xFE00 && address <= 0xFE9F)
	{
		// OAM
		if (m_Dma->IsTransferring())
		{
			return;
		}

		m_Ppu->WriteOam(address, value);
		return;
	}
	else if (address >= 0xFEA0 && address <= 0xFEFF)
	{
		// Unusable reserved
		return;
	}
	else if (address >= 0xFF00 && address <= 0xFF7F)
	{
		// IO Registers
		this->WriteIO(address, value);
		return;
	}
	else if (address >= 0xFF80 && address <= 0xFFFE)
	{
		m_Ram->WriteHighRam(address, value);
		return;
	}
	else if (address == 0xFFFF)
	{
		// CPU interrupts
		m_Cpu->SetInterruptEnable(value);
		return;
	}

	std::stringstream ss;
	ss << "Unsupported WriteBus: 0x" << std::hex << address;
	Logger::Warning(ss.str());
}

void CgbEmulator::StackPush(uint8_t data)
{
	m_Cpu->StackPointer--;
	WriteBus(m_Cpu->StackPointer, data);
}

uint8_t CgbEmulator::StackPop()
{
	return this->ReadBus(m_Cpu->StackPointer++);
}

bool CgbEmulator::GetSaveStateDateCreated(const std::string& filepath, time_t* dateCreated, double* time_played)
{
	std::fstream file(filepath, std::ios::binary | std::ios::in);
	if (file.is_open())
	{
		SaveStateHeader header;
		file.read(reinterpret_cast<char*>(&header), sizeof(SaveStateHeader));

		*time_played = header.time_played;

		if (header.date_created == 0)
		{
			return false;
		}

		*dateCreated = header.date_created;
		return true;
	}

	return false;
}

void CgbEmulator::SaveState(const std::string& filepath)
{
	Logger::Info("Saving state to " + filepath);

	std::lock_guard<std::mutex> lock(m_EmulatorMutex);

	// Read header when saving to get the current details
	time_t date_created = 0;
	double time_played = 0;
	bool has_date_created = GetSaveStateDateCreated(filepath, &date_created, &time_played);

	// Write to file
	std::fstream file(filepath, std::ios::binary | std::ios::out);

	SaveStateHeader header;
	header.date_created = (has_date_created ? date_created : std::chrono::system_clock::to_time_t(std::chrono::system_clock::now()));
	header.date_modified = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());

	// Determine the timestamp
	auto current_time = std::chrono::steady_clock::now();
	auto timestamp = m_CurrentTimeStamp;

	auto timestamp_iterator = m_StateTimestamps.find(filepath);
	if (timestamp_iterator != m_StateTimestamps.end())
	{
		timestamp = timestamp_iterator->second;
	}

	// Update time played
	std::chrono::duration<double> duration = (current_time - timestamp);
	header.time_played = time_played + duration.count();

	// Set file checksum used for validation
	std::copy(m_FileChecksum.begin(), m_FileChecksum.begin() + sizeof(header.checksum), header.checksum);

	file.write(reinterpret_cast<const char*>(&header), sizeof(SaveStateHeader));
	WriteState(file);

	// Store timestamp data
	m_StateTimestamps[filepath] = std::chrono::steady_clock::now();
}

void CgbEmulator::WriteState(std::ostream& file)
{
	m_Cpu->SaveState(file);
	m_Timer->SaveState(file);
	m_Ram->SaveState(file);
	m_Cartridge->SaveState(file);

	m_Display->SaveState(file);
	m_Ppu->SaveState(file);
	m_Dma->SaveState(file);
	VideoState::Write(file, m_DoubleSpeedMode);
	VideoState::Write(file, m_Halted);
	VideoState::Write(file, m_HaltBug);
	VideoState::Write(file, m_HaltNoJump);
	// v5: same byte in the stream; keep both the overlay and KEY0 mode.
	VideoState::Write(file, uint8_t((m_MapBootRom ? 1 : 0) | (m_Display->IsColour() ? 0 : 2)));
	for (auto value : m_UndocumentedRegisters)
	{
		VideoState::Write(file, value);
	}

	// Added in version 3
	m_Apu->SaveState(file);
	m_Joypad->SaveState(file);
	VideoState::Write(file, m_SerialData[0]);
	VideoState::Write(file, m_SerialData[1]);

	// Added in version 4
	VideoState::Write(file, m_Sgb != nullptr);
	if (m_Sgb)
	{
		m_Sgb->SaveState(file);
	}
}

void CgbEmulator::ReadState(std::istream& file, int version)
{
	// The stack in the state has its own calls, which can't be followed from here
	m_CallStack.Clear();
	m_BreakPending = false;
	m_InterruptsDeferred = false;
	m_SkipExecuteAt = -1;

	m_Cpu->LoadState(file);
	m_Timer->LoadState(file, version);
	m_Ram->LoadState(file, version);
	m_Cartridge->LoadState(file, version);

	m_Display->LoadState(file);
	m_Ppu->LoadState(file);
	m_Dma->LoadState(file, version);
	VideoState::Read(file, m_DoubleSpeedMode);
	VideoState::Read(file, m_Halted);
	VideoState::Read(file, m_HaltBug);
	VideoState::Read(file, m_HaltNoJump);
	uint8_t boot_state;
	VideoState::Read(file, boot_state);
	// Before v5, "mapped" was also saved for every game that skipped boot.
	// Never substitute unrelated firmware for a legacy gameplay snapshot.
	m_MapBootRom = version >= 5 && (boot_state & 1);
	m_Display->SetColourMode(version >= 5 ? (boot_state & 2) == 0 : !m_Cartridge->IsColourModeDMG());
	m_DmgColourisation = m_Display->GetDmgColourisation();

	// Appended after the original version 2 layout; version 2 states saved before have none
	m_UndocumentedRegisters = {};
	if (version >= 3 || file.peek() != std::char_traits<char>::eof())
	{
		for (auto& value : m_UndocumentedRegisters)
		{
			VideoState::Read(file, value);
		}
	}

	if (version < 3)
	{
		// The APU, joypad select lines and serial registers keep their current state
		return;
	}

	m_Apu->LoadState(file);
	m_Joypad->LoadState(file);
	VideoState::Read(file, m_SerialData[0]);
	VideoState::Read(file, m_SerialData[1]);

	if (version < 4)
	{
		// The Super Game Boy keeps its current state
		return;
	}

	bool has_sgb = false;
	VideoState::Read(file, has_sgb);
	if (has_sgb)
	{
		// A state from a game with SGB features always has them, but read past it either way
		Sgb discarded;
		(m_Sgb ? *m_Sgb : discarded).LoadState(file);
		m_Display->Redraw();
	}
}

void CgbEmulator::SetRewindEnabled(bool enabled)
{
	std::lock_guard<std::mutex> lock(m_EmulatorMutex);
	m_RewindEnabled = enabled;
	if (!enabled)
	{
		ResetRewind();
	}
}

size_t CgbEmulator::GetRewindStateCount() const
{
	std::lock_guard<std::mutex> lock(m_EmulatorMutex);
	return m_Rewind.Count();
}

void CgbEmulator::ResetRewind()
{
	m_Rewind.Clear();
	m_FrameEnded = false;
	m_FramesSinceRewindState = 0;
	m_CyclesSinceRewindState = 0;
}

void CgbEmulator::CaptureRewindState()
{
	std::ostringstream state(std::ios::binary);
	WriteState(state);

	const std::string& data = state.str();
	m_Rewind.Push(std::vector<uint8_t>(data.begin(), data.end()));

	m_FrameEnded = false;
	m_FramesSinceRewindState = 0;
	m_CyclesSinceRewindState = 0;
}

void CgbEmulator::RewindStep()
{
	std::vector<uint8_t> data;
	if (m_Rewind.Pop(data))
	{
		std::istringstream state(std::string(data.begin(), data.end()), std::ios::binary);
		ReadState(state, SaveStateVersion);

		m_FrameEnded = false;
		m_FramesSinceRewindState = 0;
		m_CyclesSinceRewindState = 0;
	}

	// Go back at the speed the states were taken. With none left, wait a frame rather than spin
	if (m_FramePacingEnabled)
	{
		const int frames = data.empty() ? 1 : RewindFrameInterval;
		for (int i = 0; i < frames; ++i)
		{
			m_Ppu->PaceFrame();
		}
	}
}

void CgbEmulator::LoadState(const std::string& filepath)
{
	Logger::Info("Loading state from " + filepath);

	std::lock_guard<std::mutex> lock(m_EmulatorMutex);
	std::fstream file(filepath, std::ios::binary | std::ios::in);

	SaveStateHeader header;
	file.read(reinterpret_cast<char*>(&header), sizeof(SaveStateHeader));

	// Validate the format before any subsystem is changed.
	if (!file || header.version < 2 || header.version > SaveStateVersion)
	{
		throw std::runtime_error("Unable to load savestate: Unsupported version (requires version 2 to 5)");
	}
	char identifier[8] = { 'R', 'E', 'T', 'R', 'O', 'G', 'B', 'M' };
	if (!std::equal(std::begin(header.identifier), std::end(header.identifier), std::begin(identifier)))
	{
		Logger::Error("Unable to load savestate: Invalid identifier");
		throw std::runtime_error("Unable to load savestate: Invalid identifier");
	}

	// Check the checksum
	if (!std::equal(std::begin(header.checksum), std::end(header.checksum), std::begin(m_FileChecksum)))
	{
		Logger::Error("Unable to load savestate: Invalid checksum");
		throw std::runtime_error("Unable to load savestate: Invalid checksum");
	}

	ReadState(file, header.version);

	// Store current savestate start time
	m_CurrentTimeStamp = std::chrono::steady_clock::now();

	auto timestamp_iterator = m_StateTimestamps.find(filepath);
	if (timestamp_iterator != m_StateTimestamps.end())
	{
		timestamp_iterator->second = std::chrono::steady_clock::now();
	}
}

void* CgbEmulator::GetVideoBuffer()
{
	return m_Display->GetVideoBuffer();
}

int CgbEmulator::GetVideoPitch()
{
	return sizeof(uint32_t) * m_Display->ScreenResolutionX;
}

void CgbEmulator::SetBatteryPath(const std::string& path)
{
	Logger::Info("Battery path set " + path);
	m_BatteryPath = path;
}

void CgbEmulator::SetEmulationSpeedMultipler(float multipler)
{
	Logger::Info("Emulation speed changed to " + std::to_string(multipler));
	m_Ppu->SetSpeedMultipler(multipler);
}

void CgbEmulator::ApplyCheats()
{
	if (m_GamesharkTokens.empty())
	{
		return;
	}

	const uint8_t bank = m_Ram->GetWorkRamSelector();

	for (const GamesharkToken& token : m_GamesharkTokens)
	{
		m_Ram->SetWorkRamBank(token.bank);
		m_Ram->WriteWorkRam(token.address, token.value);
	}

	// Restore the bank to previous value
	m_Ram->SetWorkRamBank(bank);
}

void CgbEmulator::RebuildCheats()
{
	m_GamesharkTokens.clear();
	m_GameGenieTokens.clear();

	for (const CheatCode& cheat : m_GamesharkCodes)
	{
		if (!cheat.enabled)
		{
			continue;
		}

		for (const std::string& line : cheat.code)
		{
			// Lines that are neither kind of code are skipped rather than guessed at
			const ParsedCheatCode code = ParseCheatCode(line);
			if (code.type == CheatCodeType::Gameshark)
			{
				m_GamesharkTokens.push_back(code.gameshark);
			}
			else if (code.type == CheatCodeType::GameGenie)
			{
				m_GameGenieTokens.push_back(code.game_genie);
			}
		}
	}
}

uint8_t CgbEmulator::ApplyGameGenie(uint16_t address, uint8_t value) const
{
	for (const GameGenieToken& token : m_GameGenieTokens)
	{
		if (token.address == address && (!token.has_compare || token.compare == value))
		{
			return token.value;
		}
	}

	return value;
}

std::vector<CheatCode> CgbEmulator::GetGamesharkCodes() const
{
	std::lock_guard<std::mutex> lock(m_EmulatorMutex);
	return m_GamesharkCodes;
}

void CgbEmulator::SetGamesharkCodes(const std::vector<CheatCode>& codes)
{
	std::lock_guard<std::mutex> lock(m_EmulatorMutex);
	m_GamesharkCodes = codes;
	RebuildCheats();
}

void CgbEmulator::AddGamesharkCode(const CheatCode& code)
{
	std::lock_guard<std::mutex> lock(m_EmulatorMutex);
	m_GamesharkCodes.push_back(code);
	RebuildCheats();
}

bool CgbEmulator::UpdateGamesharkCode(size_t index, const std::string& name, const std::vector<std::string>& code)
{
	std::lock_guard<std::mutex> lock(m_EmulatorMutex);
	if (index >= m_GamesharkCodes.size())
	{
		return false;
	}

	m_GamesharkCodes[index].name = name;
	m_GamesharkCodes[index].code = code;
	RebuildCheats();
	return true;
}

bool CgbEmulator::RemoveGamesharkCode(size_t index)
{
	std::lock_guard<std::mutex> lock(m_EmulatorMutex);
	if (index >= m_GamesharkCodes.size())
	{
		return false;
	}

	m_GamesharkCodes.erase(m_GamesharkCodes.begin() + index);
	RebuildCheats();
	return true;
}

bool CgbEmulator::SetGamesharkCodeEnabled(size_t index, bool enabled)
{
	std::lock_guard<std::mutex> lock(m_EmulatorMutex);
	if (index >= m_GamesharkCodes.size())
	{
		return false;
	}

	m_GamesharkCodes[index].enabled = enabled;
	RebuildCheats();
	return true;
}

void CgbEmulator::LinkCableData(uint8_t data)
{
	m_SerialData[0] = data;
	m_SerialData[1] &= ~0x80;

	this->GetCpu()->RequestInterrupt(InterruptFlag::Serial);
}

const void* CgbEmulator::GetScreenBuffer()
{
	return m_Display->GetScreenBuffer();
}

int CgbEmulator::GetScreenWidth()
{
	return m_Display->GetScreenWidth();
}

int CgbEmulator::GetScreenHeight()
{
	return m_Display->GetScreenHeight();
}

void CgbEmulator::SetSgbBorderEnabled(bool enabled)
{
	std::lock_guard<std::mutex> lock(m_EmulatorMutex);
	m_SgbBorderEnabled = enabled;
	if (m_Display)
	{
		m_Display->SetSgbBorderEnabled(enabled);
		m_Display->Redraw();
	}
}

int CgbEmulator::AddBreakpoint(const Breakpoint& breakpoint, std::string* error)
{
	ActiveBreakpoint active;
	active.breakpoint = breakpoint;
	if (!active.condition.Parse(breakpoint.condition, error))
	{
		return 0;
	}

	if (active.breakpoint.end < active.breakpoint.start)
	{
		std::swap(active.breakpoint.start, active.breakpoint.end);
	}

	std::lock_guard<std::mutex> lock(m_EmulatorMutex);
	active.breakpoint.id = m_NextBreakpointId++;
	m_Breakpoints.push_back(std::move(active));
	UpdateBreakpointFlags();

	return m_Breakpoints.back().breakpoint.id;
}

bool CgbEmulator::UpdateBreakpoint(const Breakpoint& breakpoint, std::string* error)
{
	DebugCondition condition;
	if (!condition.Parse(breakpoint.condition, error))
	{
		return false;
	}

	std::lock_guard<std::mutex> lock(m_EmulatorMutex);
	for (ActiveBreakpoint& active : m_Breakpoints)
	{
		if (active.breakpoint.id == breakpoint.id)
		{
			// The count goes on: the caller's copy of it may be out of date
			const uint64_t hits = active.breakpoint.hits;
			active.breakpoint = breakpoint;
			active.breakpoint.hits = hits;
			active.condition = std::move(condition);
			if (active.breakpoint.end < active.breakpoint.start)
			{
				std::swap(active.breakpoint.start, active.breakpoint.end);
			}

			UpdateBreakpointFlags();
			return true;
		}
	}

	return false;
}

bool CgbEmulator::RemoveBreakpoint(int id)
{
	std::lock_guard<std::mutex> lock(m_EmulatorMutex);
	const auto removed = std::erase_if(m_Breakpoints, [id](const ActiveBreakpoint& active) { return active.breakpoint.id == id; });
	UpdateBreakpointFlags();
	return removed != 0;
}

void CgbEmulator::ClearBreakpoints()
{
	std::lock_guard<std::mutex> lock(m_EmulatorMutex);
	m_Breakpoints.clear();
	UpdateBreakpointFlags();
}

std::vector<Breakpoint> CgbEmulator::GetBreakpoints() const
{
	std::lock_guard<std::mutex> lock(m_EmulatorMutex);

	std::vector<Breakpoint> breakpoints;
	breakpoints.reserve(m_Breakpoints.size());
	for (const ActiveBreakpoint& active : m_Breakpoints)
	{
		breakpoints.push_back(active.breakpoint);
	}

	return breakpoints;
}

bool CgbEmulator::ToggleBreakpoint(uint16_t address, int bank)
{
	{
		std::lock_guard<std::mutex> lock(m_EmulatorMutex);
		const auto removed = std::erase_if(m_Breakpoints, [address, bank](const ActiveBreakpoint& active)
		{
			const Breakpoint& breakpoint = active.breakpoint;
			return breakpoint.kind == BreakpointKind::Execute && breakpoint.start == address && breakpoint.end == address &&
				(breakpoint.bank == bank || breakpoint.bank < 0 || bank < 0);
		});

		if (removed != 0)
		{
			UpdateBreakpointFlags();
			return false;
		}
	}

	Breakpoint breakpoint;
	breakpoint.kind = BreakpointKind::Execute;
	breakpoint.start = address;
	breakpoint.end = address;
	breakpoint.bank = bank;
	AddBreakpoint(breakpoint);
	return true;
}

void CgbEmulator::UpdateBreakpointFlags()
{
	m_HasExecuteBreakpoints = false;
	m_HasMemoryBreakpoints = false;

	for (const ActiveBreakpoint& active : m_Breakpoints)
	{
		if (!active.breakpoint.enabled)
		{
			continue;
		}

		if (active.breakpoint.kind == BreakpointKind::Execute)
		{
			m_HasExecuteBreakpoints = true;
		}
		else
		{
			m_HasMemoryBreakpoints = true;
		}
	}
}

DebugCondition::Values CgbEmulator::ConditionValues() const
{
	DebugCondition::Values values;
	values.af = m_Cpu->GetRegister(RegisterType16::REG_AF);
	values.bc = m_Cpu->GetRegister(RegisterType16::REG_BC);
	values.de = m_Cpu->GetRegister(RegisterType16::REG_DE);
	values.hl = m_Cpu->GetRegister(RegisterType16::REG_HL);
	values.sp = m_Cpu->StackPointer;
	values.pc = m_Cpu->ProgramCounter;
	return values;
}

bool CgbEmulator::CheckExecuteBreakpoints(uint16_t pc)
{
	int bank = -1;
	bool bank_read = false;
	int pause_id = 0;

	for (ActiveBreakpoint& active : m_Breakpoints)
	{
		Breakpoint& breakpoint = active.breakpoint;
		if (!breakpoint.enabled || breakpoint.kind != BreakpointKind::Execute || pc < breakpoint.start || pc > breakpoint.end)
		{
			continue;
		}

		if (breakpoint.bank >= 0)
		{
			if (!bank_read)
			{
				bank = GetBankAtLocked(pc);
				bank_read = true;
			}

			if (bank != breakpoint.bank)
			{
				continue;
			}
		}

		DebugCondition::Values values = ConditionValues();
		values.address = pc;
		if (!active.condition.Evaluate(values))
		{
			continue;
		}

		++breakpoint.hits;
		if (breakpoint.action == BreakpointAction::Pause && pause_id == 0)
		{
			pause_id = breakpoint.id;
		}
	}

	if (pause_id == 0)
	{
		return false;
	}

	PauseInfo info;
	info.reason = PauseReason::Breakpoint;
	info.breakpoint_id = pause_id;
	info.kind = BreakpointKind::Execute;
	info.address = pc;
	PauseForDebugger(info);
	return true;
}

void CgbEmulator::CheckMemoryBreakpoints(uint16_t address, uint8_t value, bool write)
{
	int bank = -1;
	bool bank_read = false;

	for (ActiveBreakpoint& active : m_Breakpoints)
	{
		Breakpoint& breakpoint = active.breakpoint;
		if (!breakpoint.enabled || breakpoint.kind == BreakpointKind::Execute || address < breakpoint.start || address > breakpoint.end)
		{
			continue;
		}

		const bool kind_matches = breakpoint.kind == BreakpointKind::ReadWrite || (breakpoint.kind == (write ? BreakpointKind::Write : BreakpointKind::Read));
		if (!kind_matches)
		{
			continue;
		}

		if (breakpoint.bank >= 0)
		{
			if (!bank_read)
			{
				bank = GetBankAtLocked(address);
				bank_read = true;
			}

			if (bank != breakpoint.bank)
			{
				continue;
			}
		}

		DebugCondition::Values values = ConditionValues();
		values.address = address;
		values.value = value;
		if (!active.condition.Evaluate(values))
		{
			continue;
		}

		++breakpoint.hits;

		// The first to hit in an instruction is the one shown
		if (breakpoint.action == BreakpointAction::Pause && !m_BreakPending)
		{
			m_BreakPending = true;
			m_PendingBreak = {};
			m_PendingBreak.reason = PauseReason::Breakpoint;
			m_PendingBreak.breakpoint_id = breakpoint.id;
			m_PendingBreak.kind = write ? BreakpointKind::Write : BreakpointKind::Read;
			m_PendingBreak.address = address;
			m_PendingBreak.value = value;
		}
	}
}

void CgbEmulator::DebugStepInto()
{
	std::lock_guard<std::mutex> lock(m_EmulatorMutex);
	RequestDebugAdvanceLocked(AdvanceMode::StepInto, {});
}

void CgbEmulator::DebugStepOver()
{
	std::lock_guard<std::mutex> lock(m_EmulatorMutex);

	int length = 0;
	if (!m_Halted)
	{
		length = DebugOpcodes::CallLength(ReadBusDirect(m_Cpu->ProgramCounter));
	}

	AdvanceTarget target;
	target.address = static_cast<uint16_t>(m_Cpu->ProgramCounter + length);
	target.stack_pointer = m_Cpu->StackPointer;

	// Anything but a call is the same as stepping into it
	RequestDebugAdvanceLocked(length != 0 ? AdvanceMode::StepOver : AdvanceMode::StepInto, target);
}

void CgbEmulator::DebugStepOut()
{
	std::lock_guard<std::mutex> lock(m_EmulatorMutex);

	AdvanceTarget target;
	target.stack_pointer = m_Cpu->StackPointer;
	RequestDebugAdvanceLocked(AdvanceMode::StepOut, target);
}

void CgbEmulator::DebugRunTo(uint16_t address, int bank)
{
	std::lock_guard<std::mutex> lock(m_EmulatorMutex);

	AdvanceTarget target;
	target.address = address;
	target.bank = bank;
	RequestDebugAdvanceLocked(AdvanceMode::RunTo, target);
}

void CgbEmulator::DebugContinue()
{
	std::lock_guard<std::mutex> lock(m_EmulatorMutex);
	if (!m_Paused)
	{
		return;
	}

	m_SkipExecuteAt = m_Cpu->ProgramCounter;
	Pause(false);
}

bool CgbEmulator::IsDebugRunning() const
{
	std::lock_guard<std::mutex> lock(m_PauseMutex);
	return !m_Paused || m_Advance != AdvanceMode::None;
}

int CgbEmulator::GetBankAt(uint16_t address) const
{
	std::lock_guard<std::mutex> lock(m_EmulatorMutex);
	return GetBankAtLocked(address);
}

int CgbEmulator::GetBankAtLocked(uint16_t address) const
{
	if (address < 0x8000 || (address >= 0xA000 && address < 0xC000))
	{
		if (!m_Cartridge)
		{
			return 0;
		}

		const MapperState mapper = m_Cartridge->GetMapperState();
		if (address < 0x4000) return mapper.rom_bank0;
		if (address < 0x8000) return mapper.rom_bank;
		return mapper.ram_bank;
	}

	if (address < 0xA000)
	{
		return m_Display->IsColour() ? (m_Ppu->GetVideoRamBank() & 1) : 0;
	}

	if (address >= 0xD000 && address < 0xE000)
	{
		return m_Ram->GetWorkRamBank();
	}

	return 0;
}

std::vector<uint8_t> CgbEmulator::PeekBus(uint16_t address, size_t count)
{
	std::lock_guard<std::mutex> lock(m_EmulatorMutex);

	std::vector<uint8_t> bytes(count, 0xFF);
	if (!m_Cartridge)
	{
		return bytes;
	}

	for (size_t i = 0; i < count; ++i)
	{
		bytes[i] = ReadBusDirect(static_cast<uint16_t>(address + i));
	}

	return bytes;
}

void CgbEmulator::SetDebugRegister(DebugRegister reg, uint16_t value)
{
	std::lock_guard<std::mutex> lock(m_EmulatorMutex);
	switch (reg)
	{
		case DebugRegister::AF: m_Cpu->SetRegister(RegisterType16::REG_AF, value); break;
		case DebugRegister::BC: m_Cpu->SetRegister(RegisterType16::REG_BC, value); break;
		case DebugRegister::DE: m_Cpu->SetRegister(RegisterType16::REG_DE, value); break;
		case DebugRegister::HL: m_Cpu->SetRegister(RegisterType16::REG_HL, value); break;
		case DebugRegister::SP: m_Cpu->StackPointer = value; break;
		case DebugRegister::PC: m_Cpu->ProgramCounter = value; break;
	}
}

DebugState CgbEmulator::GetDebugState() const
{
	DebugState state;
	{
		std::lock_guard<std::mutex> lock(m_EmulatorMutex);

		state.af = m_Cpu->GetRegister(RegisterType16::REG_AF);
		state.bc = m_Cpu->GetRegister(RegisterType16::REG_BC);
		state.de = m_Cpu->GetRegister(RegisterType16::REG_DE);
		state.hl = m_Cpu->GetRegister(RegisterType16::REG_HL);
		state.sp = m_Cpu->StackPointer;
		state.pc = m_Cpu->ProgramCounter;

		state.ime = m_Cpu->GetInterruptMasterFlag();
		state.halted = m_Halted;
		state.interrupt_enable = m_Cpu->GetInterruptEnable();
		state.interrupt_flags = m_Cpu->GetInterruptFlags();

		state.ly = m_Display->Read(0xFF44);
		state.lcdc = m_Display->Read(0xFF40);
		state.stat = m_Display->Read(0xFF41);
		state.dot = m_Ppu->GetDot();
		state.frame = m_FrameNumber;

		state.double_speed = IsDoubleSpeedMode();
		state.colour = m_Display->IsColour();

		if (m_Cartridge)
		{
			state.mapper = m_Cartridge->GetMapperState();
		}

		state.video_ram_bank = m_Display->IsColour() ? (m_Ppu->GetVideoRamBank() & 1) : 0;
		state.work_ram_bank = m_Ram->GetWorkRamBank();
		state.call_stack = m_CallStack.GetFrames();
	}

	std::lock_guard<std::mutex> lock(m_PauseMutex);
	state.pause = m_PauseInfo;
	return state;
}
