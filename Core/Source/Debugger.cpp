#include "RetroGBm/Pch.h"
#include "RetroGBm/Debugger.h"

#include <algorithm>
#include <cctype>
#include <format>
#include <functional>
#include <string_view>

namespace
{
	enum class Variable : int64_t
	{
		A, F, B, C, D, E, H, L,
		AF, BC, DE, HL, SP, PC,
		ZF, NF, HF, CF,
		Value, Address
	};

	struct Name
	{
		std::string_view name;
		Variable variable;
	};

	constexpr Name Names[] =
	{
		{ "a", Variable::A }, { "f", Variable::F }, { "b", Variable::B }, { "c", Variable::C },
		{ "d", Variable::D }, { "e", Variable::E }, { "h", Variable::H }, { "l", Variable::L },
		{ "af", Variable::AF }, { "bc", Variable::BC }, { "de", Variable::DE }, { "hl", Variable::HL },
		{ "sp", Variable::SP }, { "pc", Variable::PC },
		{ "zf", Variable::ZF }, { "nf", Variable::NF }, { "hf", Variable::HF }, { "cf", Variable::CF },
		{ "value", Variable::Value }, { "address", Variable::Address },
	};

	int64_t ReadVariable(Variable variable, const DebugCondition::Values& values)
	{
		switch (variable)
		{
			case Variable::A: return values.af >> 8;
			case Variable::F: return values.af & 0xFF;
			case Variable::B: return values.bc >> 8;
			case Variable::C: return values.bc & 0xFF;
			case Variable::D: return values.de >> 8;
			case Variable::E: return values.de & 0xFF;
			case Variable::H: return values.hl >> 8;
			case Variable::L: return values.hl & 0xFF;
			case Variable::AF: return values.af;
			case Variable::BC: return values.bc;
			case Variable::DE: return values.de;
			case Variable::HL: return values.hl;
			case Variable::SP: return values.sp;
			case Variable::PC: return values.pc;
			case Variable::ZF: return (values.af >> 7) & 1;
			case Variable::NF: return (values.af >> 6) & 1;
			case Variable::HF: return (values.af >> 5) & 1;
			case Variable::CF: return (values.af >> 4) & 1;
			case Variable::Value: return values.value;
			case Variable::Address: return values.address;
		}

		return 0;
	}

	// Reads the text for DebugCondition::Parse, which writes each operator after its operands
	class DebugConditionParser
	{
	public:
		DebugConditionParser(std::string_view text) : m_Text(text)
		{
		}

		std::string_view m_Text;
		size_t m_Position = 0;
		std::string m_Error;

		void SkipSpaces()
		{
			while (m_Position < m_Text.size() && std::isspace(static_cast<unsigned char>(m_Text[m_Position])))
			{
				++m_Position;
			}
		}

		bool AtEnd()
		{
			SkipSpaces();
			return m_Position >= m_Text.size();
		}

		// Takes the operator if it is next. "&" doesn't match the start of "&&", nor "<" of "<<" or "<=".
		bool Accept(std::string_view op)
		{
			SkipSpaces();
			if (m_Text.substr(m_Position, op.size()) != op)
			{
				return false;
			}

			const size_t after = m_Position + op.size();
			if (after < m_Text.size() && op.size() == 1)
			{
				const char next = m_Text[after];
				if ((op == "&" && next == '&') || (op == "|" && next == '|') ||
					(op == "<" && (next == '<' || next == '=')) || (op == ">" && (next == '>' || next == '=')) ||
					(op == "!" && next == '='))
				{
					return false;
				}
			}

			m_Position = after;
			return true;
		}

		bool Fail(const std::string& message)
		{
			if (m_Error.empty())
			{
				m_Error = message;
			}

			return false;
		}
	};
}

