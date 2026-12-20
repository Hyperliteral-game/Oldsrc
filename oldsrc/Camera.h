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

// +forward/-forward, +back, +moveleft, +moveright, +moveup, +movedown, +jump, +duck, +speed,
// setpos, setang, getpos and the noclip_speed cvar
void Camera_RegisterCommands(Console& console);

// Call once per frame after the console. active = there is a 3D view (a map is loaded or a
// studio model is shown): then the cursor is captured
// for mouse look (while the window has focus and the console is closed). fly = the movement
// buttons fly the camera (noclip); otherwise only the view turns and the player module moves
// the camera with the player. Inactive, the cursor is given back.
void Camera_Update(AppContext& app, float deltaTime, bool active, bool fly);

const CameraState& Camera_Get();
// Puts the camera somewhere new (map start, setpos, setang): counts as a teleport, which the
// walking player follows
void Camera_Set(const float origin[3], const float angles[3]);
// Moves the eye without counting as a teleport: the player module following its player
void Camera_SetOrigin(const float origin[3]);
// Turns the view about the vertical without counting as a teleport: a turning mover carrying
// the player turns its view with it
void Camera_AddYaw(float degrees);
// Tilts the view about its forward axis without counting as a teleport (the player's death view)
void Camera_SetRoll(float degrees);
// Goes up by one with every Camera_Set, so a module that follows the camera notices teleports
unsigned Camera_GetTeleportCount();

// The movement buttons held now. They live with the camera because the free camera had them
// first; the walking player reads them from here.
struct CameraButtons
{
	bool forward = false;
	bool back = false;
	bool moveLeft = false;
	bool moveRight = false;
	bool moveUp = false;
	bool moveDown = false;
	bool jump = false;
	bool duck = false;
	bool speed = false; // +speed: walk slowly
};
CameraButtons Camera_GetButtons();

// Unit forward, right and up vectors for GoldSrc angles (the engine's AngleVectors)
void Camera_AngleVectors(const float angles[3], float forward[3], float right[3], float up[3]);
