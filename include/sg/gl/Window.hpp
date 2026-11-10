// Stategine - GLFW window plus a frame-by-frame input snapshot.
#pragma once

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#include <string>

// Keep GLFW from dragging in the system GL header: its macros would collide
// with the constants in GL.hpp.
#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>

#include "sg/gl/GL.hpp"
#if defined(SG_NATIVE_GPU)
#include "sg/gl/Native.hpp"
#endif

namespace sg::gl {

// A window and its GL context, by GLFW. inline: GLFW is the project's, so
// this stays a header, built where GLFW is.
//
// `SG_WINDOW_MONITOR` says where it opens, for tests and tools run beside
// someone at work: `other` on a monitor that is not the main one, or a
// monitor's number (0 the main one) - in the middle of it, shown without
// taking the keyboard from what has it. Unset, it opens as the system likes.
//
// It is black from the moment it is shown, never white, and it answers while
// the engine works long with it waiting (gl::answer: a renderer's prepare,
// warm and bakes take its events now and then). A program's own long work
// after the window is open does the same: `pump()` now and then, or open the
// window after it.
//
// Built with SG_NATIVE_GPU, it can be drawn by Vulkan or D3D12 instead of GL
// (sg/gl/Native.hpp: SG_GPU=vulkan or d3d12); where that cannot start, GL.
class Window {
public:
    Window(int w, int h, const std::string& title) {
        if (!glfwInit()) throw std::runtime_error("glfwInit failed");
        GLFWmonitor* const on = asked_monitor();
#if defined(SG_NATIVE_GPU)
        if (const Api api = asked_api(); api != Api::gl) {
            hint(on, false);
            win_ = glfwCreateWindow(w, h, title.c_str(), nullptr, nullptr);
            glfwDefaultWindowHints();
            std::string why;
            if (win_ && start_native(api, win_, why)) {
                native_ = true;
            } else {
                std::fprintf(stderr, "stategine: %s could not start (%s); drawing with OpenGL\n", api_name(api), why.c_str());
                if (win_) glfwDestroyWindow(win_);
                win_ = nullptr;
            }
        }
#endif
        if (!native_) {
            hint(on, true);
            win_ = glfwCreateWindow(w, h, title.c_str(), nullptr, nullptr);
            glfwDefaultWindowHints();
        }
        if (!win_) {
            glfwTerminate();
            throw std::runtime_error("window creation failed (needs OpenGL 3.3)");
        }
        if (on) {
            int x = 0, y = 0, aw = 0, ah = 0;
            glfwGetMonitorWorkarea(on, &x, &y, &aw, &ah);
            glfwSetWindowPos(win_, x + std::max(0, (aw - w) / 2), y + std::max(0, (ah - h) / 2));
            glfwShowWindow(win_);
        }
        // (In step with the screen - but SG_NO_VSYNC set, as fast as it
        // draws, to see what a frame costs.)
        vsync_ = !std::getenv("SG_NO_VSYNC");
        if (!native_) {
            glfwMakeContextCurrent(win_);
            glfwSwapInterval(vsync_ ? 1 : 0);
            load(reinterpret_cast<ProcLoader>(glfwGetProcAddress));
        }
        // Black at once, both buffers, not the white of a window nobody drew.
        for (int i = 0; i < 2; ++i) {
            glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
            glClear(GL_COLOR_BUFFER_BIT);
            swap();
        }
        glfwPollEvents();
#if defined(__EMSCRIPTEN__)
        answer_hook = [] { web_breathe(); };
#else
        answer_hook = [] { glfwPollEvents(); };
#endif
        glfwGetCursorPos(win_, &mx_, &my_);
        prev_.fill(false);
        now_.fill(false);
    }

    ~Window() {
        answer_hook = nullptr;
#if defined(SG_NATIVE_GPU)
        if (native_) stop_native();
#endif
        if (win_) glfwDestroyWindow(win_);
        glfwTerminate();
    }

    Window(const Window&) = delete;
    Window& operator=(const Window&) = delete;

    bool should_close() const { return glfwWindowShouldClose(win_); }
    void close() { glfwSetWindowShouldClose(win_, 1); }
    void swap() {
#if defined(SG_NATIVE_GPU)
        if (native_) {
            present_native(vsync_);
#if defined(__EMSCRIPTEN__)
            web_frame();  // (shown when the browser has its turn: at its next frame)
#endif
            return;
        }
#endif
#if defined(__EMSCRIPTEN__)
        web_frame();  // (shown when the browser has its turn: at its next frame)
#else
        glfwSwapBuffers(win_);
#endif
    }

    int width() const {
        int w = 0, h = 0;
        glfwGetFramebufferSize(win_, &w, &h);
        return w;
    }

    int height() const {
        int w = 0, h = 0;
        glfwGetFramebufferSize(win_, &w, &h);
        return h;
    }

