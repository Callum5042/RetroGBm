// End-to-end saves in both production cores. All ROM and save bytes are synthetic.
#include <RetroGBm/CgbEmulator.h>
#include <RetroGBm/IDisplayOutput.h>
#include <RetroGBm/INetworkOutput.h>
#include <GbaCore/GbaEmulator.h>
#include "../../Shared/AtomicSave.h"
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <memory>
#include <stdexcept>
#ifdef __linux__
#include <sys/resource.h>
#include <csignal>
#endif
namespace fs = std::filesystem;
using Bytes = std::vector<uint8_t>;
void require(bool condition, const char* why) { if (!condition) throw std::runtime_error(why); }
Bytes disk(const fs::path& p) { std::ifstream in(p, std::ios::binary);require(bool(in),"open fixture");return {std::istreambuf_iterator<char>(in),{}}; }
void put(const fs::path& p, const Bytes& b) {std::ofstream out(p, std::ios::binary);out.write(reinterpret_cast<const char*>(b.data()), b.size());require(bool(out),"write fixture");}
template<class F> bool fails(F f) { try {f();return false;}catch(const std::exception&){return true;} }
struct Outputs : IDisplayOutput, ISoundOutput, INetworkOutput {
 void Draw(void*,int,int) override {} void Play(int,int) override {} void Start() override {} void Stop() override {} void SendData(uint8_t) override {}
};
int main(int argc, char** argv) try {
 require(argc==2,"temporary directory required");const fs::path dir=argv[1];
 const auto target=dir/"checked";put(target,{1,2,3});
 require(fails([&]{RetroSave::WriteAtomically(target,[](std::ostream& f){f<<"partial";throw std::runtime_error("test");});}),"thrown serializer not reported");
 require(disk(target)==Bytes({1,2,3}),"thrown serializer replaced last good file");
 require(fails([&]{RetroSave::WriteAtomically(target,[](std::ostream& f){f<<"partial";f.setstate(std::ios::badbit);});}),"bad stream not reported");
 require(disk(target)==Bytes({1,2,3}),"bad stream replaced last good file");
 const auto full=dir/"directory.state";fs::create_directory(full);put(full/"keep",{42});
 require(fails([&]{RetroSave::WriteAtomically(full,[](std::ostream& f){f<<"partial";});}),"rename failure not reported");
 require(disk(full/"keep")==Bytes{42},"rename error modified destination");
 RetroSave::WriteAtomically(target,[](std::ostream& f){f<<"ok";});require(disk(target)==Bytes({'o','k'}),"checked replacement");
 Outputs out;auto gb=std::make_unique<CgbEmulator>(&out,&out,&out);
 for(const uint8_t mapper:{0x09,0x03}) {
  Bytes rom(32768);rom[0x143]=0x80;rom[0x147]=mapper;rom[0x149]=2;
  Bytes battery(8193);for(size_t i=1;i<battery.size();++i)battery[i]=uint8_t(i*31);
  const auto path=dir/(std::to_string(mapper)+".save");put(path,battery);gb->SetBatteryPath(path.string());require(gb->LoadRom(rom),"load GB fixture");
  if(mapper==3)gb->WriteBus(0,0x0A);
  require(gb->ReadBus(0xA000)==battery[1] && gb->ReadBus(0xBFFF)==battery.back(),"GB battery boundary bytes");
  gb->WriteBus(0xA123,0x52);if(mapper==3)gb->WriteBus(0,0);
  battery[1+0x123]=0x52;require(disk(path)==battery,"one changed byte among 8193, including discard");
  require(gb->LoadRom(rom),"reload GB fixture");if(mapper==3)gb->WriteBus(0,0x0A);require(gb->ReadBus(0xA123)==0x52,"reloaded battery");
 }
 // A historic prefix-only 0x09 has no RAM bytes to recover. Do not discard other short saves.
 {
  auto probe=std::make_unique<CgbEmulator>(&out,&out,&out); Bytes rom(32768);rom[0x147]=9;rom[0x149]=2;
  const auto path=dir/"older.save";probe->SetBatteryPath(path.string());put(path,{0});require(probe->LoadRom(rom),"prefix-only compatibility");
  require(probe->ReadBus(0xA000)==0 && disk(path)==Bytes{0},"no write on prefix-only open");
  put(path,{0,34,56});require(fails([&]{probe->LoadRom(rom);})&&disk(path)==Bytes({0,34,56}),"partial GB save not overwritten");
 }
 // MBC3 battery files retain the historic RTC trailer (32- and 64-bit epochs).
 for (const unsigned epochBytes : {4U, 8U}) {
  auto rtc=std::make_unique<CgbEmulator>(&out,&out,&out); Bytes rom(32768);rom[0x147]=0x10;rom[0x149]=2;
  const size_t header=8193; Bytes battery(header+4+5+8+epochBytes,0);battery[1]=44;
  battery[header]=5; battery[header+4+4]=0x40; // clock halted, seconds should stay put
  battery[header+4+5]=37; battery[header+4]=37;
  const auto path=dir/(std::to_string(epochBytes)+"rtc.save");put(path,battery);rtc->SetBatteryPath(path.string());require(rtc->LoadRom(rom),"legacy RTC load");
  rtc->WriteBus(0,0x0A);require(rtc->ReadBus(0xA000)==44,"RTC cart RAM");rtc->WriteBus(0x4000,8);require(rtc->ReadBus(0xA000)==37,"RTC seconds survived");
  rtc->WriteBus(0,0);const auto upgraded=disk(path);require(upgraded.size()==8193+25 && upgraded[1]==44 && upgraded[header+4]==37,"RTC trailer retained");
 }
 const auto gs=dir/"Quick Save 1.state";gb->WriteBus(0xC010,0x17);gb->SaveState(gs.string());gb->WriteBus(0xC010,0x29);gb->SaveState(gs.string());
 gb->WriteBus(0xC010,0);gb->LoadState(gs.string());require(gb->ReadBus(0xC010)==0x29,"GB state replacement/reload");
 auto gba=std::make_unique<Gba::GbaEmulator>(); Bytes cart(4096);
 const std::string flash="FLASH1M_V103";std::copy(flash.begin(),flash.end(),cart.begin()+0x100);require(gba->LoadRom(cart),"load GBA fixture");
 Bytes ram(131072);for(size_t i=0;i<ram.size();++i)ram[i]=uint8_t(i*5);gba->LoadSaveData(ram);
 const auto gp=dir/"Example.gba.sav", gstate=dir/"Quick Save 2.state";require(gba->WriteSaveFile(gp) && disk(gp)==ram,"GBA raw 128KiB flash save");
 ram[127000]^=0xFF;gba->LoadSaveData(ram);require(gba->WriteSaveFile(gp)&&disk(gp)==ram,"replace GBA battery");require(gba->LoadSaveFile(gp),"reload raw GBA save");
 require(gba->SaveStateFile(gstate)&&gba->SaveStateFile(gstate),"GBA state replacement");gba->LoadStateFile(gstate);
 require(!gba->WriteSaveFile(dir/"absent"/"battery.sav")&&!gba->SaveStateFile(dir/"absent"/"slot.state"),"GBA missing directory returns false");
 require(fails([&]{gb->SaveState((dir/"absent"/"slot.state").string());}),"GB missing parent throws");
#ifdef __linux__
 const auto lastGB=disk(gs),lastGBA=disk(gstate),lastBattery=disk(gp),lastGbBattery=disk(dir/"3.save");
 struct rlimit old{},limited{};require(getrlimit(RLIMIT_FSIZE,&old)==0,"get file-size limit");limited=old;limited.rlim_cur=32;
 auto signalHandler=std::signal(SIGXFSZ,SIG_IGN);require(setrlimit(RLIMIT_FSIZE,&limited)==0,"set file-size limit");
 const bool failGB=fails([&]{gb->SaveState(gs.string());}),failGBA=!gba->SaveStateFile(gstate),failBattery=!gba->WriteSaveFile(gp);
 const bool failGbBattery=fails([&]{gb->WriteBus(0,0x0A);gb->WriteBus(0xA100,22);gb->WriteBus(0,0);});
 require(setrlimit(RLIMIT_FSIZE,&old)==0,"restore file-size limit");std::signal(SIGXFSZ,signalHandler);
 require(failGB&&failGBA&&failBattery&&failGbBattery,"all four serializers report genuine OS short write");
 require(disk(gs)==lastGB&&disk(gstate)==lastGBA&&disk(gp)==lastBattery&&disk(dir/"3.save")==lastGbBattery,"all old files survive OS write failure byte for byte");
 std::cout<<"PASS: real OS partial-write failure preserved previous GB/GBA states and batteries.\n";
#endif
 for(auto& item:fs::directory_iterator(dir))require(item.path().filename().string().rfind(".retrogbm-tmp-",0)!=0,"abandoned partial temp");
 std::cout<<"PASS: 0x09/MBC1 batteries (8193 bytes), MBC3 legacy 32/64-bit RTC, GBA flash (131072 bytes), GB/GBA manual slot overwrite/reload, stream and rename failures.\n";
} catch(const std::exception& error) {std::cerr<<"FAIL: "<<error.what()<<'\n';return 1;}
