#include "Fgd.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>

namespace
{
	// Nested @include files deeper than this are refused; real FGDs include one or two levels
	constexpr int kMaxIncludeDepth = 8;
	// Inheritance deeper than this is treated as a cycle
	constexpr int kMaxBaseDepth = 32;

	std::string ToLower(std::string text)
	{
		for (char& c : text)
		{
			c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
		}
		return text;
	}

	enum class TokenType
	{
		Word,   // names, types and numbers
		String, // "quoted", quotes removed
		Punct,  // one of @ ( ) [ ] = : , { } +
	};

	struct Token
	{
		TokenType type = TokenType::Word;
		std::string text;
		int line = 1;
	};

	bool IsPunct(char c)
	{
		return std::strchr("@()[]=:,{}+", c) != nullptr && c != '\0';
	}

	// Splits the text into tokens. "//" comments run to the end of the line. An unterminated
	// quote ends the token list with an error, since nothing after it can be trusted.
	void Tokenize(const std::string& text, std::vector<Token>& outTokens, std::string& outError, int& outErrorLine)
	{
		int line = 1;
		size_t i = 0;
		const size_t size = text.size();
		while (i < size)
		{
			const char c = text[i];
			if (c == '\n')
			{
				++line;
				++i;
				continue;
			}
			if (std::isspace(static_cast<unsigned char>(c)) || c == '\0')
			{
				++i;
				continue;
			}
			if (c == '/' && i + 1 < size && text[i + 1] == '/')
			{
				while (i < size && text[i] != '\n')
				{
					++i;
				}
				continue;
			}
			Token token;
			token.line = line;
			if (c == '"')
			{
				const size_t start = ++i;
				while (i < size && text[i] != '"')
				{
					if (text[i] == '\n')
					{
						++line;
					}
					++i;
				}
				if (i >= size)
				{
					outError = "unterminated quoted string";
					outErrorLine = token.line;
					return;
				}
				token.type = TokenType::String;
				token.text = text.substr(start, i - start);
				++i;
			}
			else if (IsPunct(c))
			{
				token.type = TokenType::Punct;
				token.text.assign(1, c);
				++i;
			}
			else
			{
				const size_t start = i;
				while (i < size && !std::isspace(static_cast<unsigned char>(text[i])) && !IsPunct(text[i]) && text[i] != '"' && text[i] != '\0' &&
					!(text[i] == '/' && i + 1 < size && text[i + 1] == '/'))
				{
					++i;
				}
				token.type = TokenType::Word;
				token.text = text.substr(start, i - start);
			}
			outTokens.push_back(std::move(token));
		}
	}

	struct ParseError
	{
		std::string message;
		int line = 0;
	};

	// Walks the token list of one file. Every Expect/Take consumes a token or fails, so the
	// parser always moves forward and malformed input cannot make it loop.
	class Parser
	{
	public:
		explicit Parser(const std::vector<Token>& tokens) : m_tokens(tokens) {}

		bool AtEnd() const { return m_pos >= m_tokens.size(); }
		size_t Position() const { return m_pos; }
		int Line() const { return AtEnd() ? (m_tokens.empty() ? 1 : m_tokens.back().line) : m_tokens[m_pos].line; }

		const Token* Peek() const { return AtEnd() ? nullptr : &m_tokens[m_pos]; }

		bool PeekPunct(char c) const
		{
			const Token* token = Peek();
			return token && token->type == TokenType::Punct && token->text[0] == c;
		}

		bool TakePunct(char c)
		{
			if (!PeekPunct(c))
			{
				return false;
			}
			++m_pos;
			return true;
		}

		void ExpectPunct(char c)
		{
			if (!TakePunct(c))
			{
				Fail(std::string("expected '") + c + "'" + Found());
			}
		}

		std::string ExpectWord(const char* what)
		{
			const Token* token = Peek();
			if (!token || token->type != TokenType::Word)
			{
				Fail(std::string("expected ") + what + Found());
			}
			++m_pos;
			return token->text;
		}

