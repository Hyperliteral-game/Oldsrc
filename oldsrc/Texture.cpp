#include "Texture.h"

#include <algorithm>
#include <vector>

namespace
{
	void ExpandIndexedMipToRGBA(
		const uint8_t* mipIndices,
		size_t pixelCount,
		const uint8_t* palette,
		bool transparentMask,
		bool indexAlpha,
		std::vector<uint8_t>& outRgba)
	{
		outRgba.resize(pixelCount * 4u);
		for (size_t i = 0; i < pixelCount; ++i)
		{
			const uint8_t idx = mipIndices[i];
			const size_t palOffset = static_cast<size_t>(idx) * 3u;
			const size_t outOffset = i * 4u;

			if (indexAlpha)
			{
				// GoldSrc IndexAlpha sprites are a single colour (the last palette entry) and
				// the index is the coverage, so a 0..255 ramp fades smoothly into the background
				outRgba[outOffset + 0] = palette[255 * 3 + 0];
				outRgba[outOffset + 1] = palette[255 * 3 + 1];
				outRgba[outOffset + 2] = palette[255 * 3 + 2];
				outRgba[outOffset + 3] = idx;
			}
			else
			{
				outRgba[outOffset + 0] = palette[palOffset + 0];
				outRgba[outOffset + 1] = palette[palOffset + 1];
				outRgba[outOffset + 2] = palette[palOffset + 2];
				outRgba[outOffset + 3] = (transparentMask && idx == 255u) ? 0u : 255u;
			}

			// Fully transparent texels become black: their palette colour (blue for '{'
			// textures) would otherwise bleed into neighbours under linear filtering, and
			// black is also what premultiplied-alpha blending expects
			if (outRgba[outOffset + 3] == 0u)
			{
				outRgba[outOffset + 0] = 0u;
				outRgba[outOffset + 1] = 0u;
				outRgba[outOffset + 2] = 0u;
			}
		}
	}
}

bool CreateTexture2DFromRGBA8(
	ID3D11Device* device,
	uint32_t width,
	uint32_t height,
	const uint8_t* rgbaPixels,
	ID3D11Texture2D** outTexture,
	ID3D11ShaderResourceView** outSrv)
{
	if (!device || !rgbaPixels || !outTexture || !outSrv || width == 0 || height == 0)
	{
		return false;
	}

	*outTexture = nullptr;
	*outSrv = nullptr;

	D3D11_TEXTURE2D_DESC desc = {};
	desc.Width = width;
	desc.Height = height;
	desc.MipLevels = 1;
	desc.ArraySize = 1;
	desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
	desc.SampleDesc.Count = 1;
	desc.SampleDesc.Quality = 0;
	desc.Usage = D3D11_USAGE_IMMUTABLE;
	desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;

	D3D11_SUBRESOURCE_DATA initData = {};
	initData.pSysMem = rgbaPixels;
	initData.SysMemPitch = width * 4u;

	HRESULT hr = device->CreateTexture2D(&desc, &initData, outTexture);
	if (FAILED(hr) || !*outTexture)
	{
		if (*outTexture) { (*outTexture)->Release(); *outTexture = nullptr; }
		return false;
	}

	hr = device->CreateShaderResourceView(*outTexture, nullptr, outSrv);
	if (FAILED(hr) || !*outSrv)
	{
		(*outTexture)->Release();
		*outTexture = nullptr;
		*outSrv = nullptr;
		return false;
	}

	return true;
}

bool CreateTexture2DFromIndexed8(
	ID3D11Device* device,
	const IndexedTexture8& src,
	ID3D11Texture2D** outTexture,
	ID3D11ShaderResourceView** outSrv)
{
	if (!device || src.width == 0 || src.height == 0 ||
		src.indices.size() < static_cast<size_t>(src.width) * src.height)
	{
		return false;
	}

	const size_t pixelCount = static_cast<size_t>(src.width) * src.height;
	std::vector<uint8_t> rgba;
	ExpandIndexedMipToRGBA(src.indices.data(), pixelCount, src.palette, src.transparentMask, src.indexAlpha, rgba);

	return CreateTexture2DFromRGBA8(device, src.width, src.height, rgba.data(), outTexture, outSrv);
}