    float aspect() const {
        const int h = height();
        return h > 0 ? static_cast<float>(width()) / static_cast<float>(h) : 1.0f;
    }

    // Its events taken, and nothing else: for long work between frames, so
    // the window keeps answering (what gl::answer does for the engine).
    void pump() {
#if defined(__EMSCRIPTEN__)
        web_breathe();
#else
        glfwPollEvents();
#endif
    }

    // Call once per frame, before reading input.
    void poll() {
        prev_ = now_;
        glfwPollEvents();
        for (std::size_t k = 0; k < now_.size(); ++k)
            now_[k] = glfwGetKey(win_, static_cast<int>(k)) == GLFW_PRESS;
        double x = 0, y = 0;
        glfwGetCursorPos(win_, &x, &y);
        dx_ = x - mx_;
        dy_ = y - my_;
        mx_ = x;
        my_ = y;
        // The frames a capture starts or ends (and the first): the cursor's
        // jump to the middle and back is not the mouse moved - no turn.
        if (settle_ > 0) dx_ = dy_ = 0, --settle_;
    }

    bool down(int key) const { return valid(key) && now_[static_cast<std::size_t>(key)]; }

    // True only on the frame the key goes down.
    bool pressed(int key) const {
        return valid(key) && now_[static_cast<std::size_t>(key)] &&
               !prev_[static_cast<std::size_t>(key)];
    }

    double mouse_dx() const { return dx_; }
    double mouse_dy() const { return dy_; }

    // Taken (hidden, unbounded: a turn), or let go. The polls it takes for
    // the cursor's jump to arrive read no movement (mouse_dx 0): a program
    // never takes the jump to the middle as a turn of the head.
    void capture_mouse(bool on) {
        if (on != captured_) settle_ = kSettle;
#if defined(__EMSCRIPTEN__)
        // (A page gives its pointer only from a click: taken at the next
        // press on the canvas while it is wanted - web_pointer.)
        web_pointer(on);
#else
        glfwSetInputMode(win_, GLFW_CURSOR, on ? GLFW_CURSOR_DISABLED : GLFW_CURSOR_NORMAL);
#endif
        captured_ = on;
    }

    // (In a browser: wanted, and the page has given it - until then the
    // cursor is the page's, and its moving no turn of the head.)
    bool mouse_captured() const {
#if defined(__EMSCRIPTEN__)
        return captured_ && glfwGetInputMode(win_, GLFW_CURSOR) == GLFW_CURSOR_DISABLED;
#else
        return captured_;
#endif
    }

    GLFWwindow* handle() const { return win_; }

private:
    static bool valid(int key) { return key >= 0 && key <= GLFW_KEY_LAST; }

    // The window's hints: a GL context, or none (a native backend's), and
    // shown on `on` without the keyboard.
    static void hint(GLFWmonitor* on, bool gl) {
        if (gl) {
#if defined(__EMSCRIPTEN__)
            // WebGL 2, its canvas opaque: the renderer draws its own
            // pictures and smooths them itself (the page's own would cost).
            glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 2);
            glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 0);
            glfwWindowHint(GLFW_ALPHA_BITS, 0);
            glfwWindowHint(GLFW_SAMPLES, 0);
#else
            glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
            glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
            glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
            glfwWindowHint(GLFW_SAMPLES, 4);
#endif
        } else {
            glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
        }
        if (on) {
            glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
            glfwWindowHint(GLFW_FOCUSED, GLFW_FALSE);
            glfwWindowHint(GLFW_FOCUS_ON_SHOW, GLFW_FALSE);
        }
    }

    // The monitor `SG_WINDOW_MONITOR` names, or none: unset, or no such one
    // (one monitor only: `other` has nowhere to go, and it opens as ever).
    static GLFWmonitor* asked_monitor() {
        const char* say = std::getenv("SG_WINDOW_MONITOR");
        if (!say || !*say) return nullptr;
        int n = 0;
        GLFWmonitor** all = glfwGetMonitors(&n);
        if (!all || n == 0) return nullptr;
        if (std::string(say) == "other") {
            GLFWmonitor* const main = glfwGetPrimaryMonitor();
            for (int i = 0; i < n; ++i)
                if (all[i] != main) return all[i];
            return nullptr;
        }
        const int i = std::atoi(say);
        return i >= 0 && i < n ? all[i] : nullptr;
    }

    GLFWwindow* win_ = nullptr;
    std::array<bool, GLFW_KEY_LAST + 1> now_{};
    std::array<bool, GLFW_KEY_LAST + 1> prev_{};
    double mx_ = 0, my_ = 0, dx_ = 0, dy_ = 0;
    // Polls left that read no movement: the first, and those after a capture
    // starts or ends (the cursor's jump can come a frame or two late).
    static constexpr int kSettle = 3;
    int settle_ = 1;
    bool captured_ = false;
    bool native_ = false, vsync_ = true;
};

}  // namespace sg::gl
