#pragma once

struct AppContext;
struct CameraState;
struct MapData;

// Draws the loaded map in 3D: the world through its PVS and the view frustum, then its brush
// entities. Owns its own D3D11 objects and the depth buffer; the 2D layer and the console are
// drawn on top afterwards. Cvars: fov, r_novis, r_speeds, r_lightmap.
bool MapRender_Init(AppContext& app);
void MapRender_Shutdown();

// Builds textures, the lightmap atlas and the vertex buffer for a map (WADs already mounted).
// The map data must stay alive until MapRender_Unload.
bool MapRender_Load(const MapData& map);
void MapRender_Unload();

// Draws the map from the camera, if one is loaded, into the back buffer, with the studio models
// (see StudioModel.h) between its opaque and translucent brushes. Without a map only the models
// are drawn. time drives the light styles and the model animations. Leaves the back buffer
// bound without depth, ready for 2D drawing.
void MapRender_Draw(const CameraState& camera, double time);

// Inside the ImGui frame: the r_speeds counters in the top-left corner when r_speeds is on
void MapRender_DrawStatsOverlay();