bool DebugCondition::Parse(const std::string& text, std::string* error)
{
	m_Program.clear();

	DebugConditionParser parser(text);
	std::vector<Token> program;
	auto emit = [&program](Op op, int64_t value = 0) { program.push_back({ op, value }); };

	// Binary levels from loosest to tightest
	struct Level
	{
		std::vector<std::pair<std::string_view, Op>> ops;
	};

	static const Level Levels[] =
	{
		{ { { "||", Op::LogicalOr } } },
		{ { { "&&", Op::LogicalAnd } } },
		{ { { "|", Op::BitOr } } },
		{ { { "^", Op::BitXor } } },
		{ { { "&", Op::BitAnd } } },
		{ { { "==", Op::Equal }, { "!=", Op::NotEqual } } },
		{ { { "<=", Op::LessEqual }, { ">=", Op::GreaterEqual }, { "<", Op::Less }, { ">", Op::Greater } } },
		{ { { "<<", Op::ShiftLeft }, { ">>", Op::ShiftRight } } },
		{ { { "+", Op::Add }, { "-", Op::Subtract } } },
		{ { { "*", Op::Multiply }, { "/", Op::Divide }, { "%", Op::Modulo } } },
	};

	constexpr int LevelCount = static_cast<int>(std::size(Levels));

	std::function<bool(int)> binary;
	std::function<bool()> unary;
	std::function<bool()> primary;

	binary = [&](int level) -> bool
	{
		if (level == LevelCount)
		{
			return unary();
		}

		if (!binary(level + 1))
		{
			return false;
		}

		for (;;)
		{
			bool matched = false;
			for (const auto& [symbol, op] : Levels[level].ops)
			{
				if (parser.Accept(symbol))
				{
					if (!binary(level + 1))
					{
						return false;
					}

					emit(op);
					matched = true;
					break;
				}
			}

			if (!matched)
			{
				return true;
			}
		}
	};

	unary = [&]() -> bool
	{
		if (parser.Accept("!"))
		{
			if (!unary()) return false;
			emit(Op::Not);
			return true;
		}

		if (parser.Accept("~"))
		{
			if (!unary()) return false;
			emit(Op::Complement);
			return true;
		}

		if (parser.Accept("-"))
		{
			if (!unary()) return false;
			emit(Op::Negate);
			return true;
		}

		return primary();
	};

	primary = [&]() -> bool
	{
		if (parser.AtEnd())
		{
			return parser.Fail("The condition ends too soon");
		}

		if (parser.Accept("("))
		{
			if (!binary(0))
			{
				return false;
			}

			if (!parser.Accept(")"))
			{
				return parser.Fail("A ( has no matching )");
			}

			return true;
		}

		const std::string_view rest = parser.m_Text.substr(parser.m_Position);
		const char first = rest[0];

		// $FF, 0xFF, %1010 or 255. % only starts a number where an operand is expected.
		int base = 10;
		size_t prefix = 0;
		if (first == '$')
		{
			base = 16;
			prefix = 1;
		}
		else if (rest.size() > 1 && first == '0' && (rest[1] == 'x' || rest[1] == 'X'))
		{
			base = 16;
			prefix = 2;
		}
		else if (first == '%')
		{
			base = 2;
			prefix = 1;
		}

		if (prefix != 0 || std::isdigit(static_cast<unsigned char>(first)))
		{
			size_t length = prefix;
			int64_t value = 0;
			while (length < rest.size() && std::isalnum(static_cast<unsigned char>(rest[length])))
			{
				const char c = static_cast<char>(std::tolower(static_cast<unsigned char>(rest[length])));
				int digit = -1;
				if (c >= '0' && c <= '9') digit = c - '0';
				else if (c >= 'a' && c <= 'f') digit = c - 'a' + 10;

				if (digit < 0 || digit >= base)
				{
					return parser.Fail(std::format("\"{}\" is not a number", rest.substr(0, length + 1)));
				}

				value = value * base + digit;
				if (value > 0xFFFFFFFF)
				{
					return parser.Fail("A number is too large");
				}

				++length;
			}

			if (length == prefix)
			{
				return parser.Fail(std::format("\"{}\" needs digits after it", rest.substr(0, prefix)));
			}

			parser.m_Position += length;
			emit(Op::Number, value);
			return true;
		}

		if (std::isalpha(static_cast<unsigned char>(first)) || first == '_')
		{
			size_t length = 0;
			while (length < rest.size() && (std::isalnum(static_cast<unsigned char>(rest[length])) || rest[length] == '_'))
			{
				++length;
			}

			std::string name(rest.substr(0, length));
			std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });

			for (const Name& known : Names)
			{
				if (known.name == name)
				{
					parser.m_Position += length;
					emit(Op::Variable, static_cast<int64_t>(known.variable));
					return true;
				}
			}

			return parser.Fail(std::format("\"{}\" is not a register, flag or value", rest.substr(0, length)));
		}

		return parser.Fail(std::format("\"{}\" was not expected here", first));
	};

	if (!parser.AtEnd())
	{
		if (!binary(0))
		{
			if (error != nullptr) *error = parser.m_Error;
			return false;
		}

		if (!parser.AtEnd())
		{
			if (error != nullptr) *error = std::format("\"{}\" was not expected here", parser.m_Text.substr(parser.m_Position, 1));
			return false;
		}
	}

	m_Program = std::move(program);
	return true;
}