bool CreateTexture2DWithMipsFromRGBA8(
	ID3D11Device* device,
	uint32_t width,
	uint32_t height,
	const std::vector<std::vector<uint8_t>>& rgbaMips,
	ID3D11Texture2D** outTexture,
	ID3D11ShaderResourceView** outSrv)
{
	if (!device || !outTexture || !outSrv || width == 0 || height == 0 || rgbaMips.empty())
	{
		return false;
	}

	*outTexture = nullptr;
	*outSrv = nullptr;

	const UINT mipCount = static_cast<UINT>(rgbaMips.size());
	std::vector<D3D11_SUBRESOURCE_DATA> subresources(mipCount);

	uint32_t mipW = width;
	uint32_t mipH = height;
	for (UINT level = 0; level < mipCount; ++level)
	{
		const size_t expectedBytes = static_cast<size_t>(mipW) * mipH * 4u;
		if (rgbaMips[level].size() < expectedBytes)
		{
			return false;
		}

		subresources[level].pSysMem = rgbaMips[level].data();
		subresources[level].SysMemPitch = mipW * 4u;
		subresources[level].SysMemSlicePitch = 0;

		mipW = std::max<uint32_t>(1u, mipW >> 1);
		mipH = std::max<uint32_t>(1u, mipH >> 1);
	}

	D3D11_TEXTURE2D_DESC desc = {};
	desc.Width = width;
	desc.Height = height;
	desc.MipLevels = mipCount;
	desc.ArraySize = 1;
	desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
	desc.SampleDesc.Count = 1;
	desc.SampleDesc.Quality = 0;
	desc.Usage = D3D11_USAGE_IMMUTABLE;
	desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;

	HRESULT hr = device->CreateTexture2D(&desc, subresources.data(), outTexture);
	if (FAILED(hr) || !*outTexture)
	{
		if (*outTexture) { (*outTexture)->Release(); *outTexture = nullptr; }
		return false;
	}

	hr = device->CreateShaderResourceView(*outTexture, nullptr, outSrv);
	if (FAILED(hr) || !*outSrv)
	{
		(*outTexture)->Release();
		*outTexture = nullptr;
		*outSrv = nullptr;
		return false;
	}

	return true;
}

bool CreateTexture2DWithMipsFromIndexed8(
	ID3D11Device* device,
	const IndexedTexture8& src,
	ID3D11Texture2D** outTexture,
	ID3D11ShaderResourceView** outSrv)
{
	if (!device || src.width == 0 || src.height == 0 ||
		src.indices.size() < static_cast<size_t>(src.width) * src.height)
	{
		return false;
	}

	// If no extra mips were populated, fall back to the single-level upload.
	if (src.mipIndices.empty())
	{
		return CreateTexture2DFromIndexed8(device, src, outTexture, outSrv);
	}

	const size_t totalMips = 1u + src.mipIndices.size();
	std::vector<std::vector<uint8_t>> rgbaMips(totalMips);

	uint32_t mipW = src.width;
	uint32_t mipH = src.height;

	// Mip 0 from primary indices buffer
	ExpandIndexedMipToRGBA(
		src.indices.data(),
		static_cast<size_t>(mipW) * mipH,
		src.palette,
		src.transparentMask,
		src.indexAlpha,
		rgbaMips[0]);

	for (size_t i = 0; i < src.mipIndices.size(); ++i)
	{
		mipW = std::max<uint32_t>(1u, mipW >> 1);
		mipH = std::max<uint32_t>(1u, mipH >> 1);
		const size_t mipPixels = static_cast<size_t>(mipW) * mipH;
		if (src.mipIndices[i].size() < mipPixels)
		{
			return false;
		}
		ExpandIndexedMipToRGBA(
			src.mipIndices[i].data(),
			mipPixels,
			src.palette,
			src.transparentMask,
			src.indexAlpha,
			rgbaMips[i + 1u]);
	}

	return CreateTexture2DWithMipsFromRGBA8(device, src.width, src.height, rgbaMips, outTexture, outSrv);
}