// Robustness test for the WAD3 and SPR parsers (oldsrc/WadGS.cpp, oldsrc/SprGS.cpp). WADs go
// through Wad3_ReadDirectory / Wad3_ReadTexture, the same code the engine's WAD manager runs on
// files on disk, with every read handed an exactly sized buffer.
//
// Builds the same synthetic files as tools/make_test_assets.py in memory, checks that they parse
// to the expected images, then feeds the parsers every truncation of them, random byte changes
// (fixed seed, so a failure can be reproduced), random garbage and hand-made hostile headers.
// A parser may reject any of those, but it must never crash, throw or return an image whose
// sizes disagree with its pixel data. The Debug build runs with AddressSanitizer, which turns
// any out-of-bounds read into a report.
//
// Usage: ParserFuzz [folder written by make_test_assets.py]
//   With a folder, the in-memory files are also compared byte for byte with the Python output.
// Exit code 0 = every check passed.

#include "SprGS.h"
#include "WadGS.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <fstream>
#include <iterator>
#include <new>
#include <random>
#include <string>
#include <utility>
#include <vector>

// Every allocation goes through here. Anything this large can only come from a size read out
// of a corrupt file and trusted before checking it against the data (the valid files need a few
// kilobytes), so it is refused and shows up as a bad_alloc failure. Without this, a 16 GB
// request may simply succeed on a machine with a big page file and go unnoticed.
constexpr size_t kMaxAllocation = 64u << 20;

void* operator new(size_t size)
{
	if (size > kMaxAllocation)
	{
		throw std::bad_alloc();
	}
	if (void* memory = std::malloc(size ? size : 1))
	{
		return memory;
	}
	throw std::bad_alloc();
}

void operator delete(void* memory) noexcept
{
	std::free(memory);
}

void operator delete(void* memory, size_t) noexcept
{
	std::free(memory);
}

namespace
{
	using Bytes = std::vector<uint8_t>;
	constexpr int kSize = 64; // every generated image is 64x64, as in make_test_assets.py

	int g_failures = 0;

	void Fail(const std::string& message)
	{
		if (g_failures < 50)
		{
			printf("FAIL: %s\n", message.c_str());
		}
		++g_failures;
	}

	// ---------------------------------------------------------------------------------------
	// File builders, a line-by-line port of tools/make_test_assets.py
	// ---------------------------------------------------------------------------------------

	template <typename T>
	void Put(Bytes& out, T value)
	{
		const uint8_t* bytes = reinterpret_cast<const uint8_t*>(&value);
		out.insert(out.end(), bytes, bytes + sizeof(T));
	}

	void PutName16(Bytes& out, const char* name)
	{
		// Null padded like Python's ljust (strncpy_s would fill the rest with 0xFE in Debug)
		char field[16] = {};
		std::memcpy(field, name, std::min<size_t>(std::strlen(name), sizeof(field)));
		out.insert(out.end(), field, field + 16);
	}

	// Python's round() rounds halves to even, like nearbyint in the default rounding mode
	int RoundLikePython(double value)
	{
		return static_cast<int>(std::nearbyint(value));
	}

	double Radial(int x, int y)
	{
		const double c = (kSize - 1) / 2.0;
		return std::hypot(x - c, y - c) / (kSize / 2.0);
	}

	struct Stop
	{
		int index;
		std::array<int, 3> color;
	};

	Bytes RampPalette(const std::vector<Stop>& stops)
	{
		Bytes palette(256 * 3, 0);
		for (int i = 0; i < 256; ++i)
		{
			for (size_t s = 0; s + 1 < stops.size(); ++s)
			{
				const Stop& a = stops[s];
				const Stop& b = stops[s + 1];
				if (a.index <= i && i <= b.index)
				{
					const double t = (b.index == a.index) ? 0.0 : static_cast<double>(i - a.index) / (b.index - a.index);
					for (int k = 0; k < 3; ++k)
					{
						palette[i * 3 + k] = static_cast<uint8_t>(RoundLikePython(a.color[k] + (b.color[k] - a.color[k]) * t));
					}
					break;
				}
			}
		}
		return palette;
	}