bool DebugCondition::Evaluate(const Values& values) const
{
	if (m_Program.empty())
	{
		return true;
	}

	// Conditions are short, so a small fixed stack is enough; Parse only builds balanced programs
	int64_t stack[64];
	size_t depth = 0;

	for (const Token& token : m_Program)
	{
		switch (token.op)
		{
			case Op::Number:
			case Op::Variable:
				if (depth == std::size(stack))
				{
					return false;
				}

				stack[depth++] = token.op == Op::Number ? token.value : ReadVariable(static_cast<Variable>(token.value), values);
				continue;

			case Op::Negate: stack[depth - 1] = -stack[depth - 1]; continue;
			case Op::Not: stack[depth - 1] = stack[depth - 1] == 0; continue;
			case Op::Complement: stack[depth - 1] = ~stack[depth - 1]; continue;
			default: break;
		}

		const int64_t right = stack[--depth];
		const int64_t left = stack[depth - 1];
		int64_t result = 0;

		switch (token.op)
		{
			case Op::Multiply: result = left * right; break;
			case Op::Divide: result = right == 0 ? 0 : left / right; break;
			case Op::Modulo: result = right == 0 ? 0 : left % right; break;
			case Op::Add: result = left + right; break;
			case Op::Subtract: result = left - right; break;
			case Op::ShiftLeft: result = (right < 0 || right > 62) ? 0 : left << right; break;
			case Op::ShiftRight: result = (right < 0 || right > 62) ? 0 : left >> right; break;
			case Op::Less: result = left < right; break;
			case Op::LessEqual: result = left <= right; break;
			case Op::Greater: result = left > right; break;
			case Op::GreaterEqual: result = left >= right; break;
			case Op::Equal: result = left == right; break;
			case Op::NotEqual: result = left != right; break;
			case Op::BitAnd: result = left & right; break;
			case Op::BitXor: result = left ^ right; break;
			case Op::BitOr: result = left | right; break;
			case Op::LogicalAnd: result = (left != 0) && (right != 0); break;
			case Op::LogicalOr: result = (left != 0) || (right != 0); break;
			default: break;
		}

		stack[depth - 1] = result;
	}

	return depth == 1 && stack[0] != 0;
}

void CallStackTracker::OnInstruction(uint8_t opcode, uint16_t pc_before, uint16_t sp_before, uint16_t pc, uint16_t sp)
{
	Unwind(sp);

	const int length = DebugOpcodes::CallLength(opcode);
	if (length != 0 && sp == static_cast<uint16_t>(sp_before - 2))
	{
		CallFrame frame;
		frame.call_address = pc_before;
		frame.target = pc;
		frame.return_address = static_cast<uint16_t>(pc_before + length);
		frame.stack_pointer = sp;
		Push(frame);
	}
}

void CallStackTracker::OnInterrupts(uint16_t pc_before, uint16_t sp_before, uint16_t pc, uint16_t sp)
{
	// Vectors are $40, $48, $50, $58 and $60, or $0000 when the dispatch was cancelled
	const bool vector = pc == 0x0000 || (pc >= 0x40 && pc <= 0x60 && (pc & 7) == 0);
	if (vector && pc != pc_before && sp == static_cast<uint16_t>(sp_before - 2))
	{
		CallFrame frame;
		frame.call_address = pc_before;
		frame.target = pc;
		frame.return_address = pc_before;
		frame.stack_pointer = sp;
		frame.interrupt = true;
		Push(frame);
	}
}

void CallStackTracker::Unwind(uint16_t sp)
{
	while (!m_Frames.empty() && m_Frames.back().stack_pointer < sp)
	{
		m_Frames.pop_back();
	}
}

void CallStackTracker::Push(const CallFrame& frame)
{
	// Code that never returns, e.g. jumping out of a routine, would grow it forever
	if (m_Frames.size() >= MaxDepth)
	{
		m_Frames.erase(m_Frames.begin());
	}

	m_Frames.push_back(frame);
}

int DebugOpcodes::CallLength(uint8_t opcode)
{
	switch (opcode)
	{
		case 0xCD: // CALL nn
		case 0xC4: // CALL NZ, nn
		case 0xCC: // CALL Z, nn
		case 0xD4: // CALL NC, nn
		case 0xDC: // CALL C, nn
			return 3;
	}

	// RST $00-$38
	if ((opcode & 0xC7) == 0xC7)
	{
		return 1;
	}

	return 0;
}

int DebugOpcodes::InstructionLength(uint8_t opcode)
{
	switch (opcode)
	{
		// 16-bit operand
		case 0x01: case 0x08: case 0x11: case 0x21: case 0x31:
		case 0xC2: case 0xC3: case 0xC4: case 0xCA: case 0xCC: case 0xCD:
		case 0xD2: case 0xD4: case 0xDA: case 0xDC:
		case 0xEA: case 0xFA:
			return 3;

		// 8-bit operand, and the CB prefix's second byte
		case 0x06: case 0x0E: case 0x10: case 0x16: case 0x18: case 0x1E:
		case 0x20: case 0x26: case 0x28: case 0x2E: case 0x30: case 0x36: case 0x38: case 0x3E:
		case 0xC6: case 0xCB: case 0xCE: case 0xD6: case 0xDE:
		case 0xE0: case 0xE6: case 0xE8: case 0xEE:
		case 0xF0: case 0xF6: case 0xF8: case 0xFE:
			return 2;
	}

	return 1;
}

bool DebugOpcodes::IsReturn(uint8_t opcode)
{
	switch (opcode)
	{
		case 0xC9: // RET
		case 0xD9: // RETI
		case 0xC0: // RET NZ
		case 0xC8: // RET Z
		case 0xD0: // RET NC
		case 0xD8: // RET C
			return true;
	}

	return false;
}
