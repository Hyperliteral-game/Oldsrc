#include "api.h"
#include "AppContext.h"
#include "Texture.h"
#include "TriangleVS.h"
#include "TrianglePS.h"

extern "C" {
DLL_EXPORT bool InitTriangle(AppContext& app);
DLL_EXPORT void RenderTriangle(AppContext& app);
DLL_EXPORT void ShutdownTriangle(void);
}


namespace
{
	struct Vertex
	{
		float pos[2];
		float color[4];
		float uv[2];
	};

	struct FrameConstants
	{
		float transform[16];
	};

	struct MaterialConstants
	{
		float tint[4];
	};

	ID3D11VertexShader* g_vertexShader = nullptr;
	ID3D11PixelShader* g_pixelShader = nullptr;
	ID3D11InputLayout* g_inputLayout = nullptr;
	ID3D11Buffer* g_vertexBuffer = nullptr;
	ID3D11Buffer* g_frameConstantBuffer = nullptr;
	ID3D11Buffer* g_materialConstantBuffer = nullptr;
	ID3D11Texture2D* g_texture = nullptr;
	ID3D11ShaderResourceView* g_textureSrv = nullptr;
	ID3D11SamplerState* g_samplerState = nullptr;

	IndexedTexture8 BuildTestIndexedTexture()
	{
		IndexedTexture8 tex;
		tex.width = 64;
		tex.height = 64;
		tex.transparentMask = false;
		tex.indices.resize(static_cast<size_t>(tex.width) * tex.height);

		// Index 0 = warm GoldSrc-style stone gray, Index 1 = rust orange
		tex.palette[0 * 3 + 0] = 138; tex.palette[0 * 3 + 1] = 134; tex.palette[0 * 3 + 2] = 126;
		tex.palette[1 * 3 + 0] = 196; tex.palette[1 * 3 + 1] = 112; tex.palette[1 * 3 + 2] = 54;

		for (uint32_t y = 0; y < tex.height; ++y)
		{
			for (uint32_t x = 0; x < tex.width; ++x)
			{
				const uint8_t cell = ((x / 8u) + (y / 8u)) & 1u;
				tex.indices[static_cast<size_t>(y) * tex.width + x] = cell;
			}
		}

		return tex;
	}
}

