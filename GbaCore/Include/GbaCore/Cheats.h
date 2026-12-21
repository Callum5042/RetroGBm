#pragma once

#include <array>
#include <cstdint>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

// GameShark and Action Replay codes for the GBA. A code is a line of two
// 32-bit words, written as 16 hex digits ("1A2B3C4D 5E6F7A8B"). There are two
// command sets, each usually encrypted with TEA:
// - GameShark v1/v2, also sold as Action Replay v1/v2.
// - Action Replay v3, also sold as GameShark SP. It has the same encryption
//   with other keys, and more commands.
// The two look the same, so each cheat's format is worked out from its codes.
// A DEADFACE code changes the keys for the codes after it, including the codes
// of the cheats after it.
namespace Gba
{
	enum class CheatFormat
	{
		GameShark,    // GameShark v1/v2 and Action Replay v1/v2
		ActionReplay, // Action Replay v3 and GameShark SP
	};

	// The TEA keys for each format.
	struct CheatSeeds
	{
		static constexpr std::array<uint32_t, 4> GameSharkDefault = { 0x09F4FBBD, 0x9681884A, 0x352027E9, 0xF3DEE5A7 };
		static constexpr std::array<uint32_t, 4> ActionReplayDefault = { 0x7AA9648F, 0x7FAE6994, 0xC0EFAAD5, 0x42712C57 };

		std::array<uint32_t, 4> gameShark = GameSharkDefault;
		std::array<uint32_t, 4> actionReplay = ActionReplayDefault;

		bool operator==(const CheatSeeds&) const = default;
	};

	// TEA, as the cheat devices use it, with the first word as v0.
	void EncryptCheatCode(uint32_t& op1, uint32_t& op2, const std::array<uint32_t, 4>& seeds);
	void DecryptCheatCode(uint32_t& op1, uint32_t& op2, const std::array<uint32_t, 4>& seeds);

	// The keys a DEADFACE code sets, from the low 16 bits of its second word.
	std::array<uint32_t, 4> ReseedCheatCodes(CheatFormat format, uint16_t parameters);

	// One step of a cheat, run once a frame.
	struct CheatOp
	{
		enum class Kind : uint8_t
		{
			// Store value at address, count times, moving the address and the
			// value on by their steps after each store.
			Write,
			// Store value at the address held at address, plus offset.
			WritePointer,
			// Add value to what is at address.
			Add,
			// When the test fails, skip the next count steps.
			If,
			// When the test fails, skip the steps up to the matching Else or
			// EndIf. Blocks nest.
			BlockIf,
			Else,
			EndIf,
			// Does nothing, but counts as a step for an If. Codes for the
			// device's own button and for slowing the game down are kept as these.
			Nothing,
		};

		enum class Compare : uint8_t
		{
			Equal,
			NotEqual,
			LessSigned,
			GreaterSigned,
			LessUnsigned,
			GreaterUnsigned,
			LessOrEqualUnsigned,
			GreaterOrEqualUnsigned,
			And, // Any of value's bits are set
			Never,
		};

		Kind kind = Kind::Nothing;
		Compare compare = Compare::Equal;
		uint8_t width = 1; // Bytes: 1, 2 or 4
		uint32_t address = 0;
		uint32_t value = 0;
		uint32_t count = 1;
		uint32_t addressStep = 0;
		uint32_t valueStep = 0;
		uint32_t offset = 0;

		bool operator==(const CheatOp&) const = default;
	};

	// A halfword the cheat changes in the ROM, while the cheat is on.
	struct CheatRomPatch
	{
		uint32_t address = 0;
		uint16_t value = 0;

		bool operator==(const CheatRomPatch&) const = default;
	};

	// Codes decoded into what they do.
	struct CheatProgram
	{
		CheatFormat format = CheatFormat::GameShark;
		bool encrypted = true;
		std::vector<CheatOp> ops;
		std::vector<CheatRomPatch> romPatches;
	};

	struct CheatValidation
	{
		// True when there is at least one code and every non-blank line is
		// part of a code the format supports.
		bool valid = false;

		// The codes, one per line, as "XXXXXXXX YYYYYYYY" in uppercase.
		std::vector<std::string> codes;

		// When valid.
		CheatProgram program;

		// 1-based line number of the first line that couldn't be used, 0 if none.
		size_t error_line = 0;
		// That line, trimmed.
		std::string error_text;
		// Why, to follow the line in a sentence, e.g. "is not a valid code".
		std::string error;
	};

	// Checks and decodes codes entered one per line (LF or CRLF). Blank lines
	// are skipped. Spaces may split a code anywhere. The format is the one,
	// encrypted or not, under which every code decodes and the codes look most
	// like real ones. seeds are the keys left by the cheats before this one;
	// a DEADFACE code updates them.
	CheatValidation ValidateCheatCodes(const std::string& text, CheatSeeds& seeds);
	CheatValidation ValidateCheatCodes(const std::string& text);

	// What the device's name for a format is, e.g. "Action Replay v3".
	const char* CheatFormatName(CheatFormat format);

	struct Cheat
	{
		std::string name;
		std::vector<std::string> codes;
		bool enabled = false;
	};

	// How cheats reach the game's memory.
	class CheatMemory
	{
	public:
		virtual ~CheatMemory() = default;
		virtual std::optional<uint32_t> Read(uint32_t address, int width) = 0;
		virtual void Write(uint32_t address, int width, uint32_t value) = 0;
		// Changes a halfword of the ROM and returns what it held, or nullopt
		// past the end of the ROM.
		virtual std::optional<uint16_t> PatchRom(uint32_t address, uint16_t value) = 0;
	};

	// The cheats for the game that is running. The list can be changed from
	// another thread while the game runs: every call locks.
	class CheatEngine
	{
	public:
		CheatEngine() = default;
		// A copy has the same cheats and thinks the same ROM patches are in place.
		CheatEngine(const CheatEngine& other);
		CheatEngine& operator=(const CheatEngine& other);

		std::vector<Cheat> GetCheats() const;
		void SetCheats(std::vector<Cheat> cheats);
		void AddCheat(Cheat cheat);
		bool UpdateCheat(size_t index, std::string name, std::vector<std::string> codes);
		bool RemoveCheat(size_t index);
		bool SetCheatEnabled(size_t index, bool enabled);

		// The keys the codes of the cheat at index are decoded with, left by
		// the cheats before it. Pass the list's size for a new cheat.
		CheatSeeds SeedsBefore(size_t index) const;

		// Run the cheats that are on, once a frame, and patch or restore the
		// ROM to match them.
		void Apply(CheatMemory& memory);

		// A new ROM was loaded, so nothing is patched in it.
		void ForgetRomPatches();

	private:
		void Compile();

		mutable std::mutex m_Mutex;
		std::vector<Cheat> m_Cheats;
		// One per cheat. Codes that don't decode are left out.
		std::vector<CheatProgram> m_Programs;
		// What the ROM held where it is patched now.
		struct AppliedPatch
		{
			uint32_t address = 0;
			uint16_t original = 0;
		};
		std::vector<AppliedPatch> m_AppliedPatches;
		std::vector<CheatRomPatch> m_WantedPatches;
		bool m_PatchesChanged = false;
	};

	// Run a cheat's steps.
	void RunCheatOps(const std::vector<CheatOp>& ops, CheatMemory& memory);
}
