#pragma once

struct AppContext;
class Console;

// Free-flying (noclip) camera for looking around a loaded map. Positions and angles are in
// GoldSrc's coordinate system: X forward, Y left, Z up; angles are pitch (positive looks down),
// yaw (around Z, 0 looks along +X) and roll, in degrees. The origin is the eye position.
struct CameraState
{
	float origin[3] = {};
	float angles[3] = {};
};

// +forward/-forward, +back, +moveleft, +moveright, +moveup, +movedown, setpos, setang, getpos
// and the noclip_speed cvar
void Camera_RegisterCommands(Console& console);

// Call once per frame after the console. active = there is a 3D view (a map is loaded or a
// studio model is shown): then the cursor is captured
// for mouse look (while the window has focus and the console is closed) and the movement
// buttons fly the camera. Inactive, the cursor is given back.
void Camera_Update(AppContext& app, float deltaTime, bool active);

const CameraState& Camera_Get();
void Camera_Set(const float origin[3], const float angles[3]);

// Unit forward, right and up vectors for GoldSrc angles (the engine's AngleVectors)
void Camera_AngleVectors(const float angles[3], float forward[3], float right[3], float up[3]);
