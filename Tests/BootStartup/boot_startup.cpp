// Exercises the real CgbEmulator loader, CPU, bus, timer, PPU and APU. The cartridge program is ours.
#include <RetroGBm/Bootrom.h>
#include <RetroGBm/Cartridge/CartridgeHeader.h>
#include <RetroGBm/CgbEmulator.h>
#include <RetroGBm/Cpu.h>
#include <RetroGBm/Display.h>
#include <RetroGBm/IDisplayOutput.h>
#include <RetroGBm/INetworkOutput.h>
#include <RetroGBm/Ppu.h>

#include <algorithm>
#include <array>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string_view>

namespace fs = std::filesystem;
namespace {
void Need(bool ok, const std::string& why) { if (!ok) throw std::runtime_error(why); }
void Eq(unsigned got, unsigned expected, const char* reg) {
    if (got == expected) return;
    std::ostringstream msg; msg << reg << ": expected $" << std::hex << expected << ", got $" << got;
    throw std::runtime_error(msg.str());
}
struct Outputs : IDisplayOutput, ISoundOutput, INetworkOutput {
    unsigned long long samples = 0; int peak = 0;
    void Draw(void*, int, int) override {}
    void Play(int l, int r) override { ++samples; peak = std::max({peak, std::abs(l), std::abs(r)}); }
    void Start() override {} void Stop() override {} void SendData(uint8_t) override {}
};

unsigned long long cgb_samples = 0, dmg_samples = 0;
void Silence(const Outputs& out, unsigned long long& sum) {
    Need(out.samples > 0, "powered APU never produced a sample"); Eq(unsigned(out.peak), 0, "startup PCM peak"); sum += out.samples;
}
struct Profile {
    const char* name; uint8_t flag; uint8_t license; std::string_view title; bool zero_checksum;
    uint16_t bc, hl;
};
// Includes non-standard bit 7, both publisher encodings, a disallowed publisher and a title with an embedded NUL.
constexpr Profile Cases[] = {
    {"DMG game",          0x00, 0,    "RIG", false, 0x0000, 0x007C},
    {"dual-mode game",    0x80, 0,    "RIG", false, 0x0000, 0x000D},
    {"colour-only game",  0xC0, 0,    "RIG", true,  0x0000, 0x000D},
    {"bit-7 game",        0x81, 0,    "RIG", false, 0x0000, 0x000D},
    {"old publisher",     0x00, 1,    "C",   false, 0x4300, 0x991A},
    {"new publisher",     0x00, 0x33, "X",   false, 0x5800, 0x991A},
    {"unmatched publisher",0x00, 2,   "X",   true,  0x0000, 0x007C},
    {"raw title bytes",   0x00, 1,    std::string_view("A\0B", 3), false, 0x8300, 0x007C},
};
std::vector<uint8_t> Cart(const Profile& p, uint8_t type = 0, uint8_t ram = 0) {
    std::vector<uint8_t> bytes(32 * 1024, 0xA5);
    std::fill(bytes.begin() + 0x100, bytes.begin() + 0x150, 0); // includes intentionally blank logo field
    bytes[0x0000] = 0x37; bytes[0x0200] = 0xA1; bytes[0x01FF] = 0x59; bytes[0x08FF] = 0x6E;
    bytes[0x100] = 0xC3; bytes[0x101] = 0x50; bytes[0x102] = 0x01; // jp $0150
    std::copy(p.title.begin(), p.title.end(), bytes.begin() + 0x134);
    bytes[0x143] = p.flag; bytes[0x147] = type; bytes[0x149] = ram; bytes[0x14B] = p.license;
    if (p.license == 0x33) { bytes[0x144] = '0'; bytes[0x145] = '1'; }
    uint8_t sum = 0;
    for (unsigned i = 0x134; i <= 0x14C; ++i) sum = uint8_t(sum - bytes[i] - 1);
    bytes[0x14C] = uint8_t(sum - (p.zero_checksum ? 0 : 0xA6)); // valid header checksum of our choice
    bytes[0x14D] = p.zero_checksum ? 0 : 0xA6;
    constexpr uint8_t code[]{
        0xEA,0x00,0xC1,       // ld [$C100],a  (guest's own CPU/model identification)
        0xFA,0x00,0x00,0xEA,0x01,0xC1, // copy first byte of cart, formerly under the boot ROM
        0xFA,0x00,0x02,0xEA,0x02,0xC1, // copy a byte formerly under the CGB extended window
        0x3E,0xD6,0xEA,0x03,0xC1,       // report completion
        0x18,0xFE,                       // jr here
    };
    std::copy(std::begin(code), std::end(code), bytes.begin() + 0x150);
    uint16_t global = 0; for (const auto b : bytes) global += b;
    bytes[0x14E] = uint8_t(global >> 8); bytes[0x14F] = uint8_t(global);
    return bytes;
}
void PutFile(const fs::path& path, const std::vector<uint8_t>& bytes) {
    std::ofstream out(path, std::ios::binary); out.write(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    Need(bool(out), "cannot write synthetic cartridge");
}
void Mapping(CgbEmulator& e, const std::vector<uint8_t>& cart, bool mapped) {
    for (unsigned address = 0; address <= 0x900; ++address) {
        const bool overlay = mapped && (address < 0x100 || (address >= 0x200 && address < 0x900));
        const uint8_t expected = overlay ? RetroGBmBoot::Cgb[address] : cart[address];
        if (e.ReadBus(uint16_t(address)) != expected) {
            std::ostringstream msg; msg << "wrong source mapped at $" << std::hex << address;
            throw std::runtime_error(msg.str());
        }
    }
}
void AtEntry(CgbEmulator& e) {
    for (unsigned i = 0; i < 1000000 && e.GetCpu()->ProgramCounter != 0x100; ++i) e.Tick();
    Eq(e.GetCpu()->ProgramCounter, 0x100, "cartridge PC");
}
void Guest(CgbEmulator& e, uint8_t a) {
    // No dependence on a debugger breakpoint or marker previously left behind in WRAM by a warm reset.
    for (uint16_t ad = 0xC100; ad < 0xC104; ++ad) e.WriteBus(ad, 0);
    for (unsigned i = 0; i < 24 && e.ReadBus(0xC103) != 0xD6; ++i) e.Tick();
    Eq(e.ReadBus(0xC100), a, "guest's A"); Eq(e.ReadBus(0xC101), 0x37, "guest's $0000");
    Eq(e.ReadBus(0xC102), 0xA1, "guest's $0200"); Eq(e.ReadBus(0xC103), 0xD6, "guest completed");
    const auto div = e.ReadBus(0xFF04); e.Cycle(64); // 256 T-cycles in single speed
    Eq(e.ReadBus(0xFF04), uint8_t(div + 1), "DIV progresses");
}
void CheckEntry(CgbEmulator& e, const Profile& p, bool dmg = false) {
    const auto s = e.GetDebugState(); const bool native_colour = !dmg && (p.flag & 0x80);
    Eq(s.pc, 0x100, "PC"); Eq(s.sp, 0xFFFE, "SP");
    Eq(s.af, dmg ? (p.zero_checksum ? 0x0180 : 0x01B0) : 0x1180, "AF");
    Eq(s.bc, dmg ? 0x0013 : p.bc, "BC"); Eq(s.de, dmg ? 0x00D8 : native_colour ? 0xFF56 : 0x0008, "DE");
    Eq(s.hl, dmg ? 0x014D : p.hl, "HL"); Eq(s.colour, native_colour, "LCD colour mode");
    Eq(s.ime, false, "IME"); Eq(s.halted, false, "HALT"); Eq(s.double_speed, false, "speed");
    Eq(e.ReadBus(0xFFFF), 0, "IE"); Eq(e.ReadBus(0xFF0F), 0xE1, "IF");
    Eq(e.ReadBus(0xFF04), dmg ? 0xAB : native_colour ? 0x1E : 0x26, "DIV at first cartridge fetch");
    if (dmg) { Eq(s.ly, 0, "DMG handoff LY"); Eq(s.stat, 0x85, "DMG handoff STAT"); Eq(s.dot, 408, "DMG handoff dot"); }
    Eq(e.ReadBus(0xFF05), 0, "TIMA"); Eq(e.ReadBus(0xFF06), 0, "TMA"); Eq(e.ReadBus(0xFF07), 0xF8, "TAC");
    Eq(e.ReadBus(0xFF40), 0x91, "LCDC"); Eq(e.ReadBus(0xFF47), 0xFC, "BGP");
    for (const auto addr : {0xFF42, 0xFF43, 0xFF45, 0xFF4A, 0xFF4B}) Eq(e.ReadBus(uint16_t(addr)), 0, "LCD scroll/window/compare");
    Eq(e.ReadBus(0xFF24), 0x77, "NR50"); Eq(e.ReadBus(0xFF25), 0xF3, "NR51"); Eq(e.ReadBus(0xFF26), 0xF1, "silent active CH1");
    Eq(e.ReadBus(0xFF00), !dmg && !native_colour ? 0xFF : 0xCF, "JOYP select lines");
    Eq(e.ReadBus(0xFF76), dmg ? 0xFF : 0x00, "PCM12"); Eq(e.ReadBus(0xFF77), dmg ? 0xFF : 0x00, "PCM34");
    Need(std::ranges::all_of(e.GetPpu()->GetVideoRam(), [](auto b) { return b == 0; }), "VRAM not blank");
    Need(std::ranges::all_of(e.GetPpu()->GetOam(), [](auto b) { return b == 0; }), "OAM not blank");
    Eq(e.ReadBus(0xFF4F), dmg ? 0xFF : 0xFE, "VBK");
    if (!dmg) {
        Eq(e.ReadBus(0xFF01), 0, "SB"); Eq(e.ReadBus(0xFF02), native_colour ? 0x7F : 0x7E, "SC");
        Eq(e.ReadBus(0xFF4D), native_colour ? 0x7E : 0xFF, "KEY1");
        Eq(e.ReadBus(0xFF70), native_colour ? 0xF8 : 0xFF, "SVBK reset selector"); Eq(s.work_ram_bank, 1, "effective WRAM bank");
        e.WriteBus(0xFF4C, native_colour ? 4 : 0); // opposite mode, after the one-way lock
        Eq(e.GetDisplay()->IsColour(), native_colour, "KEY0 locked");
        for (uint16_t i = 0; i < 16; ++i) Eq(e.ReadBus(0xFF30 + i), (i & 1) ? 0xFF : 0, "CGB wave RAM");
    }
    if (native_colour) {
        for (uint8_t i = 0; i < 8; ++i) for (uint8_t j = 0; j < 4; ++j)
            Eq(e.GetDisplay()->GetColourFromBackgroundPalette(i, j), 0xFFFFFFFFu, "white CGB background palette");
    } else if (!dmg) {
        Eq(e.ReadBus(0xFF68), 0xC8, "CGB BG palette index retained in compatibility mode");
        Eq(e.ReadBus(0xFF6A), 0xD0, "CGB OBJ palette index retained");
        Eq(e.ReadBus(0xFF69), 0xFF, "CGB palette data remains locked");
        const auto bgp = e.ReadBus(0xFF47); e.WriteBus(0xFF47, 0xE4);
        std::set<uint32_t> shades;
        for (uint8_t i = 0; i < 4; ++i) shades.insert(e.GetDisplay()->GetColourFromBackgroundPalette(0, i));
        Eq(unsigned(shades.size()), 4, "legible DMG background shades"); e.WriteBus(0xFF47, bgp);
        if (p.license == 0) for (uint8_t palette = 0; palette < 2; ++palette) {
            const uint16_t addr = 0xFF48 + palette; const auto reg = e.ReadBus(addr); e.WriteBus(addr, 0xE4);
            shades.clear(); for (uint8_t i = 0; i < 4; ++i) shades.insert(e.GetDisplay()->GetColourFromObjectPalette(palette, i));
            Need(shades.size() >= 2, "DMG object palette is all one colour"); e.WriteBus(addr, reg);
        }
    }
}
void CgbCase(const fs::path& dir, const Profile& p, bool boot) {
    Outputs out; CgbEmulator e(&out, &out, &out);
    e.SetFramePacingEnabled(false); e.SetRewindEnabled(false); e.SetBootRom(boot);
    const auto cart = Cart(p); Need(CartridgeLoadError(cart).empty(), "desktop/Android file gate rejected logo-free cart");
    const auto path = dir / "entry-probe.gb";
    if (boot) { PutFile(path, cart); Need(e.LoadRom(path.string()), "file loader"); }
    else Need(e.LoadRom(cart), "in-memory loader");
    for (int run = 0; run < 2; ++run) {
        const bool running_boot = run ? !boot : boot; out.samples = 0; out.peak = 0;
        Eq(e.GetCpu()->ProgramCounter, running_boot ? 0 : 0x100, "power/reset PC");
        Mapping(e, cart, running_boot);
        // A menu setting affects the next reset, never the running machine.
        e.SetBootRom(!running_boot); Mapping(e, cart, running_boot);
        if (running_boot) {
            for (const uint8_t value : {0x00, 0x02}) { e.WriteBus(0xFF50, value); Mapping(e, cart, true); }
            // Pre-dirty both physical VRAM banks/OAM while the LCD is off. A handoff can't
            // pass merely because the backing arrays were originally allocated full of zeroes.
            for (uint8_t bank : {0, 1}) {
                e.WriteBus(0xFF4F, bank); e.WriteBus(0x8000, 0xAA); e.WriteBus(0x8A75, 0xAB); e.WriteBus(0x9FFF, 0xAC);
            }
            e.WriteBus(0xFF4F, 0); e.WriteBus(0xFE00, 0x80); e.WriteBus(0xFE9F, 0x81);
            // Colour hardware can load palettes before switching into DMG compatibility mode.
            e.WriteBus(0xFF68, 0x13); e.WriteBus(0xFF69, 0x40); Eq(e.ReadBus(0xFF69), 0x40, "pre-lock CGB palette port");
            e.WriteBus(0xFF69, 0xFF); e.WriteBus(0xFF68, 0); // restore reset values before starting firmware
        }
        AtEntry(e); Mapping(e, cart, false); e.WriteBus(0xFF50, 0); Mapping(e, cart, false);
        CheckEntry(e, p); if (running_boot) Silence(out, cgb_samples); Guest(e, 0x11);
        if (run == 0) {
            e.WriteBus(0xFF40, 0); e.WriteBus(0x8000, 0x6D); e.WriteBus(0xFE00, 0x3A); e.WriteBus(0xFF43, 0xAC);
            e.WriteBus(0xFFFF, 0x1F); e.WriteBus(0xFF0F, 0x1F); e.WriteBus(0xFF05, 0x7C); e.WriteBus(0xFF06, 0x5E);
            e.GetCpu()->EnableMasterInterrupts(); e.Restart();
        }
    }
}
// Exercise a physical DMG, not a CGB with a substitute ROM overlay.
class DirtyDmg : public CgbEmulator {
public:
    DirtyDmg(Outputs& out) : CgbEmulator(&out, &out, &out, GbHardwareModel::Dmg) {}
    void DirtyRegistersAndMemory() {
        // Do not give the authored code pre-filled correct register values or a pre-cleared video bank.
        for (auto reg : {RegisterType16::REG_AF, RegisterType16::REG_BC, RegisterType16::REG_DE, RegisterType16::REG_HL, RegisterType16::REG_SP})
            GetCpu()->SetRegister(reg, 0x6464);
        WriteBus(0xFF40, 0); WriteBus(0x8000, 0x35); WriteBus(0xFE00, 0x34);
        WriteBus(0xFFFF, 0x1F); WriteBus(0xFF0F, 0x1F); WriteBus(0xFF26, 0); WriteBus(0xFF47, 0xE4);
        WriteBus(0xFF05, 0x99); WriteBus(0xFF06, 0x77); WriteBus(0xFF43, 0x12);
    }
};
void DmgCase(const Profile& p) {
    Outputs out; DirtyDmg e(out); e.SetBootRom(true); e.SetFramePacingEnabled(false); e.SetRewindEnabled(false);
    const auto rom = Cart(p); Need(e.LoadRom(rom), "DMG image test cart"); e.DirtyRegistersAndMemory();
    Eq(e.ReadBus(0x200), rom[0x200], "DMG has no extended boot window");
    AtEntry(e); Eq(e.ReadBus(0), rom[0], "physical DMG boot overlay disabled"); CheckEntry(e, p, true); Silence(out, dmg_samples); Guest(e, 1);
    e.SetBootRom(false); e.Restart(); CheckEntry(e, p, true); Guest(e, 1);
}
void CheckDigitalAudioPorts() {
    // The CGB PCM taps must follow an active channel before master volume and panning, not read constant zero.
    Outputs out; CgbEmulator e(&out, &out, &out); e.SetBootRom(false); e.SetFramePacingEnabled(false); e.SetRewindEnabled(false);
    Need(e.LoadRom(Cart(Cases[1])), "audio probe load");
    e.WriteBus(0xFF25, 0); e.WriteBus(0xFF24, 0); // mute both outputs
    e.WriteBus(0xFF16, 0x80); e.WriteBus(0xFF17, 0xB0); e.WriteBus(0xFF18, 0xFF); e.WriteBus(0xFF19, 0x87);
    bool high = false, low = false;
    for (int i = 0; i < 32; ++i) {
        e.Cycle(1); const auto sample = e.ReadBus(0xFF76);
        high |= sample == 0xB0; low |= sample == 0;
    }
    Need(high && low, "PCM12 did not expose the square-wave phase in its high nibble");
    Eq(out.peak, 0, "unrouted digital samples must not reach speakers");
    e.WriteBus(0xFF26, 0); Eq(e.ReadBus(0xFF76), 0, "powered-down PCM12");
}
void SaveRoundTrip(const fs::path& dir) {
    const auto cart = Cart(Cases[0]); const auto file = (dir / "probe.state").string();
    Outputs out; CgbEmulator e(&out, &out, &out); e.SetFramePacingEnabled(false); e.SetRewindEnabled(false);
    e.SetBootRom(true); Need(e.LoadRom(cart), "state test load"); e.Tick();
    auto pc = e.GetCpu()->ProgramCounter; e.SaveState(file); AtEntry(e); Guest(e, 0x11);
    e.SetBootRom(false); Need(e.LoadRom(cart), "state fresh fast boot"); e.LoadState(file);
    Eq(e.GetCpu()->ProgramCounter, pc, "restored mid-boot PC"); Mapping(e, cart, true); AtEntry(e); CheckEntry(e, Cases[0]); Guest(e, 0x11);
    // The compatibility bit also needs to survive a save *after* KEY0 and *before* FF50.
    e.SetBootRom(true); Need(e.LoadRom(cart), "compatibility transition load");
    for (unsigned i = 0; i < 1000000 && e.GetDisplay()->IsColour(); ++i) e.Tick();
    Need(!e.GetDisplay()->IsColour() && e.GetCpu()->ProgramCounter != 0x100, "missed KEY0 transition");
    Mapping(e, cart, true); pc = e.GetCpu()->ProgramCounter; e.SaveState(file);
    Need(e.LoadRom(cart), "fresh native-stage load"); e.LoadState(file);
    Eq(e.GetCpu()->ProgramCounter, pc, "restored compatibility transition PC"); Eq(e.GetDisplay()->IsColour(), false, "restored KEY0");
    Mapping(e, cart, true); AtEntry(e); CheckEntry(e, Cases[0]); Guest(e, 0x11);
    e.WriteBus(0xC5A6, 0x99); pc = e.GetCpu()->ProgramCounter; e.SaveState(file);
    e.SetBootRom(true); Need(e.LoadRom(cart), "state fresh mapped boot"); Mapping(e, cart, true); e.LoadState(file);
    Mapping(e, cart, false); Eq(e.GetCpu()->ProgramCounter, pc, "restored gameplay PC"); Eq(e.ReadBus(0xC5A6), 0x99, "restored WRAM");
}
void BatteryAndRewind(const fs::path& dir, uint8_t type) {
    const auto file = dir / ("fixture-" + std::to_string(type) + ".save"); std::vector<uint8_t> battery(8193, 0xAC); battery[0] = 0;
    PutFile(file, battery); const auto cart = Cart(Cases[1], type, 2); // 8 KiB RAM + battery
    Need(CartridgeLoadError(cart).empty(), "front end rejected synthetic battery cart");
    Outputs out; CgbEmulator e(&out, &out, &out); e.SetBatteryPath(file.string()); e.SetFramePacingEnabled(false);
    e.SetBootRom(true); Need(e.LoadRom(cart), "battery cartridge"); e.SetRewindEnabled(true); AtEntry(e);
    Need(e.GetRewindStateCount() > 0, "expected a rewind snapshot with the LCD off during this bootstrap");
    e.SetBootRom(false); e.SetRewinding(true); e.Tick(); e.SetRewinding(false); Mapping(e, cart, true);
    AtEntry(e); Guest(e, 0x11); e.Restart(); Eq(e.GetCpu()->ProgramCounter, 0x100, "fast restart after rewind");
    if (type == 3) e.WriteBus(0, 0x0A); // enable MBC1 RAM
    Eq(e.ReadBus(0xA000), 0xAC, "battery RAM first byte"); Eq(e.ReadBus(0xBFFF), 0xAC, "battery RAM last byte");
    auto disk = [&] { std::ifstream in(file, std::ios::binary); return std::vector<uint8_t>(std::istreambuf_iterator<char>(in), {}); };
    Need(disk() == battery, "loading/booting/restarting modified the battery file");
    e.WriteBus(0xA123, 0x52); if (type == 3) e.WriteBus(0, 0); // normal guest write/flush
    battery[1 + 0x123] = 0x52; Need(disk() == battery, "saving app data truncated or modified unrelated battery bytes");
    Need(e.LoadRom(cart), "reload persisted battery"); if (type == 3) e.WriteBus(0, 0x0A);
    Eq(e.ReadBus(0xA123), 0x52, "persisted guest write");
}
int Mooneye(const char* rom, bool skip, bool dmg) {
    Outputs out; CgbEmulator e(&out, &out, &out, dmg ? GbHardwareModel::Dmg : GbHardwareModel::Cgb);
    e.SetFramePacingEnabled(false); e.SetRewindEnabled(false); e.SetBootRom(!skip);
    Need(e.LoadRom(rom), "cannot load diagnostic");
    // https://github.com/Gekkio/mooneye-test-suite#passfail-reporting (use its register protocol, not screen contents).
    for (unsigned i = 0; i < 4000000; ++i) {
        const auto* cpu = e.GetCpu();
        if (cpu->ProgramCounter >= 0x100 && e.ReadBus(cpu->ProgramCounter) == 0x40) {
            const auto bc = cpu->GetRegister(RegisterType16::REG_BC), de = cpu->GetRegister(RegisterType16::REG_DE), hl = cpu->GetRegister(RegisterType16::REG_HL);
            if (bc == 0x0305 && de == 0x080D && hl == 0x1522) { std::cout << "PASS Mooneye " << rom << '\n'; return 0; }
            if (bc == 0x4242 && de == bc && hl == bc) { std::cerr << "FAIL Mooneye " << rom;
                if (std::string_view(rom).find("boot_hwio") != std::string_view::npos)
                    std::cerr << std::hex << " address=$" << unsigned(e.ReadBus(0xFF80) | (e.ReadBus(0xFF81) << 8))
                              << " expected=$" << unsigned(e.ReadBus(0xFF82)) << " actual=$" << unsigned(e.ReadBus(0xFF83));
                std::cerr << '\n'; return 1; }
        }
        e.Tick();
    }
    std::cerr << "TIMEOUT Mooneye " << rom << '\n'; return 2;
}
}
int main(int argc, char** argv) try {
    if (argc == 4 && std::string_view(argv[1]) == "--mooneye") {
        const std::string_view mode(argv[2]); Need(mode == "boot" || mode == "skip" || mode == "dmg", "invalid diagnostic mode");
        return Mooneye(argv[3], mode == "skip", mode == "dmg");
    }
    Need(argc == 2 && fs::is_directory(argv[1]), "usage: boot_startup <empty scratch directory> | --mooneye <boot|skip|dmg> <path>");
    const auto dir = fs::path(argv[1]) / "startup-fixtures";
    Need(fs::create_directory(dir), "refusing to overwrite a previous fixture directory");
    for (const auto& p : Cases) for (const bool boot : {false, true}) {
        try { CgbCase(dir, p, boot); } catch (const std::exception& ex) { throw std::runtime_error(std::string(p.name) + (boot ? " boot/restart-to-skip: " : " skip/restart-to-boot: ") + ex.what()); }
    }
    for (const auto i : {0, 6}) DmgCase(Cases[i]);
    CheckDigitalAudioPorts(); SaveRoundTrip(dir);
    BatteryAndRewind(dir, 0x03); // MBC1
    std::cout << "Silent startup PCM: CGB=" << cgb_samples << " samples, standalone DMG=" << dmg_samples << " samples, peak=0.\n";
    std::cout << "PASS: 32 real-core CGB cartridge handoffs (8 headers, cold/soft reset, startup on/off); "
                 "4 physical-DMG hardware handoffs (two executed, two skipped); mapped/KEY0/gameplay save states, boot rewind and battery preservation.\n";
    return 0;
} catch (const std::exception& ex) { std::cerr << "FAIL: " << ex.what() << '\n'; return 1; }