		// A quoted string, or several joined with '+' (long descriptions are split that way)
		std::string ExpectString(const char* what)
		{
			const Token* token = Peek();
			if (!token || token->type != TokenType::String)
			{
				Fail(std::string("expected ") + what + " in quotes" + Found());
			}
			++m_pos;
			std::string text = token->text;
			while (PeekPunct('+'))
			{
				++m_pos;
				const Token* next = Peek();
				if (!next || next->type != TokenType::String)
				{
					Fail(std::string("expected a string after '+'") + Found());
				}
				++m_pos;
				text += next->text;
			}
			return text;
		}

		// A default value or choice value: a word (number) or a string
		bool TakeValue(std::string& outValue)
		{
			const Token* token = Peek();
			if (!token || token->type == TokenType::Punct)
			{
				return false;
			}
			if (token->type == TokenType::String)
			{
				outValue = ExpectString("a value");
				return true;
			}
			++m_pos;
			outValue = token->text;
			return true;
		}

		// Everything up to the ')' that closes an already taken '(', nested brackets included
		std::vector<Token> TakeParenthesised()
		{
			std::vector<Token> inside;
			int depth = 1;
			// An unquoted '@' always starts the next entry: a helper left open stops there rather
			// than swallowing the classes after it
			while (!AtEnd() && !PeekPunct('@'))
			{
				const Token& token = m_tokens[m_pos++];
				if (token.type == TokenType::Punct && (token.text[0] == '(' || token.text[0] == '{'))
				{
					++depth;
				}
				else if (token.type == TokenType::Punct && (token.text[0] == ')' || token.text[0] == '}'))
				{
					if (--depth == 0)
					{
						if (token.text[0] != ')')
						{
							Fail("unbalanced brackets in a class helper");
						}
						return inside;
					}
				}
				inside.push_back(token);
			}
			Fail("missing ')'");
			return inside;
		}

		// After an error: on to the next '@', where the next entry starts
		void SkipToNextEntry()
		{
			while (!AtEnd() && !PeekPunct('@'))
			{
				++m_pos;
			}
		}

		void Skip() { if (!AtEnd()) ++m_pos; }

		[[noreturn]] void Fail(const std::string& message) const
		{
			throw ParseError{ message, Line() };
		}

	private:
		std::string Found() const
		{
			const Token* token = Peek();
			if (!token)
			{
				return ", found the end of the file";
			}
			if (token->type == TokenType::String)
			{
				return ", found \"" + token->text.substr(0, 32) + "\"";
			}
			return ", found '" + token->text.substr(0, 32) + "'";
		}

		const std::vector<Token>& m_tokens;
		size_t m_pos = 0;
	};

	bool ParseFloat(const std::string& text, float& out)
	{
		if (text.empty())
		{
			return false;
		}
		char* end = nullptr;
		const float value = std::strtof(text.c_str(), &end);
		if (end != text.c_str() + text.size() || !std::isfinite(value))
		{
			return false;
		}
		out = value;
		return true;
	}

	// size(x y z, x y z) gives the box; size(x y z) a box of that size centred on the origin
	void ApplySize(const std::vector<Token>& args, FgdClass& fgdClass, Parser& parser)
	{
		std::vector<float> numbers;
		size_t commas = 0;
		for (const Token& token : args)
		{
			if (token.type == TokenType::Punct && token.text[0] == ',')
			{
				if (numbers.size() != 3 * (commas + 1))
					parser.Fail("size() needs three numbers per corner");
				++commas;
				continue;
			}
			float value = 0.0f;
			if (token.type != TokenType::Word || !ParseFloat(token.text, value))
			{
				parser.Fail("size() expects numbers, found '" + token.text.substr(0, 32) + "'");
			}
			numbers.push_back(value);
		}
		if (numbers.size() == 6 && commas == 1)
		{
			for (int i = 0; i < 3; ++i)
			{
				fgdClass.mins[i] = (std::min)(numbers[i], numbers[i + 3]);
				fgdClass.maxs[i] = (std::max)(numbers[i], numbers[i + 3]);
			}
		}
		else if (numbers.size() == 3 && commas == 0)
		{
			for (int i = 0; i < 3; ++i)
			{
				fgdClass.mins[i] = -std::fabs(numbers[i]) * 0.5f;
				fgdClass.maxs[i] = std::fabs(numbers[i]) * 0.5f;
			}
		}
		else
		{
			parser.Fail("size() needs one or two corners of three numbers");
		}
		fgdClass.hasSize = true;
	}