extern "C" DLL_EXPORT bool InitTriangle(AppContext& app)
{
	HRESULT hr = app.device->CreateVertexShader(
		g_TriangleVS,
		sizeof(g_TriangleVS),
		nullptr,
		&g_vertexShader
	);
	if (FAILED(hr))
	{
		OutputDebugStringA("[OldSrc] CreateVertexShader failed\n");
	    ShutdownTriangle();
		return false;
	}

	hr = app.device->CreatePixelShader(
		g_TrianglePS,
		sizeof(g_TrianglePS),
		nullptr,
		&g_pixelShader
	);
	if (FAILED(hr))
	{
		OutputDebugStringA("[OldSrc] CreatePixelShader failed\n");
		ShutdownTriangle();
		return false;
	}

	D3D11_INPUT_ELEMENT_DESC inputLayoutDesc[] =
	{
		{ "POSITION", 0, DXGI_FORMAT_R32G32_FLOAT,       0, 0,                            D3D11_INPUT_PER_VERTEX_DATA, 0 },
		{ "COLOR",    0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, D3D11_APPEND_ALIGNED_ELEMENT, D3D11_INPUT_PER_VERTEX_DATA, 0 },
		{ "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT,       0, D3D11_APPEND_ALIGNED_ELEMENT, D3D11_INPUT_PER_VERTEX_DATA, 0 },
	};

	hr = app.device->CreateInputLayout(
		inputLayoutDesc,
		_countof(inputLayoutDesc),
		g_TriangleVS,
		sizeof(g_TriangleVS),
		&g_inputLayout
	);
	if (FAILED(hr))
	{
		OutputDebugStringA("[OldSrc] CreateInputLayout failed\n");
		ShutdownTriangle();
		return false;
	}

	const Vertex vertices[3] =
	{
		{ {  0.0f,  0.5f }, { 1.0f, 1.0f, 1.0f, 1.0f }, { 0.5f, 0.0f } },
		{ {  0.5f, -0.5f }, { 1.0f, 1.0f, 1.0f, 1.0f }, { 1.0f, 1.0f } },
		{ { -0.5f, -0.5f }, { 1.0f, 1.0f, 1.0f, 1.0f }, { 0.0f, 1.0f } },
	};

	D3D11_BUFFER_DESC vbDesc = {};
	vbDesc.ByteWidth = sizeof(vertices);
	vbDesc.Usage = D3D11_USAGE_IMMUTABLE;
	vbDesc.BindFlags = D3D11_BIND_VERTEX_BUFFER;

	D3D11_SUBRESOURCE_DATA vbData = {};
	vbData.pSysMem = vertices;

	hr = app.device->CreateBuffer(&vbDesc, &vbData, &g_vertexBuffer);
	if (FAILED(hr))
	{
		OutputDebugStringA("[OldSrc] CreateBuffer (vertex) failed\n");
		ShutdownTriangle();
		return false;
	}

	const FrameConstants frameConstants =
	{
		{
			1.0f, 0.0f, 0.0f, 0.0f,
			0.0f, 1.0f, 0.0f, 0.0f,
			0.0f, 0.0f, 1.0f, 0.0f,
			0.0f, 0.0f, 0.0f, 1.0f,
		}
	};

	D3D11_BUFFER_DESC cb0Desc = {};
	cb0Desc.ByteWidth = sizeof(FrameConstants);
	cb0Desc.Usage = D3D11_USAGE_DEFAULT;
	cb0Desc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;

	D3D11_SUBRESOURCE_DATA cb0Data = {};
	cb0Data.pSysMem = &frameConstants;

	hr = app.device->CreateBuffer(&cb0Desc, &cb0Data, &g_frameConstantBuffer);
	if (FAILED(hr))
	{
		OutputDebugStringA("[OldSrc] CreateBuffer (frame constants) failed\n");
		ShutdownTriangle();
		return false;
	}

	const MaterialConstants materialConstants =
	{
		{ 1.0f, 1.0f, 1.0f, 1.0f }
	};

	D3D11_BUFFER_DESC cb1Desc = {};
	cb1Desc.ByteWidth = sizeof(MaterialConstants);
	cb1Desc.Usage = D3D11_USAGE_DEFAULT;
	cb1Desc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;

	D3D11_SUBRESOURCE_DATA cb1Data = {};
	cb1Data.pSysMem = &materialConstants;

	hr = app.device->CreateBuffer(&cb1Desc, &cb1Data, &g_materialConstantBuffer);
	if (FAILED(hr))
	{
		OutputDebugStringA("[OldSrc] CreateBuffer (material constants) failed\n");
		ShutdownTriangle();
		return false;
	}

	D3D11_SAMPLER_DESC sampDesc = {};
	sampDesc.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT; // Crisp pixel sampling for retro textures
	sampDesc.AddressU = D3D11_TEXTURE_ADDRESS_WRAP;
	sampDesc.AddressV = D3D11_TEXTURE_ADDRESS_WRAP;
	sampDesc.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
	sampDesc.ComparisonFunc = D3D11_COMPARISON_NEVER;
	sampDesc.MaxLOD = D3D11_FLOAT32_MAX;

	hr = app.device->CreateSamplerState(&sampDesc, &g_samplerState);
	if (FAILED(hr))
	{
		OutputDebugStringA("[OldSrc] CreateSamplerState failed\n");
		ShutdownTriangle();
		return false;
	}

	IndexedTexture8 texData;

	if (api && api->LoadWad3TextureByName_a &&
		api->LoadWad3TextureByName_a("halflife.wad", "C1A0_LABFLR", texData))
	{
		OutputDebugStringA("[OldSrc] Loaded named texture from halflife.wad\n");
	}
	else
	{
		OutputDebugStringA("[OldSrc] Using fallback test texture\n");
		texData = BuildTestIndexedTexture();
	}

	if (!api || !api->CreateTexture2DFromIndexed8_a(app.device, texData, &g_texture, &g_textureSrv))
	{
		ShutdownTriangle();
		return false;
	}

	return true;
}

extern "C" extern "C" DLL_EXPORT void RenderTriangle(AppContext& app)
{
	const float white[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
	const UINT stride = sizeof(Vertex);
	const UINT offset = 0;

	app.context->OMSetRenderTargets(1, &app.renderTargetView, nullptr);
	app.context->RSSetViewports(1, &app.viewport);
	app.context->ClearRenderTargetView(app.renderTargetView, white);

	app.context->IASetInputLayout(g_inputLayout);
	app.context->IASetVertexBuffers(0, 1, &g_vertexBuffer, &stride, &offset);
	app.context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

	app.context->VSSetShader(g_vertexShader, nullptr, 0);
	app.context->VSSetConstantBuffers(0, 1, &g_frameConstantBuffer);

	app.context->PSSetShader(g_pixelShader, nullptr, 0);
	app.context->PSSetConstantBuffers(1, 1, &g_materialConstantBuffer);
	app.context->PSSetShaderResources(0, 1, &g_textureSrv);
	app.context->PSSetSamplers(0, 1, &g_samplerState);

	app.context->Draw(3, 0);
}

extern "C" extern "C" DLL_EXPORT void ShutdownTriangle(void)
{
	if (g_samplerState) { g_samplerState->Release(); g_samplerState = nullptr; }
	if (g_textureSrv) { g_textureSrv->Release(); g_textureSrv = nullptr; }
	if (g_texture) { g_texture->Release(); g_texture = nullptr; }
	if (g_materialConstantBuffer) { g_materialConstantBuffer->Release(); g_materialConstantBuffer = nullptr; }
	if (g_frameConstantBuffer) { g_frameConstantBuffer->Release(); g_frameConstantBuffer = nullptr; }
	if (g_vertexBuffer) { g_vertexBuffer->Release(); g_vertexBuffer = nullptr; }
	if (g_inputLayout) { g_inputLayout->Release(); g_inputLayout = nullptr; }
	if (g_pixelShader) { g_pixelShader->Release(); g_pixelShader = nullptr; }
	if (g_vertexShader) { g_vertexShader->Release(); g_vertexShader = nullptr; }
}