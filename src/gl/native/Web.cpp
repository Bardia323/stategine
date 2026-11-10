// Stategine - a browser's turn (sg/gl/GL.hpp: web_frame, web_breathe) where
// the renderer is drawn by WebGPU: the program's own loop stays as it is,
// and waits here for the browser's next frame (run under JSPI).
#include <emscripten.h>

#include "sg/gl/GL.hpp"

namespace sg::gl {
namespace {
// (Module.sgFrames: how many the program has shown, for a page that counts them.)
EM_ASYNC_JS(void, sg_next_frame, (), {
    Module.sgFrames = (Module.sgFrames || 0) + 1;
    // (Module.onFrame: called with the frame just drawn still on the canvas - a page's way to keep a picture of it.)
    if (Module.onFrame) Module.onFrame();
    await new Promise(resolve => requestAnimationFrame(resolve));
});
EM_JS(void, sg_shown, (), { if (Module.onShown) { Module.onShown(); Module.onShown = null; } });
double last_breath = 0.0;
}  // namespace

void web_frame() {
    // (The page told once the program draws: after the window's own two black frames.)
    static int frames = 0;
    if (++frames == 3) sg_shown();
    sg_next_frame();
    last_breath = emscripten_get_now();
}

void web_breathe() {
    const double now = emscripten_get_now();
    if (now - last_breath < 100.0) return;
    emscripten_sleep(0);
    last_breath = emscripten_get_now();
}

}  // namespace sg::gl
