// Exercises both production save backends with synthetic ROMs. Linux RLIMIT_FSIZE
// forces a real partial write, rather than simulating failure in the serializer.
#include <RetroGBm/CgbEmulator.h>
#include <RetroGBm/IDisplayOutput.h>
#include <RetroGBm/INetworkOutput.h>
#include <GbaCore/GbaEmulator.h>
#include <sys/resource.h>
#include <algorithm>
#include <csignal>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <memory>
#include <stdexcept>
#include <vector>

namespace fs = std::filesystem;
using Bytes = std::vector<uint8_t>;

static void Check(bool ok, const char* description)
{
	if (!ok) throw std::runtime_error(description);
}

static Bytes Read(const fs::path& path)
{
	std::ifstream file(path, std::ios::binary);
	Check(file.is_open(), "Failed to read fixture");
	return {std::istreambuf_iterator<char>(file), {}};
}

static void Put(const fs::path& path, const Bytes& bytes)
{
	std::ofstream file(path, std::ios::binary);
	file.exceptions(std::ios::badbit | std::ios::failbit);
	file.write(reinterpret_cast<const char*>(bytes.data()), bytes.size());
	file.close();
}

struct Outputs : IDisplayOutput, ISoundOutput, INetworkOutput
{
	void Draw(void*, int, int) override {}
	void Play(int, int) override {}
	void Start() override {}
	void Stop() override {}
	void SendData(uint8_t) override {}
};

static Bytes GameBoyRom(uint8_t mapper)
{
	Bytes rom(32768);
	rom[0x143] = 0x80;
	rom[0x147] = mapper;
	rom[0x149] = 2; // 8 KiB cartridge RAM
	return rom;
}

static void TestBattery(CgbEmulator& gb, uint8_t mapper, const fs::path& path)
{
	auto rom = GameBoyRom(mapper);
	Bytes battery(8193); // Existing save format includes a one-byte prefix.
	for (size_t i = 1; i < battery.size(); ++i) battery[i] = static_cast<uint8_t>(i * 31);
	Put(path, battery);
	gb.SetBatteryPath(path.string());
	Check(gb.LoadRom(rom), "Load GB cartridge");
	if (mapper == 3) gb.WriteBus(0, 0x0A); // MBC1: enable RAM
	Check(gb.ReadBus(0xA000) == battery[1] && gb.ReadBus(0xBFFF) == battery.back(), "GB RAM restored");
	gb.WriteBus(0xA123, 0x52);
	if (mapper == 3) gb.WriteBus(0, 0); // MBC1: disable RAM and flush
	battery[1 + 0x123] = 0x52;
	Check(Read(path) == battery, "One changed byte in the complete 8193-byte battery");
}

template<class F>
static bool Failed(F operation)
{
	try { operation(); }
	catch (const std::exception&) { return true; }
	return false;
}

static void TestLegacyBatteries(CgbEmulator& gb, const fs::path& path)
{
	gb.SetBatteryPath(path.string());
	Put(path, {0});
	Check(gb.LoadRom(GameBoyRom(9)) && Read(path) == Bytes{0}, "0x09 prefix-only save accepted");
	Put(path, {0, 34, 56});
	Check(Failed([&] { gb.LoadRom(GameBoyRom(9)); }) && Read(path) == Bytes({0, 34, 56}), "Corrupt RAM preserved");

	for (int epochSize : {4, 8})
	{
		constexpr size_t rtc = 8193;
		Bytes battery(rtc + 4 + 5 + 8 + epochSize);
		battery[1] = 44;
		battery[rtc] = 5;
		battery[rtc + 4] = battery[rtc + 9] = 37; // seconds
		battery[rtc + 8] = 0x40; // clock halted
		Put(path, battery);
		Check(gb.LoadRom(GameBoyRom(0x10)), "Load legacy MBC3 battery");
		gb.WriteBus(0, 0x0A);
		Check(gb.ReadBus(0xA000) == 44, "MBC3 RAM retained");
		gb.WriteBus(0x4000, 8); // select RTC seconds
		Check(gb.ReadBus(0xA000) == 37, "MBC3 RTC retained");
		gb.WriteBus(0, 0);
		auto saved = Read(path);
		Check(saved.size() == rtc + 25 && saved[rtc + 4] == 37, "Updated RTC trailer");
	}
}