	void SetColor(Bytes& palette, int index, uint8_t r, uint8_t g, uint8_t b)
	{
		palette[index * 3 + 0] = r;
		palette[index * 3 + 1] = g;
		palette[index * 3 + 2] = b;
	}

	struct Image
	{
		Bytes indices;
		Bytes palette;
	};

	Bytes Downsample(const Bytes& indices, int width, int height)
	{
		const int w2 = std::max(1, width / 2);
		const int h2 = std::max(1, height / 2);
		Bytes out(static_cast<size_t>(w2) * h2);
		for (int y = 0; y < h2; ++y)
		{
			for (int x = 0; x < w2; ++x)
			{
				out[y * w2 + x] = indices[(y * 2) * width + (x * 2)];
			}
		}
		return out;
	}

	Bytes MipTexLump(const char* name, const Image& image)
	{
		std::vector<Bytes> mips = { image.indices };
		int w = kSize;
		int h = kSize;
		for (int m = 0; m < 3; ++m)
		{
			mips.push_back(Downsample(mips.back(), w, h));
			w = std::max(1, w / 2);
			h = std::max(1, h / 2);
		}

		Bytes data;
		PutName16(data, name);
		Put<uint32_t>(data, kSize);
		Put<uint32_t>(data, kSize);
		uint32_t cursor = 16 + 4 * 2 + 4 * 4;
		for (const Bytes& mip : mips)
		{
			Put<uint32_t>(data, cursor);
			cursor += static_cast<uint32_t>(mip.size());
		}
		for (const Bytes& mip : mips)
		{
			data.insert(data.end(), mip.begin(), mip.end());
		}
		Put<uint16_t>(data, 256);
		data.insert(data.end(), image.palette.begin(), image.palette.end());
		Put<uint16_t>(data, 0);
		return data;
	}

	Bytes BuildWad3(const std::vector<std::pair<const char*, Image>>& textures)
	{
		Bytes body;
		Bytes directory;
		uint32_t offset = 12;
		for (const auto& [name, image] : textures)
		{
			const Bytes lump = MipTexLump(name, image);
			Put<uint32_t>(directory, offset);
			Put<uint32_t>(directory, static_cast<uint32_t>(lump.size()));
			Put<uint32_t>(directory, static_cast<uint32_t>(lump.size()));
			Put<uint8_t>(directory, 0x43);
			Put<uint8_t>(directory, 0);
			Put<uint16_t>(directory, 0);
			PutName16(directory, name);
			body.insert(body.end(), lump.begin(), lump.end());
			offset += static_cast<uint32_t>(lump.size());
		}

		Bytes file = { 'W', 'A', 'D', '3' };
		Put<uint32_t>(file, static_cast<uint32_t>(textures.size()));
		Put<uint32_t>(file, 12 + static_cast<uint32_t>(body.size()));
		file.insert(file.end(), body.begin(), body.end());
		file.insert(file.end(), directory.begin(), directory.end());
		return file;
	}

	void PutSprFrame(Bytes& out, const Bytes& indices)
	{
		Put<int32_t>(out, -(kSize / 2));
		Put<int32_t>(out, kSize / 2);
		Put<uint32_t>(out, kSize);
		Put<uint32_t>(out, kSize);
		out.insert(out.end(), indices.begin(), indices.end());
	}

	struct FrameGroup
	{
		std::vector<float> intervals;
		std::vector<Bytes> images;
	};