	void ApplyColor(const std::vector<Token>& args, FgdClass& fgdClass, Parser& parser)
	{
		if (args.size() != 3)
		{
			parser.Fail("color() needs three numbers");
		}
		for (int i = 0; i < 3; ++i)
		{
			float value = 0.0f;
			if (args[i].type != TokenType::Word || !ParseFloat(args[i].text, value))
			{
				parser.Fail("color() expects numbers, found '" + args[i].text.substr(0, 32) + "'");
			}
			fgdClass.color[i] = static_cast<int>(std::clamp(value, 0.0f, 255.0f));
		}
		fgdClass.hasColor = true;
	}

	// The path of studio("x"), model("x") or model({"path": "x", ...}); empty when the helper
	// has no arguments (the "model" key names the model then)
	std::string HelperPath(const std::vector<Token>& args, Parser& parser)
	{
		if (args.empty())
		{
			return std::string();
		}
		if (args.size() == 1 && args[0].type == TokenType::String)
		{
			return args[0].text;
		}
		// The object form: { "path" : "x", "skin" : 1 }
		for (size_t i = 0; i + 2 < args.size(); ++i)
		{
			if (args[i].type == TokenType::String && ToLower(args[i].text) == "path" &&
				args[i + 1].type == TokenType::Punct && args[i + 1].text[0] == ':' && args[i + 2].type == TokenType::String)
			{
				return args[i + 2].text;
			}
		}
		if (args.front().type == TokenType::Punct && args.front().text[0] == '{')
		{
			parser.Fail("model() object without a \"path\"");
		}
		// A bare word (studio(models/x.mdl)) is accepted as a path
		if (args.size() == 1 && args[0].type == TokenType::Word)
		{
			return args[0].text;
		}
		parser.Fail("expected a model path in quotes");
	}

	std::string JoinTokens(const std::vector<Token>& tokens)
	{
		std::string text;
		for (const Token& token : tokens)
		{
			if (!text.empty() && !(token.type == TokenType::Punct && (token.text[0] == ',' || token.text[0] == ':')))
			{
				text += ' ';
			}
			text += token.type == TokenType::String ? "\"" + token.text + "\"" : token.text;
		}
		return text;
	}

	void ApplyHelper(const std::string& name, const std::vector<Token>& args, FgdClass& fgdClass, Parser& parser)
	{
		const std::string lower = ToLower(name);
		fgdClass.helpers.emplace_back(lower, JoinTokens(args));
		if (lower == "base")
		{
			for (const Token& token : args)
			{
				if (token.type == TokenType::Punct && token.text[0] == ',')
					continue;
				if (token.type == TokenType::Punct)
					parser.Fail("base() expects class names");
				fgdClass.bases.push_back(token.text);
			}
		}
		else if (lower == "size")
		{
			ApplySize(args, fgdClass, parser);
		}
		else if (lower == "color")
		{
			ApplyColor(args, fgdClass, parser);
		}
		else if (lower == "studio" || lower == "model")
		{
			fgdClass.model = HelperPath(args, parser);
			fgdClass.modelFromKey = fgdClass.model.empty();
		}
		else if (lower == "sprite")
		{
			fgdClass.sprite = HelperPath(args, parser);
			fgdClass.spriteFromKey = fgdClass.sprite.empty();
		}
		else if (lower == "iconsprite")
		{
			fgdClass.iconSprite = HelperPath(args, parser);
		}
		// Anything else (decal(), flags(Angle), offset(), halfgridsnap, lightprop() ...) only
		// changes how an editor shows the entity, and is kept in helpers as written
	}

