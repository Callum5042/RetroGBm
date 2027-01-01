#pragma once

#include <memory>
#include <unordered_map>
#include <vector>
#include <array>
#include <string>
#include <fstream>
#include <mutex>
#include <atomic>
#include <condition_variable>
#include <ctime>
#include <chrono>
#include <map>

#include "RetroGBm/Audio/ISoundOutput.h"
#include "RetroGBm/RewindBuffer.h"
#include "RetroGBm/Debugger.h"
#include "RetroGBm/Cheats.h"

class Cpu;
class Ppu;
class Ram;
class Dma;
class Timer;
class Cartridge;
class Joypad;
class Display;
class IBus;
class BaseCartridge;
class Apu;
class Sgb;

class IDisplayOutput;
class ISoundOutput;
class INetworkOutput;

struct CheatCode
{
	std::string name;
	std::vector<std::string> code;
	bool enabled = false;
};

struct EmulatorContext
{
	Cpu* cpu = nullptr;
	IBus* bus = nullptr;

	uint64_t ticks = 0;
	int cycles = 0;
};

class IBus
{
public:
	IBus() = default;
	virtual ~IBus() = default;

	virtual uint8_t ReadBus(uint16_t address) = 0;
	virtual void WriteBus(uint16_t address, uint8_t value) = 0;
};

class CgbEmulator : public IBus
{
	IDisplayOutput* m_DisplayOutput = nullptr;
	ISoundOutput* m_SoundOutput = nullptr;
	INetworkOutput* m_NetworkOutput = nullptr;

public:
	CgbEmulator(IDisplayOutput* display_output, ISoundOutput* sound_output, INetworkOutput* network_output);
	CgbEmulator(std::unique_ptr<BaseCartridge> cartridge, ISoundOutput* soundOutput);
	virtual ~CgbEmulator();

	static CgbEmulator* Instance;
	bool LoadRom(const std::string& path);
	bool LoadRom(const std::vector<uint8_t>& filedata);

	void Tick();
	void Cycle(int machine_cycles);

	void Stop();
	void SetHalt(bool value);
	void SetSpeedMode();
	inline bool IsRunning() { return m_Running; }
	int GetFPS();

	void Pause(bool pause);
	inline bool IsPaused() const { return m_Paused; }

	void StepAdvance();
	void FrameAdvance();

	// Debugger. These lock the emulator, so they are safe to call from the UI thread.
	// Breakpoints belong to the loaded game and are checked between instructions.
	int AddBreakpoint(const Breakpoint& breakpoint, std::string* error = nullptr);
	bool UpdateBreakpoint(const Breakpoint& breakpoint, std::string* error = nullptr);
	bool RemoveBreakpoint(int id);
	void ClearBreakpoints();
	std::vector<Breakpoint> GetBreakpoints() const;

	// Adds an execute breakpoint at the address, or removes the ones there. Returns true if one was added.
	bool ToggleBreakpoint(uint16_t address, int bank);

	// While paused: run one instruction, waiting out a HALT. Over runs a CALL or RST to its return,
	// out runs to the RET that leaves the current routine, to runs until the CPU reaches the address.
	// Breakpoints still hit on the way. Pause(true) stops them early.
	void DebugStepInto();
	void DebugStepOver();
	void DebugStepOut();
	void DebugRunTo(uint16_t address, int bank);

	// Resumes from a pause, running the instruction at PC even if it has an execute breakpoint
	void DebugContinue();

	// The game is running, or a frame advance or debugger step is
	bool IsDebugRunning() const;

	DebugState GetDebugState() const;

	// The bank mapped at an address now: ROM, VRAM, cartridge RAM or WRAM, otherwise 0
	int GetBankAt(uint16_t address) const;

	// Reads the bus as the CPU sees it without the read counting for breakpoints
	std::vector<uint8_t> PeekBus(uint16_t address, size_t count);

	// AF, BC, DE, HL, SP or PC, while paused. The low 4 bits of F always read 0.
	enum class DebugRegister { AF, BC, DE, HL, SP, PC };
	void SetDebugRegister(DebugRegister reg, uint16_t value);

	void Restart();

	void SetEmulationSpeedMultipler(float multipler);

	uint8_t GetOpCode() const;
	inline EmulatorContext* GetContext() { return &m_Context; }

	// Bus
	uint8_t ReadBus(uint16_t address) override;
	uint8_t ReadBusDirect(uint16_t address);

	// ReadBus for DMA, whose reads don't count for read breakpoints
	uint8_t ReadBusWithoutBreakpoints(uint16_t address);

	void WriteBus(uint16_t address, uint8_t value) override;

	uint8_t ReadIO(uint16_t address);
	void WriteIO(uint16_t address, uint8_t value);

