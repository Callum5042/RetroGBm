#pragma once

#include "BaseCartridge.h"
#include <cstdint>
#include <vector>

class CartridgeROM : public BaseCartridge
{
public:
	CartridgeROM(CartridgeDataV2 cartridge_data) noexcept;
	virtual ~CartridgeROM() = default;

	// Inherited via BaseCartridge
	uint8_t Read(uint16_t address) override;
	void Write(uint16_t address, uint8_t value) override;

	void SaveState(std::ostream& file) override;
	void LoadState(std::istream& file, int version) override;

	// Use BaseCartridge's RAM: both guest bus access and battery I/O must see the same bytes.
};