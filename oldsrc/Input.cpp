#include "Input.h"

#include <algorithm>

void Input::Init(GLFWwindow* window)
{
    m_window = window;
    m_keyCurrent.fill(false);
    m_keyPrevious.fill(false);
    m_mouseCurrent.fill(false);
    m_mousePrevious.fill(false);
    m_firstMouse = true;

    if (m_window)
    {
        glfwGetCursorPos(m_window, &m_mouseX, &m_mouseY);
        m_lastMouseX = m_mouseX;
        m_lastMouseY = m_mouseY;
        m_firstMouse = false;
    }
}

void Input::BeginFrame()
{
    m_keyPrevious = m_keyCurrent;
    m_mousePrevious = m_mouseCurrent;

    m_mouseDeltaX = 0.0;
    m_mouseDeltaY = 0.0;
    m_scrollX = 0.0;
    m_scrollY = 0.0;
}

void Input::OnKey(int key, int /*scancode*/, int action, int /*mods*/)
{
    if (!IsValidKey(key))
        return;

    if (action == GLFW_PRESS)
    {
        m_keyCurrent[key] = true;
    }
    else if (action == GLFW_RELEASE)
    {
        m_keyCurrent[key] = false;
    }
}

void Input::OnMouseButton(int button, int action, int /*mods*/)
{
    if (!IsValidMouseButton(button))
        return;

    if (action == GLFW_PRESS)
    {
        m_mouseCurrent[button] = true;
    }
    else if (action == GLFW_RELEASE)
    {
        m_mouseCurrent[button] = false;
    }
}

void Input::OnCursorPos(double xpos, double ypos)
{
    m_mouseX = xpos;
    m_mouseY = ypos;

    if (m_firstMouse)
    {
        m_lastMouseX = xpos;
        m_lastMouseY = ypos;
        m_firstMouse = false;
    }

    m_mouseDeltaX += m_mouseX - m_lastMouseX;
    m_mouseDeltaY += m_mouseY - m_lastMouseY;

    m_lastMouseX = m_mouseX;
    m_lastMouseY = m_mouseY;
}

void Input::OnScroll(double xoffset, double yoffset)
{
    m_scrollX += xoffset;
    m_scrollY += yoffset;
}

bool Input::IsKeyDown(int key) const
{
    if (m_inputBlocked || !IsValidKey(key))
        return false;

    return m_keyCurrent[key];
}

bool Input::IsKeyPressed(int key) const
{
    if (m_inputBlocked || !IsValidKey(key))
        return false;

    return m_keyCurrent[key] && !m_keyPrevious[key];
}

bool Input::IsKeyReleased(int key) const
{
    if (m_inputBlocked || !IsValidKey(key))
        return false;

    return !m_keyCurrent[key] && m_keyPrevious[key];
}

bool Input::IsMouseDown(int button) const
{
    if (m_inputBlocked || !IsValidMouseButton(button))
        return false;

    return m_mouseCurrent[button];
}

bool Input::IsMousePressed(int button) const
{
    if (m_inputBlocked || !IsValidMouseButton(button))
        return false;

    return m_mouseCurrent[button] && !m_mousePrevious[button];
}

bool Input::IsMouseReleased(int button) const
{
    if (m_inputBlocked || !IsValidMouseButton(button))
        return false;

    return !m_mouseCurrent[button] && m_mousePrevious[button];
}

void Input::SetCursorCaptured(bool captured)
{
    m_cursorCaptured = captured;
    m_firstMouse = true;

    if (m_window)
    {
        glfwSetInputMode(
            m_window,
            GLFW_CURSOR,
            m_cursorCaptured ? GLFW_CURSOR_DISABLED : GLFW_CURSOR_NORMAL);
    }
}

bool Input::IsValidKey(int key)
{
    return key >= 0 && key < MaxKeys;
}

bool Input::IsValidMouseButton(int button)
{
    return button >= 0 && button < MaxMouseButtons;
}