	// Stack
	void StackPush(uint8_t data);

	uint8_t StackPop();

	EmulatorContext m_Context;

	inline Cpu* GetCpu() { return m_Cpu.get(); }
	inline Display* GetDisplay() { return m_Display.get(); }
	inline Ppu* GetPpu() { return m_Ppu.get(); }
	inline Dma* GetDma() { return m_Dma.get(); }
	inline Ram* GetRam() { return m_Ram.get(); }
	inline Joypad* GetJoypad() { return m_Joypad.get(); }
	inline BaseCartridge* GetCartridge() { return m_Cartridge.get(); }

	// Only set while running a game with Super Game Boy features
	inline Sgb* GetSgb() { return m_Sgb.get(); }

	void* GetVideoBuffer();
	int GetVideoPitch();

	// What is shown on screen: the 160x144 game, or 256x224 with a Super Game Boy border
	const void* GetScreenBuffer();
	int GetScreenWidth();
	int GetScreenHeight();

	// Draws the Super Game Boy border around games that have one. Off by default.
	void SetSgbBorderEnabled(bool enabled);
	inline bool GetSgbBorderEnabled() const { return m_SgbBorderEnabled; }

	inline bool IsDoubleSpeedMode() const { return (m_DoubleSpeedMode & 0x80) != 0; }
	void SetFramePacingEnabled(bool enabled) { m_FramePacingEnabled = enabled; }
	void SetDmgColourisation(bool enabled);

	// Save states
	void SaveState(const std::string& filepath);
	void LoadState(const std::string& filepath);

	// Rewind: a state is kept every few frames. While rewinding, emulation stops and each tick goes back one state,
	// at the speed the states were taken. Turning it off clears the history
	void SetRewindEnabled(bool enabled);
	inline bool IsRewindEnabled() const { return m_RewindEnabled; }
	inline void SetRewinding(bool rewinding) { m_Rewinding = rewinding; }
	inline bool IsRewinding() const { return m_Rewinding; }
	size_t GetRewindStateCount() const;

	static constexpr int RewindFrameInterval = 2;
	static constexpr int RewindSeconds = 10;
	static constexpr size_t RewindMaxBytes = 64 * 1024 * 1024;

	// Halt bug
	bool m_HaltBug = false;
	bool m_HaltNoJump = false;

	void SetBatteryPath(const std::string& path);

	// TCP Client and Listener
	char m_SerialData[2] = { 0, 0 };

	// Cheat codes - these lock the emulator so they are safe to call from the UI thread.
	// Each cheat can hold GameShark and Game Genie codes, one per line (see ParseCheatCode).
	std::vector<CheatCode> GetGamesharkCodes() const;
	void SetGamesharkCodes(const std::vector<CheatCode>& codes);
	void AddGamesharkCode(const CheatCode& code);
	bool UpdateGamesharkCode(size_t index, const std::string& name, const std::vector<std::string>& code);
	bool RemoveGamesharkCode(size_t index);
	bool SetGamesharkCodeEnabled(size_t index, bool enabled);

	inline bool GetBootRomEnabled() const { return m_EnableBootRom; }
	inline void SetBootRom(bool enable) { m_EnableBootRom = enable; }

	// Network request to sync to the emulator
	void LinkCableData(uint8_t data);

private:
	bool m_FramePacingEnabled = true;
	bool m_DmgColourisation = true;
	mutable std::mutex m_EmulatorMutex;
	std::atomic<bool> m_Paused = false;

	// Frame/step advance and debugger steps while paused
	enum class AdvanceMode { None, Step, Frame, StepInto, StepOver, StepOut, RunTo };
	std::atomic<AdvanceMode> m_Advance = AdvanceMode::None;
	mutable std::mutex m_PauseMutex;
	std::condition_variable m_PauseCondition;
	void RequestAdvance(AdvanceMode mode);
	void FinishAdvance(AdvanceMode mode);

	// Where a debugger step stops: over at address with SP back at stack_pointer or above, out once a
	// return takes SP above stack_pointer, run to at address in bank. Guarded by m_PauseMutex.
	struct AdvanceTarget
	{
		uint16_t address = 0;
		int bank = -1;
		uint16_t stack_pointer = 0;
	};

	AdvanceTarget m_AdvanceTarget;

	// Starts a debugger step while paused. Must be called with m_EmulatorMutex held.
	void RequestDebugAdvanceLocked(AdvanceMode mode, const AdvanceTarget& target);

	// Breakpoints, the call stack and why the debugger paused. Must be used with m_EmulatorMutex held,
	// apart from m_PauseInfo, which is guarded by m_PauseMutex.
	struct ActiveBreakpoint
	{
		Breakpoint breakpoint;
		DebugCondition condition;
	};

