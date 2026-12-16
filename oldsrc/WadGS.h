#pragma once

#include "Texture.h"

bool LoadWad3TextureByName(
	const char* wadPath,
	const char* textureName,
	IndexedTexture8& outTexture);