	// name(type) [readonly] [: "Display" [: default [: "Description"]]] [= [ choices ]]
	FgdKey ParseKey(Parser& parser)
	{
		FgdKey key;
		key.name = ToLower(parser.ExpectWord("a key name"));
		parser.ExpectPunct('(');
		key.type = ToLower(parser.ExpectWord("a key type"));
		parser.ExpectPunct(')');
		while (const Token* token = parser.Peek())
		{
			if (token->type != TokenType::Word)
				break;
			const std::string word = ToLower(token->text);
			if (word != "readonly" && word != "report")
				break;
			key.readOnly = key.readOnly || word == "readonly";
			parser.Skip();
		}
		if (parser.TakePunct(':'))
		{
			if (const Token* token = parser.Peek(); token && token->type == TokenType::String)
			{
				key.displayName = parser.ExpectString("a display name");
			}
			if (parser.TakePunct(':'))
			{
				// ": :" leaves the default out but still gives a description
				std::string value;
				if (parser.TakeValue(value))
				{
					key.defaultValue = value;
					key.hasDefault = true;
				}
				if (parser.TakePunct(':'))
				{
					key.description = parser.ExpectString("a description");
				}
			}
		}
		if (parser.TakePunct('='))
		{
			parser.ExpectPunct('[');
			const bool flags = key.type == "flags";
			while (!parser.TakePunct(']'))
			{
				FgdChoice choice;
				if (!parser.TakeValue(choice.value))
				{
					parser.Fail("expected a choice value or ']'");
				}
				parser.ExpectPunct(':');
				choice.label = parser.ExpectString("a choice label");
				if (parser.TakePunct(':'))
				{
					std::string value;
					if (!parser.TakeValue(value))
					{
						parser.Fail("expected the flag's default (0 or 1)");
					}
					choice.flagDefault = flags && std::atoi(value.c_str()) != 0;
				}
				key.choices.push_back(std::move(choice));
			}
			if (flags && !key.hasDefault)
			{
				key.defaultValue = FgdFlagsDefault(key);
				key.hasDefault = true;
			}
		}
		return key;
	}

	// Source-style "input Name(type) : "description"" and "output ..." lines: parsed and dropped,
	// so a GoldSrc engine can still read FGDs written for editors that know both games
	void SkipInputOutput(Parser& parser)
	{
		parser.ExpectWord("an input or output name");
		parser.ExpectPunct('(');
		parser.TakeParenthesised();
		if (parser.TakePunct(':'))
		{
			parser.ExpectString("a description");
		}
	}

	FgdClassType ClassTypeOf(const std::string& entryType)
	{
		if (entryType == "baseclass")
			return FgdClassType::Base;
		if (entryType == "solidclass")
			return FgdClassType::Solid;
		// @PointClass and the other point-like kinds some editors add (@NPCClass, @KeyFrameClass,
		// @MoveClass, @FilterClass)
		return FgdClassType::Point;
	}
}

std::string FgdFlagsDefault(const FgdKey& key)
{
	unsigned long bits = 0;
	for (const FgdChoice& choice : key.choices)
	{
		if (choice.flagDefault)
		{
			bits |= std::strtoul(choice.value.c_str(), nullptr, 10);
		}
	}
	return std::to_string(bits);
}

void FgdDatabase::Clear()
{
	m_classes.clear();
	m_files.clear();
}

const FgdClass* FgdDatabase::Find(const std::string& name) const
{
	const auto it = m_classes.find(ToLower(name));
	return it == m_classes.end() ? nullptr : &it->second;
}

void FgdDatabase::ForEach(const std::function<void(const FgdClass&)>& visit) const
{
	for (const auto& [name, fgdClass] : m_classes)
	{
		visit(fgdClass);
	}
}