	std::vector<ActiveBreakpoint> m_Breakpoints;
	int m_NextBreakpointId = 1;
	bool m_HasExecuteBreakpoints = false;
	bool m_HasMemoryBreakpoints = false;
	void UpdateBreakpointFlags();

	// The CPU's own reads and writes count for breakpoints, not DMA's, the debugger's, or reading the
	// instruction itself: its opcode and operand bytes, from m_InstructionAddress for m_InstructionLength
	bool m_CpuAccess = false;
	uint16_t m_InstructionAddress = 0;
	int m_InstructionLength = 0;
	void CheckMemoryBreakpoints(uint16_t address, uint8_t value, bool write);

	// A read or write breakpoint hit during the instruction, which pauses once it has finished. Interrupts
	// are then dispatched when the game resumes, so the pause shows the instruction after the access.
	bool m_BreakPending = false;
	PauseInfo m_PendingBreak;
	bool m_InterruptsDeferred = false;
	void RunInterrupts();

	// The debugger stopped here, so resuming runs this instruction rather than hitting its execute
	// breakpoint again. -1 for none. Used up by the next instruction run.
	int m_SkipExecuteAt = -1;
	bool CheckExecuteBreakpoints(uint16_t pc);

	PauseInfo m_PauseInfo;
	uint64_t m_PauseSequence = 0;
	void PauseForDebugger(PauseInfo info);

	CallStackTracker m_CallStack;
	uint64_t m_FrameNumber = 0;

	DebugCondition::Values ConditionValues() const;
	int GetBankAtLocked(uint16_t address) const;

	// Frame advance progress - must be used with m_EmulatorMutex held
	bool m_FrameAdvancing = false;
	bool m_FrameAdvanceDone = false;
	int m_FrameAdvanceCycles = 0;

	// Cheat codes - must be called with m_EmulatorMutex held
	void ApplyCheats();
	void RebuildCheats();
	uint8_t ApplyGameGenie(uint16_t address, uint8_t value) const;
	std::vector<CheatCode> m_GamesharkCodes;

	// The enabled codes from m_GamesharkCodes, parsed by RebuildCheats whenever they change
	std::vector<GamesharkToken> m_GamesharkTokens;
	std::vector<GameGenieToken> m_GameGenieTokens;

	uint8_t m_CurrentOpCode = 0x0;

	std::string m_DebugMessage;

	// Subcomponents
	std::unique_ptr<Cpu> m_Cpu;
	std::unique_ptr<Timer> m_Timer;
	std::unique_ptr<Ram> m_Ram;
	std::unique_ptr<BaseCartridge> m_Cartridge;
	std::unique_ptr<Display> m_Display;
	std::unique_ptr<Ppu> m_Ppu;
	std::unique_ptr<Dma> m_Dma;
	std::unique_ptr<Joypad> m_Joypad;
	std::unique_ptr<Apu> m_Apu;
	std::unique_ptr<Sgb> m_Sgb;

	bool m_Running = false;
	bool m_Halted = false;
	uint8_t m_DoubleSpeedMode = 0;

	std::string m_BatteryPath;

	bool GetSaveStateDateCreated(const std::string& filepath, time_t* dateCreated);

	// Every subsystem's state after the save state header, must be called with m_EmulatorMutex held
	void WriteState(std::ostream& file);
	void ReadState(std::istream& file, int version);

	// Play time counts from a restart, or from a state loaded with the time it had already been played.
	// The clock is stopped while paused. Guarded by m_PauseMutex.
	std::chrono::steady_clock::time_point m_PlayStart;
	std::chrono::duration<double> m_PlayedBefore{};
	void SetPausedLocked(bool pause);
	void StartPlayTime(double seconds_played);
	double GetTimePlayed() const;

	// File Checksum
	std::vector<uint8_t> m_FileChecksum;

	// Boot ROM
	bool m_EnableBootRom = false;
	bool m_MapBootRom = true;

	bool m_SgbBorderEnabled = false;

	// Rewind - must be used with m_EmulatorMutex held
	std::atomic<bool> m_RewindEnabled = true;
	std::atomic<bool> m_Rewinding = false;
	RewindBuffer m_Rewind{ RewindSeconds * 60 / RewindFrameInterval, RewindMaxBytes };
	bool m_FrameEnded = false;
	int m_FramesSinceRewindState = 0;
	int m_CyclesSinceRewindState = 0;
	void ResetRewind();
	void CaptureRewindState();
	void RewindStep();

	// Undocumented CGB registers $FF72-$FF75 (only bits 4-6 of $FF75 are stored)
	std::array<uint8_t, 4> m_UndocumentedRegisters{};
};
