#include "Tga.h"

#include <cstring>

namespace
{
	constexpr size_t kHeaderSize = 18;
	constexpr uint8_t kTypeTrueColor = 2;
	constexpr uint8_t kTypeTrueColorRle = 10;
	// Image descriptor bits
	constexpr uint8_t kAlphaBitsMask = 0x0F;
	constexpr uint8_t kRightToLeft = 0x10;
	constexpr uint8_t kTopToBottom = 0x20;

	uint16_t ReadU16(const uint8_t* p)
	{
		return static_cast<uint16_t>(p[0] | (p[1] << 8));
	}
}

bool Tga_Decode(const uint8_t* data, size_t size, TgaImage& out)
{
	out = TgaImage();
	if (!data || size < kHeaderSize)
	{
		return false;
	}
	const uint8_t idLength = data[0];
	const uint8_t colorMapType = data[1];
	const uint8_t imageType = data[2];
	const uint16_t colorMapLength = ReadU16(data + 5);
	const uint8_t colorMapEntryBits = data[7];
	const uint32_t width = ReadU16(data + 12);
	const uint32_t height = ReadU16(data + 14);
	const uint8_t bitsPerPixel = data[16];
	const uint8_t descriptor = data[17];

	if ((imageType != kTypeTrueColor && imageType != kTypeTrueColorRle) || colorMapType > 1 ||
		(bitsPerPixel != 24 && bitsPerPixel != 32) || width == 0 || height == 0 ||
		width > TGA_MAX_SIZE || height > TGA_MAX_SIZE)
	{
		return false;
	}

	// A true colour image may still carry a colour map; it is unused and skipped
	size_t offset = kHeaderSize + idLength;
	if (colorMapType == 1)
	{
		offset += static_cast<size_t>(colorMapLength) * ((colorMapEntryBits + 7u) / 8u);
	}
	if (offset > size)
	{
		return false;
	}

	const size_t bytesPerPixel = bitsPerPixel / 8u;
	const size_t pixelCount = static_cast<size_t>(width) * height;
	const size_t available = size - offset;
	// Checked before allocating: uncompressed data needs every pixel, and a run-length packet
	// covers at most 128 pixels with a header byte and at least one pixel value
	const size_t minimumBytes = imageType == kTypeTrueColor
		? pixelCount * bytesPerPixel
		: ((pixelCount + 127) / 128) * (1 + bytesPerPixel);
	if (available < minimumBytes)
	{
		return false;
	}

	// Pixels in file order, still BGR(A)
	std::vector<uint8_t> pixels(pixelCount * bytesPerPixel);
	const uint8_t* source = data + offset;
	if (imageType == kTypeTrueColor)
	{
		memcpy(pixels.data(), source, pixels.size());
	}
	else
	{
		size_t read = 0;
		size_t written = 0;
		// Packets may run across scanlines, as the original format allows
		while (written < pixelCount)
		{
			if (read >= available)
			{
				return false;
			}
			const uint8_t packet = source[read++];
			const size_t count = static_cast<size_t>(packet & 0x7F) + 1;
			if (count > pixelCount - written)
			{
				return false;
			}
			if (packet & 0x80)
			{
				if (available - read < bytesPerPixel)
				{
					return false;
				}
				for (size_t i = 0; i < count; ++i)
				{
					memcpy(pixels.data() + (written + i) * bytesPerPixel, source + read, bytesPerPixel);
				}
				read += bytesPerPixel;
			}
			else
			{
				const size_t bytes = count * bytesPerPixel;
				if (available - read < bytes)
				{
					return false;
				}
				memcpy(pixels.data() + written * bytesPerPixel, source + read, bytes);
				read += bytes;
			}
			written += count;
		}
	}

	const bool hasAlpha = bitsPerPixel == 32 && (descriptor & kAlphaBitsMask) != 0;
	const bool topToBottom = (descriptor & kTopToBottom) != 0;
	const bool rightToLeft = (descriptor & kRightToLeft) != 0;
	out.width = width;
	out.height = height;
	out.rgba.resize(pixelCount * 4);
	for (uint32_t row = 0; row < height; ++row)
	{
		const uint32_t destRow = topToBottom ? row : height - 1 - row;
		for (uint32_t column = 0; column < width; ++column)
		{
			const uint32_t destColumn = rightToLeft ? width - 1 - column : column;
			const uint8_t* pixel = pixels.data() + (static_cast<size_t>(row) * width + column) * bytesPerPixel;
			uint8_t* dest = out.rgba.data() + (static_cast<size_t>(destRow) * width + destColumn) * 4;
			dest[0] = pixel[2];
			dest[1] = pixel[1];
			dest[2] = pixel[0];
			dest[3] = hasAlpha ? pixel[3] : 255;
		}
	}
	return true;
}
