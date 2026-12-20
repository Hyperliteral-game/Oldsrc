#include "SurfaceMaterial.h"

#include <cctype>
#include <cstring>

SurfaceMaterial SurfaceMaterial_FromTextureName(const char* textureName)
{
	if (!textureName)
		return SURFACE_CONCRETE;
	const char* name = textureName;
	// Water is not a material of its own here: its first letter would say nothing about it
	if (*name == '!')
		return SURFACE_CONCRETE;
	// Prefixes that say how a texture is drawn, not what it is: '{' cut-out, '~' lit, "+N" and
	// "+A" animation frames, "-N" random tiling
	while (*name == '{' || *name == '~')
		++name;
	if ((*name == '+' || *name == '-') && name[1] != '\0')
		name += 2;
	if (std::strncmp(name, "sky", 3) == 0)
		return SURFACE_SKY;
	switch (std::tolower(static_cast<unsigned char>(*name)))
	{
	case 'm': return SURFACE_METAL;
	case 'd': return SURFACE_DIRT;
	case 'v': return SURFACE_VENT;
	case 'g': return SURFACE_GRATE;
	case 't': return SURFACE_TILE;
	case 'w': return SURFACE_WOOD;
	case 'p': return SURFACE_COMPUTER;
	case 'y': return SURFACE_GLASS;
	case 'f': return SURFACE_FLESH;
	default: return SURFACE_CONCRETE;
	}
}

const char* SurfaceMaterial_Name(SurfaceMaterial material)
{
	switch (material)
	{
	case SURFACE_CONCRETE: return "concrete";
	case SURFACE_METAL: return "metal";
	case SURFACE_DIRT: return "dirt";
	case SURFACE_VENT: return "vent";
	case SURFACE_GRATE: return "grate";
	case SURFACE_TILE: return "tile";
	case SURFACE_WOOD: return "wood";
	case SURFACE_COMPUTER: return "computer";
	case SURFACE_GLASS: return "glass";
	case SURFACE_FLESH: return "flesh";
	case SURFACE_SKY: return "sky";
	default: return "concrete";
	}
}
