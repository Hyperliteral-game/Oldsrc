#include "api.h"
#include "AppContext.h"
#include "../oldsrc/SprGS.h"
#include "TriangleVS.h"
#include "TrianglePS.h"

#include <chrono>
#include <cstdio>
#include <vector>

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

	struct SpriteGpuFrame
	{
		ID3D11Texture2D* texture = nullptr;
		ID3D11ShaderResourceView* srv = nullptr;
		float interval = 0.1f;
	};

	ID3D11VertexShader* g_vertexShader = nullptr;
	ID3D11PixelShader* g_pixelShader = nullptr;
	ID3D11InputLayout* g_inputLayout = nullptr;
	ID3D11Buffer* g_vertexBuffer = nullptr;
	ID3D11Buffer* g_frameConstantBuffer = nullptr;
	ID3D11Buffer* g_materialConstantBuffer = nullptr;
	ID3D11SamplerState* g_samplerState = nullptr;
	ID3D11BlendState* g_blendState = nullptr;

	std::vector<SpriteGpuFrame> g_frames;
	size_t g_currentFrame = 0;
	float g_frameTimer = 0.0f;
	bool g_hasLastTime = false;
	std::chrono::steady_clock::time_point g_lastTime{};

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

	// Game messages go through the engine logger (log file, debugger, console window, in-game console)
	void GamePrint(const char* msg, SysErrCode code)
	{
		if (api && api->Print_a)
		{
			api->Print_a(msg, code);
		}
	}

	bool UploadIndexedFrame(
		ID3D11Device* device,
		const IndexedTexture8& src,
		float interval,
		SpriteGpuFrame& outFrame)
	{
		outFrame.texture = nullptr;
		outFrame.srv = nullptr;
		outFrame.interval = (interval > 0.0001f) ? interval : 0.1f;

		if (!api || !api->CreateTexture2DFromIndexed8_a)
		{
			return false;
		}

		return api->CreateTexture2DFromIndexed8_a(device, src, &outFrame.texture, &outFrame.srv);
	}
}

extern "C" DLL_EXPORT bool InitTriangle(AppContext& app)
{
	g_currentFrame = 0;
	g_frameTimer = 0.0f;
	g_hasLastTime = false;

	HRESULT hr = app.device->CreateVertexShader(
		g_TriangleVS,
		sizeof(g_TriangleVS),
		nullptr,
		&g_vertexShader
	);
	if (FAILED(hr))
	{
		GamePrint("CreateVertexShader failed", SYS_ERROR);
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
		GamePrint("CreatePixelShader failed", SYS_ERROR);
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
		GamePrint("CreateInputLayout failed", SYS_ERROR);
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
		GamePrint("CreateBuffer (vertex) failed", SYS_ERROR);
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
		GamePrint("CreateBuffer (frame constants) failed", SYS_ERROR);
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
		GamePrint("CreateBuffer (material constants) failed", SYS_ERROR);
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
		GamePrint("CreateSamplerState failed", SYS_ERROR);
		ShutdownTriangle();
		return false;
	}

	SprTexFormat texFormat = SprTexFormat::Normal;
	SpriteGS sprite;

	if (api && api->LoadSprGSFromFile_a &&
		api->LoadSprGSFromFile_a("fire.spr", sprite) && !sprite.frames.empty())
	{
		char msg[128];
		std::snprintf(msg, sizeof(msg), "Loaded fire.spr: %zu frames, fmt=%u",
			sprite.frames.size(),
			static_cast<unsigned>(sprite.texFormat));
		GamePrint(msg, SYS_OK);

		texFormat = sprite.texFormat;
		g_frames.reserve(sprite.frames.size());

		for (const auto& frame : sprite.frames)
		{
			SpriteGpuFrame gpuFrame;
			if (!UploadIndexedFrame(app.device, frame.texture, frame.interval, gpuFrame))
			{
				GamePrint("Failed uploading sprite frame", SYS_ERROR);
				ShutdownTriangle();
				return false;
			}
			g_frames.push_back(gpuFrame);
		}
	}
	else
	{
		GamePrint("fire.spr not loaded, using fallback test texture", SYS_WARNING);
		SpriteGpuFrame fallbackFrame;
		if (!UploadIndexedFrame(app.device, BuildTestIndexedTexture(), 0.25f, fallbackFrame))
		{
			GamePrint("Failed uploading fallback texture", SYS_ERROR);
			ShutdownTriangle();
			return false;
		}
		g_frames.push_back(fallbackFrame);
	}

	if (!api || !api->CreateSprGSBlendState_a ||
		!api->CreateSprGSBlendState_a(app.device, texFormat, &g_blendState))
	{
		GamePrint("CreateSprGSBlendState_a failed", SYS_ERROR);
		ShutdownTriangle();
		return false;
	}

	return true;
}