size_t FgdDatabase::Parse(const std::string& text, const std::string& fileName, const FgdIncludeLoader& includeLoader,
	std::vector<std::string>* outErrors)
{
	std::vector<std::string> includeStack;
	return ParseText(text, fileName, includeLoader, outErrors, 0, includeStack);
}

size_t FgdDatabase::ParseText(const std::string& text, const std::string& fileName, const FgdIncludeLoader& includeLoader,
	std::vector<std::string>* outErrors, int depth, std::vector<std::string>& includeStack)
{
	auto report = [&](int line, const std::string& message)
		{
			if (outErrors)
			{
				outErrors->push_back(fileName + ":" + std::to_string(line) + ": " + message);
			}
		};

	std::vector<Token> tokens;
	std::string tokenError;
	int tokenErrorLine = 0;
	Tokenize(text, tokens, tokenError, tokenErrorLine);
	if (!tokenError.empty())
	{
		report(tokenErrorLine, tokenError + " (the rest of the file is skipped)");
	}

	if (std::find(m_files.begin(), m_files.end(), fileName) == m_files.end())
	{
		m_files.push_back(fileName);
	}
	includeStack.push_back(ToLower(fileName));

	size_t classCount = 0;
	Parser parser(tokens);
	while (!parser.AtEnd())
	{
		try
		{
			if (!parser.TakePunct('@'))
			{
				parser.Fail("expected '@' at the start of an entry");
			}
			const int entryLine = parser.Line();
			const std::string entryType = ToLower(parser.ExpectWord("an entry type after '@'"));
			if (entryType == "include")
			{
				const std::string path = parser.ExpectString("the file to include");
				if (!includeLoader)
				{
					report(entryLine, "@include \"" + path + "\": includes are not available here");
					continue;
				}
				if (depth + 1 > kMaxIncludeDepth)
				{
					report(entryLine, "@include \"" + path + "\": includes nested too deeply");
					continue;
				}
				std::string includedText;
				std::string resolvedName;
				if (!includeLoader(path, fileName, includedText, resolvedName))
				{
					report(entryLine, "@include \"" + path + "\": file not found");
					continue;
				}
				if (resolvedName.empty())
				{
					resolvedName = path;
				}
				if (std::find(includeStack.begin(), includeStack.end(), ToLower(resolvedName)) != includeStack.end())
				{
					report(entryLine, "@include \"" + path + "\": the file includes itself");
					continue;
				}
				classCount += ParseText(includedText, resolvedName, includeLoader, outErrors, depth + 1, includeStack);
				continue;
			}
			if (entryType.size() < 5 || entryType.compare(entryType.size() - 5, 5, "class") != 0)
			{
				// @mapsize(...), @MaterialExclusion [...], @AutoVisGroup ... : editor settings
				if (parser.TakePunct('('))
				{
					parser.TakeParenthesised();
				}
				if (parser.PeekPunct('=') || parser.PeekPunct('['))
				{
					parser.TakePunct('=');
					parser.SkipToNextEntry();
				}
				continue;
			}

			FgdClass fgdClass;
			fgdClass.type = ClassTypeOf(entryType);
			fgdClass.sourceFile = fileName;
			fgdClass.sourceLine = entryLine;
			while (!parser.TakePunct('='))
			{
				const std::string helper = parser.ExpectWord("a class helper or '='");
				std::vector<Token> args;
				if (parser.TakePunct('('))
				{
					args = parser.TakeParenthesised();
				}
				ApplyHelper(helper, args, fgdClass, parser);
			}
			fgdClass.name = parser.ExpectWord("a class name");
			if (parser.TakePunct(':'))
			{
				fgdClass.description = parser.ExpectString("a class description");
			}
			parser.ExpectPunct('[');
			while (!parser.TakePunct(']'))
			{
				const Token* token = parser.Peek();
				if (token && token->type == TokenType::Word)
				{
					const std::string word = ToLower(token->text);
					const Token* next = parser.Position() + 1 < tokens.size() ? &tokens[parser.Position() + 1] : nullptr;
					if ((word == "input" || word == "output") && next && next->type == TokenType::Word)
					{
						parser.Skip();
						SkipInputOutput(parser);
						continue;
					}
				}
				if (parser.PeekPunct('@'))
				{
					parser.Fail("missing ']' at the end of " + fgdClass.name);
				}
				FgdKey key = ParseKey(parser);
				auto existing = std::find_if(fgdClass.keys.begin(), fgdClass.keys.end(), [&](const FgdKey& k) { return k.name == key.name; });
				if (existing != fgdClass.keys.end())
					*existing = std::move(key);
				else
					fgdClass.keys.push_back(std::move(key));
			}
			m_classes[ToLower(fgdClass.name)] = std::move(fgdClass);
			++classCount;
		}
		catch (const ParseError& error)
		{
			report(error.line, error.message);
			// Step over the token that failed if it is not the start of the next entry
			if (!parser.PeekPunct('@'))
			{
				parser.Skip();
			}
			parser.SkipToNextEntry();
		}
	}
	includeStack.pop_back();
	return classCount;
}