	Bytes BuildSpr(uint32_t texFormat, const Bytes& palette, const std::vector<Bytes>& frames, const std::vector<FrameGroup>& groups = {})
	{
		Bytes data = { 'I', 'D', 'S', 'P' };
		Put<uint32_t>(data, 2);
		Put<uint32_t>(data, 2);
		Put<uint32_t>(data, texFormat);
		Put<float>(data, static_cast<float>(std::sqrt(2.0) * kSize / 2.0));
		Put<uint32_t>(data, kSize);
		Put<uint32_t>(data, kSize);
		Put<uint32_t>(data, static_cast<uint32_t>(frames.size() + groups.size()));
		Put<float>(data, 0.0f);
		Put<uint32_t>(data, 0);
		Put<uint16_t>(data, 256);
		data.insert(data.end(), palette.begin(), palette.end());
		for (const Bytes& image : frames)
		{
			Put<uint32_t>(data, 0);
			PutSprFrame(data, image);
		}
		for (const FrameGroup& group : groups)
		{
			Put<uint32_t>(data, 1);
			Put<uint32_t>(data, static_cast<uint32_t>(group.images.size()));
			for (float interval : group.intervals)
			{
				Put<float>(data, interval);
			}
			for (const Bytes& image : group.images)
			{
				PutSprFrame(data, image);
			}
		}
		return data;
	}

	Image BrickTexture()
	{
		Image image;
		image.palette = RampPalette({ { 0, { 40, 20, 10 } }, { 127, { 170, 80, 50 } }, { 254, { 230, 200, 170 } }, { 255, { 230, 200, 170 } } });
		image.indices.resize(kSize * kSize);
		for (int y = 0; y < kSize; ++y)
		{
			for (int x = 0; x < kSize; ++x)
			{
				const int row = y / 8;
				const int shifted = x + (row % 2 ? 4 : 0);
				const bool mortar = (y % 8 == 0) || (shifted % 16 == 0);
				image.indices[y * kSize + x] = static_cast<uint8_t>(mortar ? 220 : 60 + ((x * 7 + y * 13) % 40));
			}
		}
		return image;
	}

	Image FenceTexture()
	{
		Image image;
		image.palette = RampPalette({ { 0, { 10, 40, 10 } }, { 254, { 120, 230, 120 } } });
		SetColor(image.palette, 255, 0, 0, 255);
		image.indices.resize(kSize * kSize);
		for (int y = 0; y < kSize; ++y)
		{
			for (int x = 0; x < kSize; ++x)
			{
				// Python's % is never negative
				const bool diagonalA = (x + y) % 16 < 4;
				const bool diagonalB = ((x - y) % 16 + 16) % 16 < 4;
				const bool frame = x < 4 || y < 4 || x >= kSize - 4 || y >= kSize - 4;
				image.indices[y * kSize + x] = static_cast<uint8_t>((diagonalA || diagonalB || frame) ? 100 + (x + y) % 120 : 255);
			}
		}
		return image;
	}

	Image NormalSprite()
	{
		Image image;
		image.palette = RampPalette({ { 0, { 20, 30, 160 } }, { 100, { 220, 40, 40 } }, { 200, { 250, 230, 60 } }, { 255, { 255, 255, 255 } } });
		image.indices.resize(kSize * kSize);
		for (int y = 0; y < kSize; ++y)
		{
			for (int x = 0; x < kSize; ++x)
			{
				const double d = Radial(x, y);
				image.indices[y * kSize + x] = static_cast<uint8_t>(d > 0.95 ? 0 : (static_cast<int>(d * 8) % 2 ? 100 : 200));
			}
		}
		image.indices[0] = 255;
		return image;
	}

	std::pair<std::vector<Bytes>, Bytes> AdditiveFrames()
	{
		const Bytes palette = RampPalette({ { 0, { 0, 0, 0 } }, { 160, { 255, 120, 20 } }, { 255, { 255, 255, 230 } } });
		std::vector<Bytes> frames;
		for (int f = 0; f < 4; ++f)
		{
			const double radius = 0.55 + 0.12 * f;
			Bytes indices(kSize * kSize);
			for (int y = 0; y < kSize; ++y)
			{
				for (int x = 0; x < kSize; ++x)
				{
					const double v = std::max(0.0, 1.0 - Radial(x, y) / radius);
					indices[y * kSize + x] = static_cast<uint8_t>(RoundLikePython(255 * v));
				}
			}
			frames.push_back(indices);
		}
		return { frames, palette };
	}

