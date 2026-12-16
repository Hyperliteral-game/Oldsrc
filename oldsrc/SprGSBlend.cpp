#include "SprGS.h"

#include <d3d11.h>

bool CreateSprGSBlendState(
	ID3D11Device* device,
	SprTexFormat texFormat,
	ID3D11BlendState** outBlendState)
{
	if (!device || !outBlendState)
	{
		return false;
	}

	*outBlendState = nullptr;

	D3D11_BLEND_DESC desc = {};
	desc.AlphaToCoverageEnable = FALSE;
	desc.IndependentBlendEnable = FALSE;

	D3D11_RENDER_TARGET_BLEND_DESC& rt = desc.RenderTarget[0];
	rt.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;

	switch (texFormat)
	{
	case SprTexFormat::Additive:
		// src * 1 + dst: GoldSrc adds the full palette colour, alpha plays no part (black adds nothing)
		rt.BlendEnable = TRUE;
		rt.SrcBlend = D3D11_BLEND_ONE;
		rt.DestBlend = D3D11_BLEND_ONE;
		rt.BlendOp = D3D11_BLEND_OP_ADD;
		rt.SrcBlendAlpha = D3D11_BLEND_ONE;
		rt.DestBlendAlpha = D3D11_BLEND_ONE;
		rt.BlendOpAlpha = D3D11_BLEND_OP_ADD;
		break;

	case SprTexFormat::IndexAlpha:
		// Alpha is the palette index (see ExpandIndexedMipToRGBA), blended over the background
		rt.BlendEnable = TRUE;
		rt.SrcBlend = D3D11_BLEND_SRC_ALPHA;
		rt.DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
		rt.BlendOp = D3D11_BLEND_OP_ADD;
		rt.SrcBlendAlpha = D3D11_BLEND_ONE;
		rt.DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
		rt.BlendOpAlpha = D3D11_BLEND_OP_ADD;
		break;

	case SprTexFormat::AlphaTest:
		// Binary cutout (alpha = 0 for index 255, 255 otherwise): the pixel shader discards the
		// holes, the rest is written opaque
		rt.BlendEnable = FALSE;
		rt.SrcBlend = D3D11_BLEND_ONE;
		rt.DestBlend = D3D11_BLEND_ZERO;
		rt.BlendOp = D3D11_BLEND_OP_ADD;
		rt.SrcBlendAlpha = D3D11_BLEND_ONE;
		rt.DestBlendAlpha = D3D11_BLEND_ZERO;
		rt.BlendOpAlpha = D3D11_BLEND_OP_ADD;
		break;

	case SprTexFormat::Normal:
	default:
		rt.BlendEnable = FALSE;
		rt.SrcBlend = D3D11_BLEND_ONE;
		rt.DestBlend = D3D11_BLEND_ZERO;
		rt.BlendOp = D3D11_BLEND_OP_ADD;
		rt.SrcBlendAlpha = D3D11_BLEND_ONE;
		rt.DestBlendAlpha = D3D11_BLEND_ZERO;
		rt.BlendOpAlpha = D3D11_BLEND_OP_ADD;
		break;
	}

	const HRESULT hr = device->CreateBlendState(&desc, outBlendState);
	if (FAILED(hr) || !*outBlendState)
	{
		if (*outBlendState)
		{
			(*outBlendState)->Release();
			*outBlendState = nullptr;
		}
		return false;
	}

	return true;
}