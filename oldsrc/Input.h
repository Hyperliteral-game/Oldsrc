#pragma once

#include <array>
#include <GLFW/glfw3.h>

class Input
{
public:
    static constexpr int MaxKeys = GLFW_KEY_LAST + 1;
    static constexpr int MaxMouseButtons = GLFW_MOUSE_BUTTON_LAST + 1;

    Input() = default;
    ~Input() = default;

    // Call once after creating the GLFWwindow
    void Init(GLFWwindow* window);

    // Call at the start of each frame before glfwPollEvents() or after frame end
    void BeginFrame();

    // Forward your GLFW callbacks here
    void OnKey(int key, int scancode, int action, int mods);
    void OnMouseButton(int button, int action, int mods);
    void OnCursorPos(double xpos, double ypos);
    void OnScroll(double xoffset, double yoffset);

    // Keyboard queries
    bool IsKeyDown(int key) const;
    bool IsKeyPressed(int key) const;   // True only on the frame pressed
    bool IsKeyReleased(int key) const;  // True only on the frame released

    // Mouse button queries
    bool IsMouseDown(int button) const;
    bool IsMousePressed(int button) const;
    bool IsMouseReleased(int button) const;

    // Cursor position and per-frame delta
    double GetMouseX() const { return m_mouseX; }
    double GetMouseY() const { return m_mouseY; }
    double GetMouseDeltaX() const { return m_mouseDeltaX; }
    double GetMouseDeltaY() const { return m_mouseDeltaY; }

    // Scroll wheel delta for the current frame
    double GetScrollX() const { return m_scrollX; }
    double GetScrollY() const { return m_scrollY; }

    // Block gameplay input queries when true (for example while the console is open)
    void SetInputBlocked(bool blocked) { m_inputBlocked = blocked; }
    bool IsInputBlocked() const { return m_inputBlocked; }

    // Optional cursor capture for free-look cameras
    void SetCursorCaptured(bool captured);
    bool IsCursorCaptured() const { return m_cursorCaptured; }

private:
    static bool IsValidKey(int key);
    static bool IsValidMouseButton(int button);

private:
    GLFWwindow* m_window = nullptr;

    std::array<bool, MaxKeys> m_keyCurrent{};
    std::array<bool, MaxKeys> m_keyPrevious{};

    std::array<bool, MaxMouseButtons> m_mouseCurrent{};
    std::array<bool, MaxMouseButtons> m_mousePrevious{};

    double m_mouseX = 0.0;
    double m_mouseY = 0.0;
    double m_lastMouseX = 0.0;
    double m_lastMouseY = 0.0;
    double m_mouseDeltaX = 0.0;
    double m_mouseDeltaY = 0.0;
    bool m_firstMouse = true;

    double m_scrollX = 0.0;
    double m_scrollY = 0.0;

    bool m_inputBlocked = false;
    bool m_cursorCaptured = false;
};