	Image IndexAlphaSprite()
	{
		Image image;
		image.palette.assign(256 * 3, 0);
		for (int i = 0; i < 255; ++i)
		{
			SetColor(image.palette, i, 255, 0, 0);
		}
		SetColor(image.palette, 255, 0, 220, 255);
		image.indices.resize(kSize * kSize);
		for (int y = 0; y < kSize; ++y)
		{
			for (int x = 0; x < kSize; ++x)
			{
				const double horizontal = static_cast<double>(x) / (kSize - 1);
				const double vertical = std::min(1.0, std::min(y, kSize - 1 - y) / 8.0);
				image.indices[y * kSize + x] = static_cast<uint8_t>(RoundLikePython(255 * horizontal * vertical));
			}
		}
		return image;
	}

	Image AlphaTestSprite()
	{
		Image image;
		image.palette = RampPalette({ { 0, { 120, 60, 0 } }, { 254, { 255, 230, 40 } } });
		SetColor(image.palette, 255, 0, 0, 255);
		image.indices.resize(kSize * kSize);
		for (int y = 0; y < kSize; ++y)
		{
			for (int x = 0; x < kSize; ++x)
			{
				const bool hole = std::hypot((x % 16) - 7.5, (y % 16) - 7.5) < 4.0;
				const bool inside = Radial(x, y) < 0.95;
				image.indices[y * kSize + x] = static_cast<uint8_t>((hole || !inside) ? 255 : 80 + (y * 2));
			}
		}
		return image;
	}

	// ---------------------------------------------------------------------------------------
	// Parser calls. Any exception is a failure: in the engine it would end the process.
	// ---------------------------------------------------------------------------------------

	const char* kWadTextureNames[] = { "brick", "{FENCE", "missing" };

	bool CheckTexture(const IndexedTexture8& texture, const std::string& what)
	{
		const size_t pixels = static_cast<size_t>(texture.width) * texture.height;
		bool ok = texture.width > 0 && texture.height > 0 && texture.indices.size() == pixels && texture.mipIndices.size() == 3;
		uint32_t w = texture.width;
		uint32_t h = texture.height;
		for (size_t m = 0; ok && m < texture.mipIndices.size(); ++m)
		{
			w = std::max(1u, w >> 1);
			h = std::max(1u, h >> 1);
			ok = texture.mipIndices[m].size() == static_cast<size_t>(w) * h;
		}
		if (!ok)
		{
			Fail(what + ": accepted texture has sizes that disagree with its pixel data");
		}
		return ok;
	}

	bool CheckSprite(const SpriteGS& sprite, const std::string& what)
	{
		for (const SpriteFrameGS& frame : sprite.frames)
		{
			const IndexedTexture8& texture = frame.texture;
			if (texture.width == 0 || texture.height == 0 ||
				texture.indices.size() != static_cast<size_t>(texture.width) * texture.height)
			{
				Fail(what + ": accepted sprite frame has sizes that disagree with its pixel data");
				return false;
			}
			if (!std::isfinite(frame.interval) || frame.interval <= 0.0f)
			{
				Fail(what + ": accepted sprite frame has a display time that is not a positive number");
				return false;
			}
		}
		return true;
	}

	// Returns how many of the names parsed
	int ParseWad(const Bytes& data, const std::string& what)
	{
		int parsed = 0;
		for (const char* name : kWadTextureNames)
		{
			try
			{
				IndexedTexture8 texture;
				if (Wad3_LoadTextureFromMemory(data.data(), data.size(), name, texture))
				{
					CheckTexture(texture, what + " '" + name + "'");
					++parsed;
				}
			}
			catch (const std::exception& e)
			{
				Fail(what + " '" + name + "': exception " + e.what());
			}
		}
		return parsed;
	}