int main(int argc, char** argv) try
{
	Check(argc == 2, "Pass an empty temporary directory");
	const fs::path dir = argv[1];
	const auto gbSlot = dir / "Quick Save 1.state", gbaSlot = dir / "Quick Save 2.state";
	const auto gbRam = dir / "game.save", gbaRam = dir / "game.gba.sav";
	Outputs outputs;
	auto gb = std::make_unique<CgbEmulator>(&outputs, &outputs, &outputs);
	TestLegacyBatteries(*gb, dir / "legacy.save");
	TestBattery(*gb, 9, gbRam);
	TestBattery(*gb, 3, gbRam);
	gb->WriteBus(0xC010, 0x17);
	gb->SaveState(gbSlot.string());
	gb->WriteBus(0xC010, 0x29);
	gb->SaveState(gbSlot.string());
	gb->WriteBus(0xC010, 0);
	gb->LoadState(gbSlot.string());
	Check(gb->ReadBus(0xC010) == 0x29, "GB slot overwritten and reloaded");

	auto gba = std::make_unique<Gba::GbaEmulator>();
	Bytes rom(4096), ram(131072);
	const std::string flash = "FLASH1M_V103";
	std::copy(flash.begin(), flash.end(), rom.begin() + 0x100);
	Check(gba->LoadRom(rom), "Load GBA cartridge");
	for (size_t i = 0; i < ram.size(); ++i) ram[i] = static_cast<uint8_t>(i * 5);
	gba->LoadSaveData(ram);
	Check(gba->WriteSaveFile(gbaRam) && Read(gbaRam) == ram, "GBA 128 KiB flash saved");
	ram.back() ^= 0xff;
	gba->LoadSaveData(ram);
	Check(gba->WriteSaveFile(gbaRam) && Read(gbaRam) == ram && gba->LoadSaveFile(gbaRam), "GBA flash replaced");
	Check(gba->SaveStateFile(gbaSlot) && gba->SaveStateFile(gbaSlot), "GBA slot replaced");
	gba->LoadStateFile(gbaSlot);

	// Set a process-local 32-byte file limit after creating all four good files.
	const auto oldGb = Read(gbSlot), oldGba = Read(gbaSlot), oldRam = Read(gbRam);
	struct rlimit limit{};
	Check(getrlimit(RLIMIT_FSIZE, &limit) == 0, "Read file limit");
	limit.rlim_cur = 32;
	std::signal(SIGXFSZ, SIG_IGN);
	Check(setrlimit(RLIMIT_FSIZE, &limit) == 0, "Set file limit");
	Check(Failed([&] { gb->SaveState(gbSlot.string()); }), "GB slot must report failure");
	Check(!gba->SaveStateFile(gbaSlot) && !gba->WriteSaveFile(gbaRam), "GBA writes must report failure");
	gb->WriteBus(0, 0x0A);
	gb->WriteBus(0xA100, 22);
	Check(Failed([&] { gb->WriteBus(0, 0); }), "GB battery must report failure");
	Check(Read(gbSlot) == oldGb && Read(gbaSlot) == oldGba, "Both slots unchanged");
	Check(Read(gbRam) == oldRam && Read(gbaRam) == ram, "Both batteries unchanged");
	for (auto& entry : fs::directory_iterator(dir))
		Check(!entry.is_directory(), "Temporary save directory left behind");
	std::cout << "PASS: GB/GBA batteries and slots survive partial writes; legacy saves still load.\n";
}
catch (const std::exception& error)
{
	std::cerr << error.what() << '\n';
	return 1;
}
