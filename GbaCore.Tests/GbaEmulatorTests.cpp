#include "CppUnitTest.h"

#include <GbaCore/Cartridge/CartridgeHeader.h>
#include <GbaCore/GbaEmulator.h>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;
using namespace Gba;

namespace GbaCoreTests
{
	TEST_CLASS(GbaEmulatorTests)
	{
	public:
		TEST_METHOD(Tick_BundledArmRomBranchesToEntryPointAndCallsSubroutine)
		{
			GbaEmulator emulator;
			const auto root = std::filesystem::path(__FILE__).parent_path().parent_path();
			const auto rom = root / "RetroGBm/Resources/testroms/GBA/jsmolka/arm/arm.gba";
			Assert::IsTrue(emulator.LoadRom(rom));

			Assert::AreEqual(0x08000000u, emulator.GetPC());
			Assert::AreEqual(0xEA00002Eu, emulator.Tick().value());
			Assert::AreEqual(0x080000C0u, emulator.GetPC());
			Assert::AreEqual(0u, emulator.GetLR());

			Assert::AreEqual(0xEB000780u, emulator.Tick().value());
			Assert::AreEqual(0x080000C4u, emulator.GetLR());
			Assert::AreEqual(0x08001EC8u, emulator.GetPC());
			Assert::AreEqual(0x03007F00u, emulator.GetSP());
			Assert::AreEqual(0xE92D4003u, emulator.Tick().value());
			Assert::AreEqual(0x08001ECCu, emulator.GetPC());
			Assert::AreEqual(0x03007EF4u, emulator.GetSP());
			Assert::AreEqual(0x080000C4u, emulator.ReadWord(0x03007EFC).value());
			Assert::AreEqual(0xE3A00004u, emulator.Tick().value());
			Assert::AreEqual(4u, emulator.GetRegister(0));
			Assert::AreEqual(0x08001ED0u, emulator.GetPC());
			Assert::AreEqual(0xE3800B01u, emulator.ReadWord(emulator.GetPC()).value());

			emulator.Restart();
			Assert::AreEqual(0u, emulator.GetRegister(0));
			Assert::AreEqual(0x03007F00u, emulator.GetSP());
			Assert::AreEqual(0u, emulator.ReadWord(0x03007EFC).value());
			Assert::AreEqual(RomBase, emulator.GetPC());
			Assert::AreEqual(0u, emulator.GetLR());
		}

		TEST_METHOD(Execute_MoveImmediateRotatesAndReplacesDestination)
		{
			Bus bus;
			Cpu cpu;
			cpu.Registers[0] = 4;
			cpu.Registers[1] = 0xFFFFFFFF;
			cpu.Execute(bus, 0xE3A01301); // MOV r1, #0x04000000
			Assert::AreEqual(0x04000000u, cpu.Registers[1]);
			Assert::AreEqual(4u, cpu.Registers[0]);
			cpu.Execute(bus, 0xE3A0C1FF); // Rotate 0xFF right by two bits.
			Assert::AreEqual(0xC000003Fu, cpu.Registers[12]);
			Assert::AreEqual(8u, cpu.ProgramCounter);
		}

		TEST_METHOD(Execute_MoveImmediateWritesSpecialRegisters)
		{
			Bus bus;
			Cpu cpu;
			cpu.Execute(bus, 0xE3A0D403);
			cpu.Execute(bus, 0xE3A0E080);
			Assert::AreEqual(0x03000000u, cpu.StackPointer);
			Assert::AreEqual(0x80u, cpu.LinkRegister);
			cpu.Execute(bus, 0xE3A0F043);
			Assert::AreEqual(0x40u, cpu.ProgramCounter);
		}

		TEST_METHOD(Execute_MoveImmediateDoesNotMatchOtherForms)
		{
			Bus bus;
			Cpu cpu;
			cpu.Registers[0] = 4;
			cpu.Execute(bus, 0xE3800B01); // ORR immediate
			cpu.Execute(bus, 0xE3B00001); // MOVS
			cpu.Execute(bus, 0x13A00001); // MOVNE
			cpu.Execute(bus, 0xE1A00001); // MOV register
			Assert::AreEqual(4u, cpu.Registers[0]);
			Assert::AreEqual(16u, cpu.ProgramCounter);
		}

		TEST_METHOD(Execute_PushStoresSelectedRegistersInOrderAndWritesBackSP)
		{
			Bus bus;
			Cpu cpu;
			cpu.ProgramCounter = RomBase;
			cpu.StackPointer = 0x03008000;
			cpu.Registers[0] = 0x12345678;
			cpu.Registers[1] = 0xABCDEF01;
			cpu.Registers[12] = 0xDEADBEEF;
			cpu.LinkRegister = 0x080000C4;

			cpu.Execute(bus, 0xE92D4003); // PUSH {r0, r1, lr}
			Assert::AreEqual(0x03007FF4u, cpu.StackPointer);
			Assert::AreEqual(0x12345678u, bus.ReadWord(cpu.StackPointer).value());
			Assert::AreEqual(0xABCDEF01u, bus.ReadWord(cpu.StackPointer + 4).value());
			Assert::AreEqual(0x080000C4u, bus.ReadWord(cpu.StackPointer + 8).value());
			Assert::AreEqual(0x080000C4u, cpu.LinkRegister);

			cpu.Execute(bus, 0xE92D1002); // PUSH {r1, r12}
			Assert::AreEqual(0x03007FECu, cpu.StackPointer);
			Assert::AreEqual(0xABCDEF01u, bus.ReadWord(cpu.StackPointer).value());
			Assert::AreEqual(0xDEADBEEFu, bus.ReadWord(cpu.StackPointer + 4).value());
			Assert::AreEqual(RomBase + 8, cpu.ProgramCounter);
		}

		TEST_METHOD(Bus_WritesOnlyCompleteWordsInInternalRam)
		{
			Bus bus;
			bus.LoadRom(std::vector<uint8_t>(CartridgeHeaderEnd, 0xAB));
			bus.WriteWord(RomBase, 0);
			Assert::AreEqual(0xABABABABu, bus.ReadWord(RomBase).value());
			bus.WriteWord(0x03000000, 0x11223344);
			Assert::AreEqual(0x00112233u, bus.ReadWord(0x03000001).value());
			bus.WriteWord(0x03007FFD, 0xFFFFFFFF);
			Assert::AreEqual(0u, bus.ReadWord(0x03007FFC).value());
			Assert::IsFalse(bus.ReadWord(0x03007FFD).has_value());
			Assert::IsFalse(bus.ReadWord(0x02FFFFFF).has_value());
		}

		TEST_METHOD(Execute_OtherBlockTransfersDoNotPush)
		{
			Bus bus;
			Cpu cpu;
			cpu.StackPointer = 0x03007F00;
			cpu.Registers[0] = 0xFF;
			cpu.Execute(bus, 0x192D0001); // Conditional
			cpu.Execute(bus, 0xE92C0001); // Different base register
			cpu.Execute(bus, 0xE90D0001); // No writeback
			Assert::AreEqual(0x03007F00u, cpu.StackPointer);
			Assert::AreEqual(0u, bus.ReadWord(0x03007EFC).value());
			Assert::AreEqual(12u, cpu.ProgramCounter);
		}

		TEST_METHOD(Execute_BackwardBranchWithLinkReplacesLRAndPlainBranchPreservesIt)
		{
			Bus bus;
			Cpu cpu;
			cpu.ProgramCounter = RomBase + 8;
			cpu.LinkRegister = 0x12345678;

			cpu.Execute(bus, 0xEBFFFFFC);
			Assert::AreEqual(RomBase, cpu.ProgramCounter);
			Assert::AreEqual(RomBase + 12, cpu.LinkRegister);

			cpu.Execute(bus, 0xEA000000);
			Assert::AreEqual(RomBase + 8, cpu.ProgramCounter);
			Assert::AreEqual(RomBase + 12, cpu.LinkRegister);
		}

		TEST_METHOD(Tick_BranchesRelativeToCurrentInstructionInBothDirections)
		{
			GbaEmulator emulator;
			std::vector<uint8_t> rom(CartridgeHeaderEnd);
			rom[3] = 0xEA;  // B +0 at offset 0 targets offset 8.
			rom[8] = 0xFC;
			rom[9] = 0xFF;
			rom[10] = 0xFF;
			rom[11] = 0xEA; // B -4 words at offset 8 targets offset 0.
			Assert::IsTrue(emulator.LoadRom(rom));

			emulator.Tick();
			Assert::AreEqual(RomBase + 8, emulator.GetPC());
			emulator.Tick();
			Assert::AreEqual(RomBase, emulator.GetPC());
			Assert::IsTrue(emulator.IsRunning());
		}

		TEST_METHOD(Tick_BranchOutsideRomStopsFurtherFetches)
		{
			GbaEmulator emulator;
			std::vector<uint8_t> rom(CartridgeHeaderEnd);
			rom[0] = 0x2F;
			rom[3] = 0xEA;
			Assert::IsTrue(emulator.LoadRom(rom));

			emulator.Tick();
			Assert::AreEqual(RomBase + 0xC4, emulator.GetPC());
			Assert::IsFalse(emulator.IsRunning());
			Assert::IsFalse(emulator.Tick().has_value());
		}

		TEST_METHOD(Execute_ConditionalBranchDoesNotRunAsUnconditional)
		{
			Bus bus;
			Cpu cpu;
			cpu.ProgramCounter = RomBase;
			cpu.Execute(bus, 0x1A00002E);
			Assert::AreEqual(RomBase + 4, cpu.ProgramCounter);
			cpu.Execute(bus, 0x1B00002E);
			Assert::AreEqual(RomBase + 8, cpu.ProgramCounter);
			Assert::AreEqual(0u, cpu.LinkRegister);
		}

		TEST_METHOD(Tick_StopsBeforeIncompleteWordAndRestarts)
		{
			GbaEmulator emulator;
			Assert::IsFalse(emulator.Tick().has_value());
			Assert::IsTrue(emulator.LoadRom(std::vector<uint8_t>(CartridgeHeaderEnd + 3)));
			Assert::IsFalse(emulator.ReadWord(RomBase - 1).has_value());
			for (size_t i = 0; i < CartridgeHeaderEnd / 4; ++i)
			{
				Assert::IsTrue(emulator.IsRunning());
				Assert::AreEqual(0u, emulator.Tick().value());
			}

			Assert::IsFalse(emulator.IsRunning());
			Assert::IsFalse(emulator.Tick().has_value());
			Assert::AreEqual(0x080000C0u, emulator.GetPC());
			emulator.Restart();
			Assert::IsTrue(emulator.IsRunning());
			Assert::AreEqual(RomBase, emulator.GetPC());
		}

		TEST_METHOD(LoadRom_OnlyReplacesMemoryAndResetsPCOnSuccess)
		{
			GbaEmulator emulator;
			Assert::IsTrue(emulator.LoadRom(std::vector<uint8_t>(CartridgeHeaderEnd, 0xAB)));
			emulator.Tick();
			Assert::IsFalse(emulator.LoadRom(std::vector<uint8_t>(CartridgeHeaderEnd - 1)));
			Assert::AreEqual(RomBase + 4, emulator.GetPC());
			Assert::AreEqual(0xABABABABu, emulator.Tick().value());

			Assert::IsTrue(emulator.LoadRom(std::vector<uint8_t>(CartridgeHeaderEnd, 0xCD)));
			Assert::AreEqual(RomBase, emulator.GetPC());
			Assert::AreEqual(0xCDCDCDCDu, emulator.Tick().value());
		}
	};
}