	bool ParseSpr(const Bytes& data, const std::string& what, SpriteGS* outSprite = nullptr)
	{
		try
		{
			SpriteGS sprite;
			if (!ParseSprGS(data.data(), data.size(), sprite))
			{
				return false;
			}
			CheckSprite(sprite, what);
			if (outSprite)
			{
				*outSprite = std::move(sprite);
			}
			return true;
		}
		catch (const std::exception& e)
		{
			Fail(what + ": exception " + e.what());
			return false;
		}
	}

	struct TestFile
	{
		std::string name;
		Bytes data;
		bool isWad;
	};

	// ---------------------------------------------------------------------------------------
	// Test stages
	// ---------------------------------------------------------------------------------------

	void CheckValidFiles(const std::vector<TestFile>& files, const Image& brick, const Image& fence,
		const std::vector<std::pair<std::string, std::vector<Bytes>>>& expectedSprites)
	{
		for (const TestFile& file : files)
		{
			if (file.isWad)
			{
				IndexedTexture8 texture;
				if (!Wad3_LoadTextureFromMemory(file.data.data(), file.data.size(), "BRICK", texture) ||
					!CheckTexture(texture, file.name) || texture.transparentMask ||
					texture.indices != brick.indices || std::memcmp(texture.palette, brick.palette.data(), 768) != 0)
				{
					Fail(file.name + ": brick does not parse to the generated image");
				}
				if (!Wad3_LoadTextureFromMemory(file.data.data(), file.data.size(), "{fence", texture) ||
					!CheckTexture(texture, file.name) || !texture.transparentMask || texture.indices != fence.indices ||
					texture.mipIndices[0] != Downsample(fence.indices, kSize, kSize))
				{
					Fail(file.name + ": {fence does not parse to the generated image");
				}
				if (Wad3_LoadTextureFromMemory(file.data.data(), file.data.size(), "missing", texture))
				{
					Fail(file.name + ": found a texture that is not in it");
				}
				continue;
			}

			SpriteGS sprite;
			if (!ParseSpr(file.data, file.name, &sprite))
			{
				Fail(file.name + ": valid sprite rejected");
				continue;
			}
			for (const auto& [name, images] : expectedSprites)
			{
				if (name != file.name)
					continue;
				bool same = sprite.frames.size() == images.size();
				for (size_t i = 0; same && i < images.size(); ++i)
				{
					same = sprite.frames[i].texture.indices == images[i];
				}
				if (!same)
				{
					Fail(file.name + ": frames do not match the generated images");
				}
			}
			if (file.name == "test_additive.spr")
			{
				// The file stores end times 0.15, 0.30, 0.45, 0.60: each frame is shown for 0.15 s
				bool intervalsOk = sprite.frames.size() == 4;
				for (size_t i = 0; intervalsOk && i < sprite.frames.size(); ++i)
				{
					intervalsOk = std::fabs(sprite.frames[i].interval - 0.15f) < 1e-4f;
				}
				if (sprite.texFormat != SprTexFormat::Additive || !intervalsOk)
				{
					Fail(file.name + ": wrong format or frame group intervals");
				}
			}
			if (file.name == "test_indexalpha.spr" && (!sprite.frames[0].texture.indexAlpha || sprite.texFormat != SprTexFormat::IndexAlpha))
			{
				Fail(file.name + ": IndexAlpha format not reported");
			}
			if (file.name == "test_alphatest.spr" && !sprite.frames[0].texture.transparentMask)
			{
				Fail(file.name + ": AlphaTest mask not set");
			}
		}
	}

