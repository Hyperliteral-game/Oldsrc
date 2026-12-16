#include "Screenshot.h"
#include "AppContext.h"
#include "FileSystem.h"
#include "Log.h"

#include <cstdio>
#include <vector>

namespace
{
	bool g_requested = false;
	std::string g_requestedName;

	// Inside the game's write folder, so each mod keeps its own screenshots
	const char* kFolder = "screenshots";

	// Keeps the file inside the screenshots folder whatever the name contains.
	// Returns the path relative to the write folder.
	std::string MakePath(const std::string& requestedName)
	{
		std::string name;
		for (char c : requestedName)
		{
			const bool unsafe = c == '/' || c == '\\' || c == ':' || c == '*' || c == '?' ||
				c == '"' || c == '<' || c == '>' || c == '|' || static_cast<unsigned char>(c) < 32;
			name += unsafe ? '_' : c;
		}

		if (name.empty() || name == "." || name == "..")
		{
			for (int i = 0; i < 10000; ++i)
			{
				char numbered[32];
				snprintf(numbered, sizeof(numbered), "shot%04d", i);
				name = numbered;
				const std::filesystem::path numberedPath = FS_GetWritePath((std::string(kFolder) + "\\" + name + ".bmp").c_str());
				std::error_code ec;
				if (numberedPath.empty() || !std::filesystem::exists(numberedPath, ec))
					break;
			}
		}

		if (name.size() < 4 || _stricmp(name.c_str() + name.size() - 4, ".bmp") != 0)
		{
			name += ".bmp";
		}
		return std::string(kFolder) + "\\" + name;
	}

	bool WriteBmp(const std::filesystem::path& path, const D3D11_MAPPED_SUBRESOURCE& mapped, UINT width, UINT height, bool sourceIsBgra)
	{
		// Rows are padded to 4 bytes and stored bottom-up
		const UINT rowSize = (width * 3u + 3u) & ~3u;
		const UINT imageSize = rowSize * height;

		BITMAPFILEHEADER fileHeader = {};
		fileHeader.bfType = 0x4D42; // "BM"
		fileHeader.bfOffBits = sizeof(BITMAPFILEHEADER) + sizeof(BITMAPINFOHEADER);
		fileHeader.bfSize = fileHeader.bfOffBits + imageSize;

		BITMAPINFOHEADER infoHeader = {};
		infoHeader.biSize = sizeof(BITMAPINFOHEADER);
		infoHeader.biWidth = static_cast<LONG>(width);
		infoHeader.biHeight = static_cast<LONG>(height);
		infoHeader.biPlanes = 1;
		infoHeader.biBitCount = 24;
		infoHeader.biCompression = BI_RGB;
		infoHeader.biSizeImage = imageSize;

		FILE* file = nullptr;
		if (path.empty() || _wfopen_s(&file, path.c_str(), L"wb") != 0 || !file)
		{
			return false;
		}
		fwrite(&fileHeader, sizeof(fileHeader), 1, file);
		fwrite(&infoHeader, sizeof(infoHeader), 1, file);

		std::vector<unsigned char> row(rowSize, 0);
		const unsigned char* source = static_cast<const unsigned char*>(mapped.pData);
		for (UINT y = 0; y < height; ++y)
		{
			// The back buffer is top-down, the mapped rows are RowPitch bytes apart
			const unsigned char* sourceRow = source + static_cast<size_t>(height - 1 - y) * mapped.RowPitch;
			for (UINT x = 0; x < width; ++x)
			{
				const unsigned char* pixel = sourceRow + x * 4u;
				// BMP stores blue, green, red; alpha is dropped
				row[x * 3u + 0u] = sourceIsBgra ? pixel[0] : pixel[2];
				row[x * 3u + 1u] = pixel[1];
				row[x * 3u + 2u] = sourceIsBgra ? pixel[2] : pixel[0];
			}
			fwrite(row.data(), 1, rowSize, file);
		}

		const bool ok = ferror(file) == 0;
		fclose(file);
		return ok;
	}
}

void Screenshot_Request(const std::string& name)
{
	g_requested = true;
	g_requestedName = name;
}

void Screenshot_Shutdown()
{
	if (g_requested)
	{
		// Typically "+wait N +screenshot x +quit" while the window was minimised: no frame was
		// drawn after the request, so there was nothing to capture
		Log_Printf(LogLevel::Error, "screenshot %s was not taken: no frame was drawn before quitting (window minimised?)",
			g_requestedName.empty() ? "(unnamed)" : g_requestedName.c_str());
		g_requested = false;
	}
}

void Screenshot_CaptureIfRequested(AppContext& app)
{
	if (!g_requested)
	{
		return;
	}
	g_requested = false;

	if (!app.swapChain || !app.device || !app.context)
	{
		return;
	}

	ID3D11Texture2D* backBuffer = nullptr;
	if (FAILED(app.swapChain->GetBuffer(0, __uuidof(ID3D11Texture2D), reinterpret_cast<void**>(&backBuffer))) || !backBuffer)
	{
		Log_Write(LogLevel::Error, "screenshot: could not get the back buffer");
		return;
	}

	D3D11_TEXTURE2D_DESC desc = {};
	backBuffer->GetDesc(&desc);
	const bool isRgba = desc.Format == DXGI_FORMAT_R8G8B8A8_UNORM || desc.Format == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
	const bool isBgra = desc.Format == DXGI_FORMAT_B8G8R8A8_UNORM || desc.Format == DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
	if (!isRgba && !isBgra)
	{
		Log_Printf(LogLevel::Error, "screenshot: unsupported back buffer format %d", static_cast<int>(desc.Format));
		backBuffer->Release();
		return;
	}

	// The GPU cannot hand the back buffer to the CPU directly: copy it to a CPU-readable texture
	D3D11_TEXTURE2D_DESC stagingDesc = desc;
	stagingDesc.Usage = D3D11_USAGE_STAGING;
	stagingDesc.BindFlags = 0;
	stagingDesc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
	stagingDesc.MiscFlags = 0;
	stagingDesc.MipLevels = 1;
	stagingDesc.ArraySize = 1;

	ID3D11Texture2D* staging = nullptr;
	if (FAILED(app.device->CreateTexture2D(&stagingDesc, nullptr, &staging)) || !staging)
	{
		Log_Write(LogLevel::Error, "screenshot: could not create the staging texture");
		backBuffer->Release();
		return;
	}
	app.context->CopyResource(staging, backBuffer);
	backBuffer->Release();

	// FS_GetWritePath creates the screenshots folder when needed
	const std::filesystem::path path = FS_GetWritePath(MakePath(g_requestedName).c_str());
	const std::string shownPath = FS_DisplayPath(path);

	D3D11_MAPPED_SUBRESOURCE mapped = {};
	if (SUCCEEDED(app.context->Map(staging, 0, D3D11_MAP_READ, 0, &mapped)))
	{
		if (WriteBmp(path, mapped, desc.Width, desc.Height, isBgra))
			Log_Printf(LogLevel::Info, "Wrote %s (%ux%u)", shownPath.c_str(), desc.Width, desc.Height);
		else
			Log_Printf(LogLevel::Error, "screenshot: could not write %s", shownPath.c_str());
		app.context->Unmap(staging, 0);
	}
	else
	{
		Log_Write(LogLevel::Error, "screenshot: could not read the staging texture");
	}
	staging->Release();
}
