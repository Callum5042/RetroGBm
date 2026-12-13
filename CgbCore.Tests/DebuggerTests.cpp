#include "CppUnitTest.h"
#include "NullDisplayOutput.h"
#include "NullNetworkOutput.h"
#include "NullSoundOutput.h"

#include <RetroGBm/CgbEmulator.h>
#include <RetroGBm/Cpu.h>
#include <RetroGBm/Debugger.h>
#include <RetroGBm/Disassembler.h>

#include <initializer_list>
#include <string>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace CgbCoreTests
{
	namespace
	{
		// ROM only cartridge: $0100 jumps to $0150, where the test's code goes. Every other byte is a NOP.
		struct TestEmulator
		{
			NullDisplayOutput display_output;
			NullSoundOutput sound_output;
			NullNetworkOutput network_output;
			CgbEmulator emulator{ &display_output, &sound_output, &network_output };

			TestEmulator(std::initializer_list<std::pair<uint16_t, std::vector<uint8_t>>> code)
			{
				std::vector<uint8_t> rom(0x8000, 0x00);
				rom[0x100] = 0xC3;
				rom[0x101] = 0x50;
				rom[0x102] = 0x01;

				for (const auto& [address, bytes] : code)
				{
					std::copy(bytes.begin(), bytes.end(), rom.begin() + address);
				}

				emulator.SetFramePacingEnabled(false);
				emulator.LoadRom(rom);
			}

			// Ticks until the debugger stops the game, at most max_ticks times
			void RunUntilStopped(int max_ticks = 1000)
			{
				for (int i = 0; i < max_ticks && emulator.IsDebugRunning(); ++i)
				{
					emulator.Tick();
				}
			}

			// Runs to the address with a breakpoint, then removes it
			void RunTo(uint16_t address)
			{
				Breakpoint breakpoint;
				breakpoint.start = address;
				breakpoint.end = address;
				const int id = emulator.AddBreakpoint(breakpoint);
				RunUntilStopped();
				emulator.RemoveBreakpoint(id);
			}

			uint16_t Pc() { return emulator.GetCpu()->ProgramCounter; }
		};

		bool Evaluate(const std::string& text, const DebugCondition::Values& values)
		{
			DebugCondition condition;
			std::string error;
			Assert::IsTrue(condition.Parse(text, &error), std::wstring(error.begin(), error.end()).c_str());
			return condition.Evaluate(values);
		}

		bool Parses(const std::string& text)
		{
			DebugCondition condition;
			std::string error;
			const bool parsed = condition.Parse(text, &error);
			Assert::AreEqual(parsed, error.empty());
			return parsed;
		}

		// CALL $0200 at $0150, then NOPs. The routine at $0200 is NOP, NOP, RET.
		const std::initializer_list<std::pair<uint16_t, std::vector<uint8_t>>> CallCode =
		{
			{ 0x150, { 0xCD, 0x00, 0x02 } },
			{ 0x200, { 0x00, 0x00, 0xC9 } },
		};
	}

	TEST_CLASS(DebuggerTests)
	{
	public:
		TEST_METHOD(Condition_Empty_IsTrue)
		{
			Assert::IsTrue(Evaluate("", {}));
			Assert::IsTrue(Evaluate("   ", {}));
		}

		TEST_METHOD(Condition_RegistersAndNumbers_Compare)
		{
			DebugCondition::Values values;
			values.af = 0x9050;
			values.bc = 0x1234;
			values.hl = 0xC0DE;

			Assert::IsTrue(Evaluate("a == $90", values));
			Assert::IsTrue(Evaluate("A == 0x90", values));
			Assert::IsTrue(Evaluate("a == 144", values));
			Assert::IsTrue(Evaluate("f == %01010000", values));
			Assert::IsTrue(Evaluate("b == $12 && c == $34", values));
			Assert::IsTrue(Evaluate("hl >= $C000 && hl < $D000", values));
			Assert::IsFalse(Evaluate("a != $90", values));
			Assert::IsTrue(Evaluate("(bc + 1) * 2 == $246A", values));
		}

		TEST_METHOD(Condition_Flags_ReadFromF)
		{
			// F = $50: N and C set, Z and H clear
			DebugCondition::Values values;
			values.af = 0x0050;

			Assert::IsTrue(Evaluate("nf && cf", values));
			Assert::IsTrue(Evaluate("!zf && !hf", values));
			Assert::IsFalse(Evaluate("zf || hf", values));
		}

		TEST_METHOD(Condition_ValueAndAddress_FromTheAccess)
		{
			DebugCondition::Values values;
			values.value = 0x91;
			values.address = 0xFF40;

			Assert::IsTrue(Evaluate("value & $80", values));
			Assert::IsFalse(Evaluate("value & $02", values));
			Assert::IsTrue(Evaluate("address == $FF40", values));
		}

		TEST_METHOD(Condition_Precedence_IsCLike)
		{
			Assert::IsTrue(Evaluate("1 + 2 * 3 == 7", {}));
			Assert::IsTrue(Evaluate("1 | 2 == 2", {}));
			Assert::IsTrue(Evaluate("-1 < 0", {}));
			Assert::IsTrue(Evaluate("~0 & $FF == $FF", {}));
			Assert::IsTrue(Evaluate("1 << 4 == 16", {}));
			Assert::IsTrue(Evaluate("10 % 4 == 2", {}));
			Assert::IsTrue(Evaluate("1 / 0 == 0", {}));
		}

		TEST_METHOD(Condition_Mistakes_DoNotParse)
		{
			Assert::IsFalse(Parses("a =="));
			Assert::IsFalse(Parses("foo == 1"));
			Assert::IsFalse(Parses("(a == 1"));
			Assert::IsFalse(Parses("a == 1)"));
			Assert::IsFalse(Parses("$"));
			Assert::IsFalse(Parses("$FG"));
			Assert::IsFalse(Parses("a = 1"));
			Assert::IsTrue(Parses("a == 1"));
		}

		TEST_METHOD(ExecuteBreakpoint_Hit_PausesBeforeTheInstruction)
		{
			// Arrange
			TestEmulator test({});
			Breakpoint breakpoint;
			breakpoint.start = 0x153;
			breakpoint.end = 0x153;
			const int id = test.emulator.AddBreakpoint(breakpoint);

			// Act
			test.RunUntilStopped();

			// Assert
			const DebugState state = test.emulator.GetDebugState();
			Assert::AreEqual(0x153, static_cast<int>(test.Pc()));
			Assert::IsTrue(test.emulator.IsPaused());
			Assert::IsTrue(state.pause.reason == PauseReason::Breakpoint);
			Assert::AreEqual(id, state.pause.breakpoint_id);
			Assert::AreEqual(1ull, static_cast<unsigned long long>(test.emulator.GetBreakpoints()[0].hits));
		}

		TEST_METHOD(ExecuteBreakpoint_Resumed_RunsPastIt)
		{
			// Arrange
			TestEmulator test({});
			test.RunTo(0x153);
			Breakpoint breakpoint;
			breakpoint.start = 0x153;
			breakpoint.end = 0x153;
			test.emulator.AddBreakpoint(breakpoint);

			// Act
			test.emulator.Pause(false);
			test.emulator.Tick();

			// Assert
			Assert::AreEqual(0x154, static_cast<int>(test.Pc()));
			Assert::IsFalse(test.emulator.IsPaused());
		}

		TEST_METHOD(ExecuteBreakpoint_PauseAndResumeOnIt_StillHits)
		{
			// Arrange: the JP at $0100 runs, so $0150 is next, but its breakpoint hasn't been checked yet
			TestEmulator test({});
			test.emulator.Tick();
			Breakpoint breakpoint;
			breakpoint.start = 0x150;
			breakpoint.end = 0x150;
			test.emulator.AddBreakpoint(breakpoint);

			// Act: paused and resumed as for a screenshot
			test.emulator.Pause(true);
			test.emulator.Pause(false);
			test.RunUntilStopped(10);

			// Assert
			Assert::AreEqual(0x150, static_cast<int>(test.Pc()));
			Assert::IsTrue(test.emulator.GetDebugState().pause.reason == PauseReason::Breakpoint);
		}

		TEST_METHOD(ExecuteBreakpoint_AtStartAfterRestart_Hits)
		{
			// Arrange: stopped by the debugger elsewhere, with a breakpoint where the game starts
			TestEmulator test({});
			test.RunTo(0x153);
			Breakpoint breakpoint;
			breakpoint.start = 0x100;
			breakpoint.end = 0x100;
			test.emulator.AddBreakpoint(breakpoint);

			// Act
			test.emulator.Restart();
			test.RunUntilStopped(10);

			// Assert
			Assert::AreEqual(0x100, static_cast<int>(test.Pc()));
			Assert::IsTrue(test.emulator.GetDebugState().pause.reason == PauseReason::Breakpoint);
		}

		TEST_METHOD(DebugContinue_OnBreakpointAfterPause_RunsIt)
		{
			// Arrange: paused by hand at $0150, which has a breakpoint
			TestEmulator test({});
			test.emulator.Tick();
			Breakpoint breakpoint;
			breakpoint.start = 0x150;
			breakpoint.end = 0x150;
			test.emulator.AddBreakpoint(breakpoint);
			test.emulator.Pause(true);

			// Act
			test.emulator.DebugContinue();
			test.emulator.Tick();

			// Assert
			Assert::AreEqual(0x151, static_cast<int>(test.Pc()));
			Assert::IsFalse(test.emulator.IsPaused());
		}

		TEST_METHOD(UpdateBreakpoint_OldCopy_KeepsTheHitCount)
		{
			// Arrange: NOP at $0150, then JR back to it, counted
			TestEmulator test({ { 0x151, { 0x18, 0xFD } } });
			Breakpoint breakpoint;
			breakpoint.start = 0x150;
			breakpoint.end = 0x150;
			breakpoint.action = BreakpointAction::Count;
			test.emulator.AddBreakpoint(breakpoint);
			test.RunUntilStopped(11);
			Breakpoint old_copy = test.emulator.GetBreakpoints()[0];
			test.RunUntilStopped(10);

			// Act: edited from the copy taken 5 hits ago
			old_copy.condition = "a != $FF";
			Assert::IsTrue(test.emulator.UpdateBreakpoint(old_copy));

			// Assert
			const Breakpoint updated = test.emulator.GetBreakpoints()[0];
			Assert::AreEqual(10ull, static_cast<unsigned long long>(updated.hits));
			Assert::AreEqual(std::string("a != $FF"), updated.condition);
		}

		TEST_METHOD(ExecuteBreakpoint_Disabled_DoesNotHit)
		{
			// Arrange
			TestEmulator test({});
			Breakpoint breakpoint;
			breakpoint.start = 0x153;
			breakpoint.end = 0x153;
			breakpoint.enabled = false;
			test.emulator.AddBreakpoint(breakpoint);

			// Act
			test.RunUntilStopped(10);

			// Assert
			Assert::IsFalse(test.emulator.IsPaused());
			Assert::IsTrue(test.Pc() > 0x153);
		}

		TEST_METHOD(ExecuteBreakpoint_ConditionFalse_DoesNotHit)
		{
			// Arrange: A is $11 after the boot ROM
			TestEmulator test({});
			Breakpoint breakpoint;
			breakpoint.start = 0x153;
			breakpoint.end = 0x153;
			breakpoint.condition = "a == $12";
			test.emulator.AddBreakpoint(breakpoint);

			// Act
			test.RunUntilStopped(10);

			// Assert
			Assert::IsFalse(test.emulator.IsPaused());
		}

		TEST_METHOD(ExecuteBreakpoint_CountOnly_CountsWithoutPausing)
		{
			// Arrange: NOP at $0150, then JR back to it
			TestEmulator test({ { 0x151, { 0x18, 0xFD } } });
			Breakpoint breakpoint;
			breakpoint.start = 0x150;
			breakpoint.end = 0x150;
			breakpoint.action = BreakpointAction::Count;
			test.emulator.AddBreakpoint(breakpoint);

			// Act: the jump, then 5 times round the loop
			test.RunUntilStopped(11);

			// Assert
			Assert::IsFalse(test.emulator.IsPaused());
			Assert::AreEqual(5ull, static_cast<unsigned long long>(test.emulator.GetBreakpoints()[0].hits));
		}

		TEST_METHOD(AddBreakpoint_BadCondition_IsRefused)
		{
			TestEmulator test({});
			Breakpoint breakpoint;
			breakpoint.condition = "a ==";

			std::string error;
			Assert::AreEqual(0, test.emulator.AddBreakpoint(breakpoint, &error));
			Assert::IsFalse(error.empty());
			Assert::AreEqual(size_t(0), test.emulator.GetBreakpoints().size());
		}

		TEST_METHOD(ToggleBreakpoint_Twice_AddsThenRemoves)
		{
			TestEmulator test({});

			Assert::IsTrue(test.emulator.ToggleBreakpoint(0x0200, -1));
			Assert::AreEqual(size_t(1), test.emulator.GetBreakpoints().size());

			Assert::IsFalse(test.emulator.ToggleBreakpoint(0x0200, -1));
			Assert::AreEqual(size_t(0), test.emulator.GetBreakpoints().size());
		}

		TEST_METHOD(WriteBreakpoint_Hit_PausesAfterTheInstruction)
		{
			// Arrange: LD A, $42 then LD ($C000), A
			TestEmulator test({ { 0x150, { 0x3E, 0x42, 0xEA, 0x00, 0xC0 } } });
			Breakpoint breakpoint;
			breakpoint.kind = BreakpointKind::Write;
			breakpoint.start = 0xC000;
			breakpoint.end = 0xC0FF;
			breakpoint.condition = "value == $42";
			const int id = test.emulator.AddBreakpoint(breakpoint);

			// Act
			test.RunUntilStopped();

			// Assert
			const DebugState state = test.emulator.GetDebugState();
			Assert::AreEqual(0x155, static_cast<int>(test.Pc()));
			Assert::IsTrue(state.pause.reason == PauseReason::Breakpoint);
			Assert::AreEqual(id, state.pause.breakpoint_id);
			Assert::IsTrue(state.pause.kind == BreakpointKind::Write);
			Assert::AreEqual(0xC000, static_cast<int>(state.pause.address));
			Assert::AreEqual(0x42, static_cast<int>(state.pause.value));
		}

		TEST_METHOD(WriteBreakpoint_Read_DoesNotHit)
		{
			// Arrange: LD A, ($C000)
			TestEmulator test({ { 0x150, { 0xFA, 0x00, 0xC0 } } });
			Breakpoint breakpoint;
			breakpoint.kind = BreakpointKind::Write;
			breakpoint.start = 0xC000;
			breakpoint.end = 0xC000;
			test.emulator.AddBreakpoint(breakpoint);

			// Act
			test.RunUntilStopped(10);

			// Assert
			Assert::IsFalse(test.emulator.IsPaused());
		}

		TEST_METHOD(ReadBreakpoint_Read_Hits)
		{
			// Arrange: LD A, ($C000)
			TestEmulator test({ { 0x150, { 0xFA, 0x00, 0xC0 } } });
			Breakpoint breakpoint;
			breakpoint.kind = BreakpointKind::ReadWrite;
			breakpoint.start = 0xC000;
			breakpoint.end = 0xC000;
			test.emulator.AddBreakpoint(breakpoint);

			// Act
			test.RunUntilStopped();

			// Assert
			const DebugState state = test.emulator.GetDebugState();
			Assert::AreEqual(0x153, static_cast<int>(test.Pc()));
			Assert::IsTrue(state.pause.kind == BreakpointKind::Read);
		}

		TEST_METHOD(ReadBreakpoint_OperandBytes_DoNotHit)
		{
			// Arrange: LD A, $00 at $0150, then LD A, ($0151), which reads the first one's operand as data
			TestEmulator test({ { 0x150, { 0x3E, 0x00, 0xFA, 0x51, 0x01 } } });
			Breakpoint breakpoint;
			breakpoint.kind = BreakpointKind::Read;
			breakpoint.start = 0x150;
			breakpoint.end = 0x154;
			test.emulator.AddBreakpoint(breakpoint);

			// Act
			test.RunUntilStopped();

			// Assert: only the data read, after the second instruction
			const DebugState state = test.emulator.GetDebugState();
			Assert::AreEqual(0x155, static_cast<int>(test.Pc()));
			Assert::AreEqual(0x151, static_cast<int>(state.pause.address));
			Assert::AreEqual(1ull, static_cast<unsigned long long>(test.emulator.GetBreakpoints()[0].hits));
		}

		TEST_METHOD(WriteBreakpoint_EnablesAnInterrupt_PausesBeforeItIsTaken)
		{
			// Arrange: EI, LD A, $01, LDH ($0F), A sets IF, then LDH ($FF), A sets IE, so VBlank is taken straight after
			TestEmulator test({ { 0x150, { 0xFB, 0x3E, 0x01, 0xE0, 0x0F, 0xE0, 0xFF } } });
			Breakpoint breakpoint;
			breakpoint.kind = BreakpointKind::Write;
			breakpoint.start = 0xFFFF;
			breakpoint.end = 0xFFFF;
			test.emulator.AddBreakpoint(breakpoint);

			// Act
			test.RunUntilStopped();

			// Assert: stopped after the write, not at the vector
			Assert::AreEqual(0x157, static_cast<int>(test.Pc()));
			Assert::IsTrue(test.emulator.GetDebugState().call_stack.empty());

			// Act: resuming takes the interrupt before anything else runs
			test.emulator.DebugContinue();
			test.emulator.Tick();

			// Assert: the NOP at the vector ran, called from where it stopped
			Assert::AreEqual(0x41, static_cast<int>(test.Pc()));
			const DebugState state = test.emulator.GetDebugState();
			Assert::AreEqual(size_t(1), state.call_stack.size());
			Assert::IsTrue(state.call_stack[0].interrupt);
			Assert::AreEqual(0x157, static_cast<int>(state.call_stack[0].return_address));
		}

		TEST_METHOD(InstructionLength_EveryOpcode_MatchesTheDisassembler)
		{
			for (int opcode = 0; opcode < 0x100; ++opcode)
			{
				const uint8_t bytes[] = { static_cast<uint8_t>(opcode), 0x00, 0x00 };
				const int expected = Disassembler::Decode(bytes, 0x150).length;
				Assert::AreEqual(expected, DebugOpcodes::InstructionLength(static_cast<uint8_t>(opcode)), std::to_wstring(opcode).c_str());
			}
		}

		TEST_METHOD(StepInto_Call_StopsInTheRoutine)
		{
			// Arrange
			TestEmulator test(CallCode);
			test.RunTo(0x150);

			// Act
			test.emulator.DebugStepInto();
			test.RunUntilStopped();

			// Assert
			const DebugState state = test.emulator.GetDebugState();
			Assert::AreEqual(0x200, static_cast<int>(test.Pc()));
			Assert::IsTrue(state.pause.reason == PauseReason::Step);
			Assert::AreEqual(size_t(1), state.call_stack.size());
			Assert::AreEqual(0x150, static_cast<int>(state.call_stack[0].call_address));
			Assert::AreEqual(0x200, static_cast<int>(state.call_stack[0].target));
			Assert::AreEqual(0x153, static_cast<int>(state.call_stack[0].return_address));
			Assert::IsFalse(state.call_stack[0].interrupt);
		}

		TEST_METHOD(StepOver_Call_StopsAfterIt)
		{
			// Arrange
			TestEmulator test(CallCode);
			test.RunTo(0x150);

			// Act
			test.emulator.DebugStepOver();
			test.RunUntilStopped();

			// Assert
			const DebugState state = test.emulator.GetDebugState();
			Assert::AreEqual(0x153, static_cast<int>(test.Pc()));
			Assert::IsTrue(state.pause.reason == PauseReason::Step);
			Assert::IsTrue(state.call_stack.empty());
		}

		TEST_METHOD(StepOver_BreakpointInTheRoutine_StopsThere)
		{
			// Arrange
			TestEmulator test(CallCode);
			test.RunTo(0x150);
			Breakpoint breakpoint;
			breakpoint.start = 0x201;
			breakpoint.end = 0x201;
			test.emulator.AddBreakpoint(breakpoint);

			// Act
			test.emulator.DebugStepOver();
			test.RunUntilStopped();

			// Assert
			Assert::AreEqual(0x201, static_cast<int>(test.Pc()));
			Assert::IsTrue(test.emulator.GetDebugState().pause.reason == PauseReason::Breakpoint);
		}

		TEST_METHOD(StepOver_NotACall_StepsOneInstruction)
		{
			// Arrange
			TestEmulator test({});
			test.RunTo(0x150);

			// Act
			test.emulator.DebugStepOver();
			test.RunUntilStopped();

			// Assert
			Assert::AreEqual(0x151, static_cast<int>(test.Pc()));
		}

		TEST_METHOD(StepOut_InRoutine_StopsAfterTheCall)
		{
			// Arrange
			TestEmulator test(CallCode);
			test.RunTo(0x201);

			// Act
			test.emulator.DebugStepOut();
			test.RunUntilStopped();

			// Assert
			const DebugState state = test.emulator.GetDebugState();
			Assert::AreEqual(0x153, static_cast<int>(test.Pc()));
			Assert::IsTrue(state.pause.reason == PauseReason::Step);
			Assert::IsTrue(state.call_stack.empty());
		}

		TEST_METHOD(RunTo_Address_StopsBeforeIt)
		{
			// Arrange
			TestEmulator test(CallCode);
			test.RunTo(0x150);

			// Act
			test.emulator.DebugRunTo(0x202, -1);
			test.RunUntilStopped();

			// Assert
			Assert::AreEqual(0x202, static_cast<int>(test.Pc()));
			Assert::IsTrue(test.emulator.GetDebugState().pause.reason == PauseReason::Step);
		}

		TEST_METHOD(DebugStep_NotPaused_Ignored)
		{
			// Arrange
			TestEmulator test({});

			// Act
			test.emulator.DebugStepInto();

			// Assert
			Assert::IsFalse(test.emulator.IsPaused());
			Assert::IsTrue(test.emulator.IsDebugRunning());
		}

		TEST_METHOD(Pause_DuringStepOver_StopsIt)
		{
			// Arrange: the routine at $0200 loops forever
			TestEmulator test({ { 0x150, { 0xCD, 0x00, 0x02 } }, { 0x200, { 0x18, 0xFE } } });
			test.RunTo(0x150);
			test.emulator.DebugStepOver();
			test.emulator.Tick();
			test.emulator.Tick();

			// Act
			test.emulator.Pause(true);
			const uint16_t pc = test.Pc();
			test.emulator.Tick();

			// Assert
			Assert::IsFalse(test.emulator.IsDebugRunning());
			Assert::AreEqual(static_cast<int>(pc), static_cast<int>(test.Pc()));
		}

		TEST_METHOD(SetDebugRegister_Pc_MovesExecution)
		{
			// Arrange
			TestEmulator test({});
			test.RunTo(0x150);

			// Act
			test.emulator.SetDebugRegister(CgbEmulator::DebugRegister::PC, 0x0300);
			test.emulator.SetDebugRegister(CgbEmulator::DebugRegister::AF, 0x12FF);

			// Assert: F keeps only its top 4 bits
			const DebugState state = test.emulator.GetDebugState();
			Assert::AreEqual(0x0300, static_cast<int>(state.pc));
			Assert::AreEqual(0x12F0, static_cast<int>(state.af));
		}

		TEST_METHOD(GetBankAt_RomOnly_FixedBanks)
		{
			TestEmulator test({});

			Assert::AreEqual(0, test.emulator.GetBankAt(0x0150));
			Assert::AreEqual(1, test.emulator.GetBankAt(0x4000));
			Assert::AreEqual(0, test.emulator.GetBankAt(0x8000));
			Assert::AreEqual(1, test.emulator.GetBankAt(0xD000));
		}

		TEST_METHOD(PeekBus_ReadsWithoutHittingBreakpoints)
		{
			// Arrange
			TestEmulator test({ { 0x150, { 0x3E, 0x42 } } });
			Breakpoint breakpoint;
			breakpoint.kind = BreakpointKind::Read;
			breakpoint.start = 0x0150;
			breakpoint.end = 0x0151;
			test.emulator.AddBreakpoint(breakpoint);

			// Act
			const std::vector<uint8_t> bytes = test.emulator.PeekBus(0x150, 2);

			// Assert
			Assert::AreEqual(0x3E, static_cast<int>(bytes[0]));
			Assert::AreEqual(0x42, static_cast<int>(bytes[1]));
			Assert::AreEqual(0ull, static_cast<unsigned long long>(test.emulator.GetBreakpoints()[0].hits));
		}

		TEST_METHOD(CallStack_CallAndReturn_PushesThenPops)
		{
			CallStackTracker tracker;

			tracker.OnInstruction(0xCD, 0x150, 0xFFFE, 0x200, 0xFFFC);
			Assert::AreEqual(size_t(1), tracker.GetFrames().size());

			tracker.OnInstruction(0xC9, 0x202, 0xFFFC, 0x153, 0xFFFE);
			Assert::AreEqual(size_t(0), tracker.GetFrames().size());
		}

		TEST_METHOD(CallStack_ConditionalCallNotTaken_NoFrame)
		{
			CallStackTracker tracker;

			tracker.OnInstruction(0xC4, 0x150, 0xFFFE, 0x153, 0xFFFE);
			Assert::AreEqual(size_t(0), tracker.GetFrames().size());
		}

		TEST_METHOD(CallStack_Rst_ReturnsToTheNextByte)
		{
			CallStackTracker tracker;

			tracker.OnInstruction(0xEF, 0x150, 0xFFFE, 0x0028, 0xFFFC);
			Assert::AreEqual(size_t(1), tracker.GetFrames().size());
			Assert::AreEqual(0x151, static_cast<int>(tracker.GetFrames()[0].return_address));
		}

		TEST_METHOD(CallStack_Interrupt_PushesAnInterruptFrame)
		{
			CallStackTracker tracker;

			tracker.OnInterrupts(0x300, 0xFFFE, 0x0040, 0xFFFC);

			Assert::AreEqual(size_t(1), tracker.GetFrames().size());
			Assert::IsTrue(tracker.GetFrames()[0].interrupt);
			Assert::AreEqual(0x300, static_cast<int>(tracker.GetFrames()[0].return_address));
		}

		TEST_METHOD(CallStack_StackMovedUp_DropsFrames)
		{
			CallStackTracker tracker;
			tracker.OnInstruction(0xCD, 0x150, 0xFFFE, 0x200, 0xFFFC);
			tracker.OnInstruction(0xCD, 0x200, 0xFFFC, 0x300, 0xFFFA);

			// LD SP, $FFFE
			tracker.OnInstruction(0x31, 0x300, 0xFFFA, 0x303, 0xFFFE);

			Assert::AreEqual(size_t(0), tracker.GetFrames().size());
		}
	};
}
