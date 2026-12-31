// Compile with GbaCore/Source/Cartridge/CartridgeHeader.cpp. Input is an
// existing, licensed, native diagnostic fixture, never bundled in the app.
#include "GbaCore/Cartridge/CartridgeHeader.h"
#include <cstdio>
#include <fstream>
#include <iterator>
int main(int argc, char** argv) {
    if (argc != 2) return 1;
    std::ifstream input(argv[1], std::ios::binary);
    std::vector<uint8_t> header(std::istreambuf_iterator<char>{input}, {});
    if (header.size() < Gba::CartridgeHeaderEnd) return 2;
    header.resize(Gba::CartridgeHeaderEnd);
    if (!Gba::ReadCartridgeHeader(header)->logo_matches) return 3;
    for (unsigned i = 4; i < 0xa0; ++i) {
        for (unsigned bit = 0; bit < 8; ++bit) {
            header[i] ^= 1u << bit;
            if (Gba::ReadCartridgeHeader(header)->logo_matches) return 4;
            header[i] ^= 1u << bit;
        }
    }
    for (unsigned i : {0u, 3u, 0xa0u, 0xbfu}) header[i] ^= 0xff;
    if (!Gba::ReadCartridgeHeader(header)->logo_matches) return 5;
    header.pop_back();
    if (Gba::ReadCartridgeHeader(header).has_value()) return 6;
    std::puts("valid, 1248 one-bit mutations, field boundaries and truncation passed");
}
