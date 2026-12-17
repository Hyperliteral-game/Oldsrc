#pragma once

#include <GLFW/glfw3.h>

#include <string>

// Key codes used by bind: GLFW key codes, then the mouse buttons, then the wheel as two keys
// that are pressed and released in the same frame.
constexpr int kBindKeyMouseFirst = GLFW_KEY_LAST + 1;                             // MOUSE1 = left button
constexpr int kBindKeyWheelUp = kBindKeyMouseFirst + GLFW_MOUSE_BUTTON_LAST + 1; // MWHEELUP
constexpr int kBindKeyWheelDown = kBindKeyWheelUp + 1;                           // MWHEELDOWN

// GoldSrc-style names, case-insensitive: a-z, 0-9, F1-F12, SPACE, ENTER, UPARROW, MOUSE1, ...
// Returns -1 for an unknown name.
int KeyNames_FromName(const std::string& name);

// The canonical name for a key code (what bindlist and config.cfg use)
std::string KeyNames_ToName(int key);