	void CompareWithPythonOutput(const std::vector<TestFile>& files, const std::string& folder)
	{
		for (const TestFile& file : files)
		{
			std::ifstream in(folder + "\\" + file.name, std::ios::binary);
			if (!in)
			{
				Fail(file.name + ": missing in " + folder);
				continue;
			}
			const Bytes onDisk((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
			if (onDisk != file.data)
			{
				Fail(file.name + ": differs from the make_test_assets.py output");
			}
			else
			{
				printf("  %-22s identical to the Python output (%zu bytes)\n", file.name.c_str(), onDisk.size());
			}
		}
	}

	void Truncations(const TestFile& file, size_t& runs)
	{
		size_t accepted = 0;
		for (size_t length = 0; length < file.data.size(); ++length)
		{
			const Bytes cut(file.data.begin(), file.data.begin() + length);
			const std::string what = file.name + " cut to " + std::to_string(length) + " bytes";
			// Every byte of these files is needed (the WAD directory is at the end), so no
			// shorter version may parse
			const bool parsed = file.isWad ? ParseWad(cut, what) > 0 : ParseSpr(cut, what);
			accepted += parsed ? 1 : 0;
			++runs;
		}
		if (accepted != 0)
		{
			Fail(file.name + ": " + std::to_string(accepted) + " truncated versions were accepted");
		}
	}

	void ByteChanges(const TestFile& file, std::mt19937& rng, int iterations, size_t& runs, size_t& accepted)
	{
		std::uniform_int_distribution<size_t> position(0, file.data.size() - 1);
		std::uniform_int_distribution<int> count(1, 8);
		std::uniform_int_distribution<int> byte(0, 255);
		std::uniform_int_distribution<int> kind(0, 3);
		for (int i = 0; i < iterations; ++i)
		{
			Bytes changed = file.data;
			const int changes = count(rng);
			for (int c = 0; c < changes; ++c)
			{
				const size_t at = position(rng);
				switch (kind(rng))
				{
				case 0: changed[at] = static_cast<uint8_t>(byte(rng)); break;
				case 1: changed[at] ^= static_cast<uint8_t>(1u << (byte(rng) & 7)); break;
				case 2: changed[at] = 0xFF; break;
				default: changed[at] = 0x00; break;
				}
			}
			const std::string what = file.name + " byte change #" + std::to_string(i);
			const bool parsed = file.isWad ? ParseWad(changed, what) > 0 : ParseSpr(changed, what);
			accepted += parsed ? 1 : 0;
			++runs;
		}
	}

	void Garbage(std::mt19937& rng, int iterations, size_t& runs, size_t& accepted)
	{
		std::uniform_int_distribution<size_t> length(0, 8192);
		std::uniform_int_distribution<int> byte(0, 255);
		for (int i = 0; i < iterations; ++i)
		{
			Bytes data(length(rng));
			for (uint8_t& b : data)
			{
				b = static_cast<uint8_t>(byte(rng));
			}
			// A third pure noise, the rest behind a valid magic (and SPR version) so the
			// parsers get past their first check
			const int variant = i % 3;
			if (variant == 1 && data.size() >= 4)
			{
				std::memcpy(data.data(), "WAD3", 4);
			}
			if (variant == 2 && data.size() >= 8)
			{
				std::memcpy(data.data(), "IDSP\x02\x00\x00\x00", 8);
			}
			const std::string what = "garbage #" + std::to_string(i);
			accepted += (ParseWad(data, what) > 0 || ParseSpr(data, what)) ? 1 : 0;
			++runs;
		}
	}

	template <typename T>
	void Poke(Bytes& data, size_t offset, T value)
	{
		std::memcpy(data.data() + offset, &value, sizeof(T));
	}

	// Two lumps with the same name: the engine's rule (shared by Wad3_LoadTextureFromMemory and
	// the WAD manager) is the first one wins, unless only a later one is a usable texture
	void DuplicateNames(const Image& first, const Image& second)
	{
		const Bytes wad = BuildWad3({ { "brick", first }, { "BRICK", second } });
		uint32_t dirOffset = 0;
		std::memcpy(&dirOffset, wad.data() + 8, sizeof(dirOffset));

		IndexedTexture8 texture;
		if (!Wad3_LoadTextureFromMemory(wad.data(), wad.size(), "brick", texture) || texture.indices != first.indices)
		{
			Fail("duplicate names: the first texture of a name should win");
		}

		// The first lump now points past the end of the file, so only the second can be read
		Bytes broken = wad;
		Poke<uint32_t>(broken, dirOffset, static_cast<uint32_t>(broken.size()) + 16u);
		if (!Wad3_LoadTextureFromMemory(broken.data(), broken.size(), "Brick", texture) || texture.indices != second.indices)
		{
			Fail("duplicate names: a broken first lump should give way to a valid later one");
		}

		// Not a texture at all (type 0x42): the later texture of the name is used as well
		Bytes notTexture = wad;
		Poke<uint8_t>(notTexture, dirOffset + 12, 0x42);
		if (!Wad3_LoadTextureFromMemory(notTexture.data(), notTexture.size(), "brick", texture) || texture.indices != second.indices)
		{
			Fail("duplicate names: a non-texture lump should give way to a later texture");
		}
	}

	// Single fields set to extreme values: the cases that random changes rarely hit exactly
	void HostileHeaders(const Bytes& wad, const Bytes& singleFrameSpr, const Bytes& groupSpr, size_t& runs, size_t& accepted)
	{
		const uint32_t extremes[] = { 0u, 1u, 0x7FFFFFFFu, 0x80000000u, 0xFFFFFFFFu, 0xFFFFFFF0u, 4096u, 4097u, 65536u };

		// SPR header fields (offsets in the packed header)
		const size_t sprFields[] = { 4, 8, 12, 20, 24, 28, 36 }; // version, type, format, maxW, maxH, numFrames, syncType
		// After the header (40 bytes) + palette count (2) + palette (768): frame type, then the frame
		const size_t frameStart = 40 + 2 + 768;
		const size_t sprFrameFields[] = { frameStart, frameStart + 4, frameStart + 8, frameStart + 12, frameStart + 16 };
		for (const Bytes* spr : { &singleFrameSpr, &groupSpr })
		{
			for (size_t field : sprFields)
			{
				for (uint32_t value : extremes)
				{
					Bytes data = *spr;
					Poke(data, field, value);
					accepted += ParseSpr(data, "spr field @" + std::to_string(field) + " = " + std::to_string(value)) ? 1 : 0;
					++runs;
				}
			}
			for (size_t field : sprFrameFields)
			{
				for (uint32_t value : extremes)
				{
					Bytes data = *spr;
					Poke(data, field, value);
					accepted += ParseSpr(data, "spr frame field @" + std::to_string(field) + " = " + std::to_string(value)) ? 1 : 0;
					++runs;
				}
			}
			for (uint16_t paletteCount : { uint16_t(0), uint16_t(1), uint16_t(257), uint16_t(0xFFFF) })
			{
				Bytes data = *spr;
				Poke(data, 40, paletteCount);
				accepted += ParseSpr(data, "spr palette count " + std::to_string(paletteCount)) ? 1 : 0;
				++runs;
			}
		}

		// WAD header, first directory entry, first miptex header
		uint32_t dirOffset = 0;
		std::memcpy(&dirOffset, wad.data() + 8, 4);
		std::vector<size_t> wadFields = { 4, 8, dirOffset, dirOffset + 4, dirOffset + 8 };
		for (size_t field = 12 + 16; field < 12 + 40; field += 4) // width, height, mipOffsets[4]
		{
			wadFields.push_back(field);
		}
		for (size_t field : wadFields)
		{
			for (uint32_t value : extremes)
			{
				Bytes data = wad;
				Poke(data, field, value);
				accepted += ParseWad(data, "wad field @" + std::to_string(field) + " = " + std::to_string(value)) > 0 ? 1 : 0;
				++runs;
			}
		}
		// Palette count of the first texture, which follows its 4 mips
		const size_t paletteCountAt = 12 + 40 + kSize * kSize * 85 / 64;
		for (uint16_t paletteCount : { uint16_t(0), uint16_t(1), uint16_t(257), uint16_t(0xFFFF) })
		{
			Bytes data = wad;
			Poke(data, paletteCountAt, paletteCount);
			accepted += ParseWad(data, "wad palette count " + std::to_string(paletteCount)) > 0 ? 1 : 0;
			++runs;
		}
	}
}

int main(int argc, char** argv)
{
#ifdef _DEBUG
	printf("ParserFuzz (Debug");
#if defined(__SANITIZE_ADDRESS__)
	printf(", AddressSanitizer");
#endif
	printf(")\n");
#else
	printf("ParserFuzz (Release)\n");
#endif

	// The same files as make_test_assets.py
	const Image brick = BrickTexture();
	const Image fence = FenceTexture();
	const Image normal = NormalSprite();
	const auto [additiveFrames, additivePalette] = AdditiveFrames();
	const Image indexAlpha = IndexAlphaSprite();
	const Image alphaTest = AlphaTestSprite();

	std::vector<TestFile> files;
	files.push_back({ "test.wad", BuildWad3({ { "brick", brick }, { "{fence", fence } }), true });
	files.push_back({ "test_normal.spr", BuildSpr(0, normal.palette, { normal.indices }), false });
	files.push_back({ "test_additive.spr", BuildSpr(1, additivePalette, {}, { { { 0.15f, 0.30f, 0.45f, 0.60f }, additiveFrames } }), false });
	files.push_back({ "test_indexalpha.spr", BuildSpr(2, indexAlpha.palette, { indexAlpha.indices }), false });
	files.push_back({ "test_alphatest.spr", BuildSpr(3, alphaTest.palette, { alphaTest.indices }), false });

	const std::vector<std::pair<std::string, std::vector<Bytes>>> expectedSprites = {
		{ "test_normal.spr", { normal.indices } },
		{ "test_additive.spr", additiveFrames },
		{ "test_indexalpha.spr", { indexAlpha.indices } },
		{ "test_alphatest.spr", { alphaTest.indices } },
	};

	printf("Valid files\n");
	CheckValidFiles(files, brick, fence, expectedSprites);
	if (argc > 1)
	{
		CompareWithPythonOutput(files, argv[1]);
	}
	printf("  %zu files checked, failures so far: %d\n", files.size(), g_failures);

	size_t truncationRuns = 0;
	for (const TestFile& file : files)
	{
		Truncations(file, truncationRuns);
	}
	printf("Truncations: %zu (every length of every file), failures so far: %d\n", truncationRuns, g_failures);

	constexpr uint32_t kSeed = 20261216u;
	constexpr int kChangesPerFile = 4000;
	std::mt19937 rng(kSeed);
	size_t changeRuns = 0;
	size_t changeAccepted = 0;
	for (const TestFile& file : files)
	{
		ByteChanges(file, rng, kChangesPerFile, changeRuns, changeAccepted);
	}
	printf("Byte changes: %zu (seed %u, 1-8 bytes each), %zu still parsed, failures so far: %d\n",
		changeRuns, kSeed, changeAccepted, g_failures);

	size_t garbageRuns = 0;
	size_t garbageAccepted = 0;
	Garbage(rng, 3000, garbageRuns, garbageAccepted);
	printf("Garbage: %zu buffers, %zu parsed, failures so far: %d\n", garbageRuns, garbageAccepted, g_failures);

	size_t hostileRuns = 0;
	size_t hostileAccepted = 0;
	HostileHeaders(files[0].data, files[1].data, files[2].data, hostileRuns, hostileAccepted);
	printf("Hostile header values: %zu, %zu parsed, failures so far: %d\n", hostileRuns, hostileAccepted, g_failures);

	DuplicateNames(brick, fence);
	printf("Duplicate lump names: failures so far: %d\n", g_failures);

	// The valid files must still parse after all of the above (no hidden state in the parsers)
	CheckValidFiles(files, brick, fence, expectedSprites);

	const size_t total = files.size() + truncationRuns + changeRuns + garbageRuns + hostileRuns;
	printf("%s: %zu parser inputs, %d failures\n", g_failures == 0 ? "PASSED" : "FAILED", total, g_failures);
	return g_failures == 0 ? 0 : 1;
}