extern "C" DLL_EXPORT void RenderTriangle(AppContext& app)
{
	const auto now = std::chrono::steady_clock::now();
	float dt = 0.0f;
	if (g_hasLastTime)
	{
		dt = std::chrono::duration<float>(now - g_lastTime).count();
		if (dt > 0.25f)
		{
			dt = 0.25f; // Clamp delta after breakpoint/stall
		}
	}
	g_lastTime = now;
	g_hasLastTime = true;

	if (g_frames.size() > 1u)
	{
		g_frameTimer += dt;
		while (g_frameTimer >= g_frames[g_currentFrame].interval)
		{
			g_frameTimer -= g_frames[g_currentFrame].interval;
			g_currentFrame = (g_currentFrame + 1u) % g_frames.size();
		}
	}

	ID3D11ShaderResourceView* activeSrv = g_frames.empty() ? nullptr : g_frames[g_currentFrame].srv;

	const float clearColor[4] = { 0.12f, 0.12f, 0.14f, 1.0f };
	const float blendFactor[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
	const UINT stride = sizeof(Vertex);
	const UINT offset = 0;

	app.context->OMSetRenderTargets(1, &app.renderTargetView, nullptr);
	app.context->RSSetViewports(1, &app.viewport);
	app.context->ClearRenderTargetView(app.renderTargetView, clearColor);

	app.context->OMSetBlendState(g_blendState, blendFactor, 0xFFFFFFFFu);
	app.context->IASetInputLayout(g_inputLayout);
	app.context->IASetVertexBuffers(0, 1, &g_vertexBuffer, &stride, &offset);
	app.context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

	app.context->VSSetShader(g_vertexShader, nullptr, 0);
	app.context->VSSetConstantBuffers(0, 1, &g_frameConstantBuffer);

	app.context->PSSetShader(g_pixelShader, nullptr, 0);
	app.context->PSSetConstantBuffers(1, 1, &g_materialConstantBuffer);
	app.context->PSSetShaderResources(0, 1, &activeSrv);
	app.context->PSSetSamplers(0, 1, &g_samplerState);

	app.context->Draw(3, 0);
}

extern "C" DLL_EXPORT void ShutdownTriangle(void)
{
	for (auto& frame : g_frames)
	{
		if (frame.srv) { frame.srv->Release(); frame.srv = nullptr; }
		if (frame.texture) { frame.texture->Release(); frame.texture = nullptr; }
	}
	g_frames.clear();
	g_currentFrame = 0;
	g_frameTimer = 0.0f;
	g_hasLastTime = false;

	if (g_blendState) { g_blendState->Release(); g_blendState = nullptr; }
	if (g_samplerState) { g_samplerState->Release(); g_samplerState = nullptr; }
	if (g_materialConstantBuffer) { g_materialConstantBuffer->Release(); g_materialConstantBuffer = nullptr; }
	if (g_frameConstantBuffer) { g_frameConstantBuffer->Release(); g_frameConstantBuffer = nullptr; }
	if (g_vertexBuffer) { g_vertexBuffer->Release(); g_vertexBuffer = nullptr; }
	if (g_inputLayout) { g_inputLayout->Release(); g_inputLayout = nullptr; }
	if (g_pixelShader) { g_pixelShader->Release(); g_pixelShader = nullptr; }
	if (g_vertexShader) { g_vertexShader->Release(); g_vertexShader = nullptr; }
}