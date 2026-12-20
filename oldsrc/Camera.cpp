#include "Camera.h"
#include "AppContext.h"
#include "Console.h"
#include "Cvar.h"
#include "Log.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace
{
	constexpr float kPi = 3.14159265358979f;
	// GoldSrc's m_pitch / m_yaw: degrees per mouse count at sensitivity 1
	constexpr float kMouseDegreesPerCount = 0.022f;
	// Looking straight up or down makes yaw meaningless; GoldSrc stops just short as well
	constexpr float kMaxPitch = 89.0f;

	// A movement button, as GoldSrc's kbutton_t: two keys may hold it, so releasing one of them
	// does not stop the movement while the other is still down
	struct Button
	{
		int down = 0;
	};

	enum ButtonIndex
	{
		kForward,
		kBack,
		kMoveLeft,
		kMoveRight,
		kMoveUp,
		kMoveDown,
		kJump,
		kDuck,
		kSpeed,
		kButtonCount
	};

	CameraState g_camera;
	unsigned g_teleportCount = 0;
	Button g_buttons[kButtonCount];
	const Cvar* g_speed = nullptr;
	const Cvar* g_sensitivity = nullptr;

	float WrapYaw(float yaw)
	{
		yaw = std::fmod(yaw, 360.0f);
		if (yaw > 180.0f)
			yaw -= 360.0f;
		else if (yaw <= -180.0f)
			yaw += 360.0f;
		return yaw;
	}

	float ButtonValue(ButtonIndex index)
	{
		return g_buttons[index].down > 0 ? 1.0f : 0.0f;
	}

	void RegisterButton(Console& console, const char* name, ButtonIndex index, const char* description)
	{
		const std::string base(name);
		console.RegisterCommand("+" + base, [index](const std::vector<std::string>&)
			{
				g_buttons[index].down = (std::min)(g_buttons[index].down + 1, 2);
			}, description);
		console.RegisterCommand("-" + base, [index](const std::vector<std::string>&)
			{
				g_buttons[index].down = (std::max)(g_buttons[index].down - 1, 0);
			}, std::string("Stop ") + description);
	}

	void SetAngles(const float angles[3])
	{
		g_camera.angles[0] = std::clamp(angles[0], -kMaxPitch, kMaxPitch);
		g_camera.angles[1] = WrapYaw(angles[1]);
		g_camera.angles[2] = angles[2];
	}

	bool ParseVector(const std::vector<std::string>& args, float out[3], size_t required)
	{
		if (args.size() < 1 + required)
		{
			return false;
		}
		for (size_t i = 0; i < 3 && i + 1 < args.size(); ++i)
		{
			char* end = nullptr;
			const float value = std::strtof(args[i + 1].c_str(), &end);
			if (end == args[i + 1].c_str() || !std::isfinite(value))
			{
				return false;
			}
			out[i] = value;
		}
		return true;
	}
}

void Camera_AngleVectors(const float angles[3], float forward[3], float right[3], float up[3])
{
	const float pitch = angles[0] * (kPi / 180.0f);
	const float yaw = angles[1] * (kPi / 180.0f);
	const float roll = angles[2] * (kPi / 180.0f);
	const float sp = std::sin(pitch), cp = std::cos(pitch);
	const float sy = std::sin(yaw), cy = std::cos(yaw);
	const float sr = std::sin(roll), cr = std::cos(roll);

	forward[0] = cp * cy;
	forward[1] = cp * sy;
	forward[2] = -sp;
	right[0] = -sr * sp * cy + cr * sy;
	right[1] = -sr * sp * sy - cr * cy;
	right[2] = -sr * cp;
	up[0] = cr * sp * cy + sr * sy;
	up[1] = cr * sp * sy - sr * cy;
	up[2] = cr * cp;
}

void Camera_RegisterCommands(Console& console)
{
	g_speed = Cvar_Register("noclip_speed", "400", CVAR_ARCHIVE, "Free camera speed in units per second");
	g_sensitivity = Cvar_Find("sensitivity");

	RegisterButton(console, "forward", kForward, "moving forward");
	RegisterButton(console, "back", kBack, "moving back");
	RegisterButton(console, "moveleft", kMoveLeft, "moving left");
	RegisterButton(console, "moveright", kMoveRight, "moving right");
	RegisterButton(console, "moveup", kMoveUp, "moving up");
	RegisterButton(console, "movedown", kMoveDown, "moving down");
	RegisterButton(console, "jump", kJump, "jumping (flying up in noclip)");
	RegisterButton(console, "duck", kDuck, "crouching (flying down in noclip)");
	RegisterButton(console, "speed", kSpeed, "walking slowly");

	// Plain commands, not cheats: there is no server yet. They make screenshots and scripted
	// movement tests reproducible (getpos prints a line that setpos/setang take back). setpos
	// is a teleport, which a walking player follows; setang only turns the view.
	console.RegisterCommand("setpos", [](const std::vector<std::string>& args)
		{
			float origin[3] = { g_camera.origin[0], g_camera.origin[1], g_camera.origin[2] };
			if (!ParseVector(args, origin, 3))
			{
				Log_Write(LogLevel::Info, "Usage: setpos <x> <y> <z> (eye position)");
				return;
			}
			Camera_Set(origin, g_camera.angles);
		}, "Move the camera: setpos <x> <y> <z>");

	console.RegisterCommand("setang", [](const std::vector<std::string>& args)
		{
			float angles[3] = { g_camera.angles[0], g_camera.angles[1], 0.0f };
			if (!ParseVector(args, angles, 2))
			{
				Log_Write(LogLevel::Info, "Usage: setang <pitch> <yaw> [roll]");
				return;
			}
			SetAngles(angles);
		}, "Turn the camera: setang <pitch> <yaw> [roll]");

	console.RegisterCommand("getpos", [](const std::vector<std::string>&)
		{
			Log_Printf(LogLevel::Info, "setpos %.2f %.2f %.2f;setang %.2f %.2f %.2f",
				g_camera.origin[0], g_camera.origin[1], g_camera.origin[2],
				g_camera.angles[0], g_camera.angles[1], g_camera.angles[2]);
		}, "Print the camera position and angles as setpos/setang commands");
}

