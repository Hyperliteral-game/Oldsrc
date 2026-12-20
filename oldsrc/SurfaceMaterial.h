#pragma once

#include <api.h>

// What a surface is made of, from the name of its texture (see SurfaceMaterial in api.h)
SurfaceMaterial SurfaceMaterial_FromTextureName(const char* textureName);

// A short lower-case name for logs and file names ("metal")
const char* SurfaceMaterial_Name(SurfaceMaterial material);