void FgdDatabase::ResolveInto(const FgdClass& fgdClass, FgdClass& outClass, std::vector<std::string>& merged, int depth) const
{
	// Each class is merged once per resolve: a base reached again (a cycle, a base shared by two
	// bases, or listed twice) is skipped, so a malformed file cannot make the walk exponential
	const std::string lower = ToLower(fgdClass.name);
	if (depth > kMaxBaseDepth || std::find(merged.begin(), merged.end(), lower) != merged.end())
	{
		return;
	}
	merged.push_back(lower);
	for (const std::string& baseName : fgdClass.bases)
	{
		if (const FgdClass* base = Find(baseName))
		{
			ResolveInto(*base, outClass, merged, depth + 1);
		}
	}

	// The class's own keys and helpers come after (and win over) what its bases gave
	for (const FgdKey& key : fgdClass.keys)
	{
		auto existing = std::find_if(outClass.keys.begin(), outClass.keys.end(), [&](const FgdKey& k) { return k.name == key.name; });
		if (existing != outClass.keys.end())
			*existing = key;
		else
			outClass.keys.push_back(key);
	}
	if (fgdClass.hasSize)
	{
		outClass.hasSize = true;
		std::memcpy(outClass.mins, fgdClass.mins, sizeof(outClass.mins));
		std::memcpy(outClass.maxs, fgdClass.maxs, sizeof(outClass.maxs));
	}
	if (fgdClass.hasColor)
	{
		outClass.hasColor = true;
		std::memcpy(outClass.color, fgdClass.color, sizeof(outClass.color));
	}
	if (!fgdClass.model.empty() || fgdClass.modelFromKey)
	{
		outClass.model = fgdClass.model;
		outClass.modelFromKey = fgdClass.modelFromKey;
	}
	if (!fgdClass.sprite.empty() || fgdClass.spriteFromKey)
	{
		outClass.sprite = fgdClass.sprite;
		outClass.spriteFromKey = fgdClass.spriteFromKey;
	}
	if (!fgdClass.iconSprite.empty())
	{
		outClass.iconSprite = fgdClass.iconSprite;
	}
}

bool FgdDatabase::Resolve(const std::string& name, FgdClass& outClass) const
{
	const FgdClass* fgdClass = Find(name);
	if (!fgdClass)
	{
		return false;
	}
	outClass = FgdClass();
	std::vector<std::string> merged;
	ResolveInto(*fgdClass, outClass, merged, 0);
	outClass.type = fgdClass->type;
	outClass.name = fgdClass->name;
	outClass.description = fgdClass->description;
	outClass.bases = fgdClass->bases;
	outClass.helpers = fgdClass->helpers;
	outClass.sourceFile = fgdClass->sourceFile;
	outClass.sourceLine = fgdClass->sourceLine;
	return true;
}
