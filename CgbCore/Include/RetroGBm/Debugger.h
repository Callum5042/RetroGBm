#pragma once

#include <cstdint>
#include <string>
#include <vector>

// What a breakpoint stops on
enum class BreakpointKind
{
	// The CPU is about to run the instruction at the address
	Execute,

	// The CPU reads or writes a byte in the range. Opcode fetches don't count, operands do.
	Read,
	Write,
	ReadWrite
};

// What happens when a breakpoint hits and its condition holds
enum class BreakpointAction
{
	Pause,

	// Only the hit count goes up
	Count
};

struct Breakpoint
{
	// Given by the emulator when the breakpoint is added
	int id = 0;

	BreakpointKind kind = BreakpointKind::Execute;

	// First to last address, inclusive
	uint16_t start = 0;
	uint16_t end = 0;

	// Only hits while this bank is mapped at the address, or any bank when -1
	int bank = -1;

	// An expression such as "a == $90" or "value & $80", see DebugCondition. Empty is always true.
	std::string condition;

	BreakpointAction action = BreakpointAction::Pause;
	bool enabled = true;
	uint64_t hits = 0;
};

// A routine the CPU is in, from a CALL, a taken conditional CALL, an RST or an interrupt
struct CallFrame
{
	// Where the CALL or RST is, or the instruction an interrupt came before
	uint16_t call_address = 0;

	// Where the routine starts
	uint16_t target = 0;

	uint16_t return_address = 0;

	// Where the return address was pushed. The frame ends once SP is above this.
	uint16_t stack_pointer = 0;

	bool interrupt = false;
};

enum class PauseReason
{
	// Not paused by the debugger: Pause was called, or the game hasn't been paused
	None,

	Breakpoint,

	// Step into, over or out, or run to an address, finished
	Step
};

struct PauseInfo
{
	PauseReason reason = PauseReason::None;

	// The breakpoint that hit, and for a read or write what was accessed
	int breakpoint_id = 0;
	BreakpointKind kind = BreakpointKind::Execute;
	uint16_t address = 0;
	uint8_t value = 0;

	// Goes up every time the debugger pauses the game, so a window can tell a new pause from an old one
	uint64_t sequence = 0;
};

// Mapped banks, for showing and for breakpoints with a bank
struct MapperState
{
	// Banks at $0000-$3FFF and $4000-$7FFF
	int rom_bank0 = 0;
	int rom_bank = 1;

	int ram_bank = 0;
	bool ram_enabled = false;

	// MBC1's banking mode, or -1 for mappers without one
	int banking_mode = -1;
};

// A copy of what the debugger shows, taken between instructions
struct DebugState
{
	uint16_t af = 0, bc = 0, de = 0, hl = 0, sp = 0, pc = 0;

	bool ime = false;
	bool halted = false;
	uint8_t interrupt_enable = 0;
	uint8_t interrupt_flags = 0;

	uint8_t ly = 0;
	uint8_t lcdc = 0;
	uint8_t stat = 0;

	// Dot in the current line, 0-455
	uint16_t dot = 0;

	// Frames drawn since the game started
	uint64_t frame = 0;

	bool double_speed = false;
	bool colour = false;

	MapperState mapper;
	int video_ram_bank = 0;
	int work_ram_bank = 1;

	// Outermost first
	std::vector<CallFrame> call_stack;

	PauseInfo pause;
};

// A breakpoint condition, parsed once and evaluated each time its breakpoint's address is hit.
// C-like operators and precedence: || && | ^ & == != < <= > >= << >> + - * / % and unary ! ~ -.
// Numbers: $FF, 0xFF, %1010 or 255. Names, any case: the registers a f b c d e h l af bc de hl sp pc,
// the flags zf nf hf cf (0 or 1), and for read and write breakpoints value (the byte) and address.
class DebugCondition
{
public:
	struct Values
	{
		uint16_t af = 0, bc = 0, de = 0, hl = 0, sp = 0, pc = 0;
		uint8_t value = 0;
		uint16_t address = 0;
	};

	// Empty text parses to a condition that is always true
	bool Parse(const std::string& text, std::string* error);

	bool Evaluate(const Values& values) const;

private:
	enum class Op : uint8_t
	{
		Number,
		Variable,
		Negate,
		Not,
		Complement,
		Multiply,
		Divide,
		Modulo,
		Add,
		Subtract,
		ShiftLeft,
		ShiftRight,
		Less,
		LessEqual,
		Greater,
		GreaterEqual,
		Equal,
		NotEqual,
		BitAnd,
		BitXor,
		BitOr,
		LogicalAnd,
		LogicalOr
	};

	struct Token
	{
		Op op = Op::Number;
		int64_t value = 0;
	};

	// Reverse Polish order
	std::vector<Token> m_Program;
};

// The CPU's call stack, followed from the instructions it runs
class CallStackTracker
{
public:
	// After an instruction. A taken CALL or RST pushed a return address, so SP went down by 2.
	void OnInstruction(uint8_t opcode, uint16_t pc_before, uint16_t sp_before, uint16_t pc, uint16_t sp);

	// After interrupts were handled. An interrupt that was dispatched pushed PC and jumped to its vector.
	void OnInterrupts(uint16_t pc_before, uint16_t sp_before, uint16_t pc, uint16_t sp);

	void Clear() { m_Frames.clear(); }
	inline const std::vector<CallFrame>& GetFrames() const { return m_Frames; }

	static constexpr size_t MaxDepth = 256;

private:
	std::vector<CallFrame> m_Frames;

	// Frames whose return address is below SP have returned, or the stack was moved
	void Unwind(uint16_t sp);
	void Push(const CallFrame& frame);
};

// Instruction shapes the debugger steps over and out of
namespace DebugOpcodes
{
	// CALL, CALL cc and RST: their length, or 0 for anything else
	int CallLength(uint8_t opcode);

	// RET, RET cc and RETI
	bool IsReturn(uint8_t opcode);

	// Bytes in the instruction, opcode and operands: 1 to 3, and 2 for CB-prefixed ones
	int InstructionLength(uint8_t opcode);
}