void Camera_Update(AppContext& app, float deltaTime, bool active, bool fly)
{
	Input* input = app.input;
	if (!input || !app.g_window)
	{
		return;
	}

	// The console gives the cursor back while it is open (see Console::SetOpen); losing focus
	// does too, so alt-tabbing away does not leave the cursor trapped
	const bool focused = glfwGetWindowAttrib(app.g_window, GLFW_FOCUSED) == GLFW_TRUE;
	const bool consoleOpen = app.console && app.console->IsOpen();
	const bool capture = active && focused && !consoleOpen;
	if (capture != input->IsCursorCaptured())
	{
		input->SetCursorCaptured(capture);
	}
	if (!active)
	{
		return;
	}

	if (capture && !input->IsInputBlocked())
	{
		const float sensitivity = g_sensitivity ? g_sensitivity->floatValue : 3.0f;
		const float scale = sensitivity * kMouseDegreesPerCount;
		g_camera.angles[1] = WrapYaw(g_camera.angles[1] - static_cast<float>(input->GetMouseDeltaX()) * scale);
		g_camera.angles[0] = std::clamp(g_camera.angles[0] + static_cast<float>(input->GetMouseDeltaY()) * scale, -kMaxPitch, kMaxPitch);
	}

	if (!fly)
	{
		return;
	}

	// Noclip flying: forward follows the view including pitch, strafing stays level, and
	// up/down move along the world Z axis. Jump and duck fly up and down too, so the keys
	// bound to them (Space and Ctrl by default) work in both modes.
	float forward[3], right[3], up[3];
	Camera_AngleVectors(g_camera.angles, forward, right, up);
	const float forwardMove = ButtonValue(kForward) - ButtonValue(kBack);
	const float sideMove = ButtonValue(kMoveRight) - ButtonValue(kMoveLeft);
	const float upMove = (std::min)(ButtonValue(kMoveUp) + ButtonValue(kJump), 1.0f) - (std::min)(ButtonValue(kMoveDown) + ButtonValue(kDuck), 1.0f);
	float wish[3] =
	{
		forward[0] * forwardMove + right[0] * sideMove,
		forward[1] * forwardMove + right[1] * sideMove,
		forward[2] * forwardMove + right[2] * sideMove + upMove,
	};
	const float length = std::sqrt(wish[0] * wish[0] + wish[1] * wish[1] + wish[2] * wish[2]);
	if (length > 0.0f)
	{
		// Normalised, so a diagonal is not faster than a straight line
		const float speed = g_speed ? (std::max)(g_speed->floatValue, 0.0f) : 400.0f;
		const float step = speed * deltaTime / length;
		for (int i = 0; i < 3; ++i)
		{
			g_camera.origin[i] += wish[i] * step;
		}
	}
}

const CameraState& Camera_Get()
{
	return g_camera;
}

void Camera_Set(const float origin[3], const float angles[3])
{
	++g_teleportCount;
	for (int i = 0; i < 3; ++i)
	{
		g_camera.origin[i] = origin[i];
	}
	SetAngles(angles);
}

void Camera_SetOrigin(const float origin[3])
{
	for (int i = 0; i < 3; ++i)
	{
		g_camera.origin[i] = origin[i];
	}
}

void Camera_SetRoll(float degrees)
{
	if (std::isfinite(degrees))
	{
		g_camera.angles[2] = degrees;
	}
}

void Camera_AddYaw(float degrees)
{
	if (std::isfinite(degrees))
	{
		g_camera.angles[1] = WrapYaw(g_camera.angles[1] + degrees);
	}
}

unsigned Camera_GetTeleportCount()
{
	return g_teleportCount;
}

CameraButtons Camera_GetButtons()
{
	CameraButtons buttons;
	buttons.forward = g_buttons[kForward].down > 0;
	buttons.back = g_buttons[kBack].down > 0;
	buttons.moveLeft = g_buttons[kMoveLeft].down > 0;
	buttons.moveRight = g_buttons[kMoveRight].down > 0;
	buttons.moveUp = g_buttons[kMoveUp].down > 0;
	buttons.moveDown = g_buttons[kMoveDown].down > 0;
	buttons.jump = g_buttons[kJump].down > 0;
	buttons.duck = g_buttons[kDuck].down > 0;
	buttons.speed = g_buttons[kSpeed].down > 0;
	return buttons;
}
