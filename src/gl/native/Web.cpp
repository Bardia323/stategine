// Stategine - a browser's turn (sg/gl/GL.hpp: web_frame, web_breathe) where
// the renderer is drawn by WebGPU: the program's own loop stays as it is,
// and waits here for the browser's next frame (run under JSPI).
#include <emscripten.h>

#include "sg/gl/GL.hpp"
#include "sg/gl/Native.hpp"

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
EM_JS(void, sg_pointer, (int wanted), {
    const canvas = Module.canvas;
    Module.sgWantsPointer = !!wanted;
    if (!Module.sgPointerSet && canvas) {
        Module.sgPointerSet = true;
        canvas.addEventListener('mousedown', () => {
            if (Module.sgWantsPointer && document.pointerLockElement !== canvas) {
                const asked = canvas.requestPointerLock();
                if (asked && asked.catch) asked.catch(() => {});
            }
        });
    }
    if (!wanted && document.pointerLockElement === canvas) document.exitPointerLock();
    // (Asked for just after a click - the program's own answer to it - the page still gives it.)
    if (wanted && canvas && document.pointerLockElement !== canvas && navigator.userActivation && navigator.userActivation.isActive) {
        try { const asked = canvas.requestPointerLock(); if (asked && asked.catch) asked.catch(() => {}); } catch (e) {}
    }
});
// (Module.sgWarming: how many pipelines are still being made ahead - a page's loading bar.)
EM_JS(void, sg_warming, (int left), { Module.sgWarming = left; });
double last_breath = 0.0;
}  // namespace

void web_pointer(bool wanted) { sg_pointer(wanted ? 1 : 0); }

void web_frame() {
    // (The page told once the program draws: after the window's own two black frames.)
    static int frames = 0;
    if (++frames == 3) sg_shown();
    sg_warming(warming());
    sg_next_frame();
    last_breath = emscripten_get_now();
}

void web_breathe() {
    const double now = emscripten_get_now();
    if (now - last_breath < 100.0) return;
    sg_warming(warming());
    emscripten_sleep(0);
    last_breath = emscripten_get_now();
}

}  // namespace sg::gl
