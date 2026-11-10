# The same world in a browser

StateGraph declares meaning. `sg/render/ViewPlan.hpp` derives borrowed drawing
data from its states, spatial seams, embeddings and Looks. It owns no state
and can be discarded at any time. Native GL and browser WebGPU use the same
camera, geometry, portal framing, clipping and shadow projection computations.
Resource bindings cannot create a world relationship; every use must still be
declared by the graph.

`sg/web` contains device adapters and executors. DOM callbacks queue physical
input; C++ polling resolves the existing DSL Bindings and fires their events.
WebRTC callbacks queue opaque bytes/signals only. C++ polling authenticates the
existing protocol before delivering a finalized result through its declared
port. Neither GPU device loss nor connection replacement changes the graph,
committee, participant structure or world data.

## Build

Use an activated Emscripten SDK and a native C++17 toolchain:

```sh
cmake -S . -B build
cmake --build build
ctest --test-dir build --output-on-failure
emcmake cmake -S . -B build/wasm \
  -DSTATEGINE_SGC_EXECUTABLE=/absolute/path/build/sgc
cmake --build build/wasm
ctest --test-dir build/wasm --output-on-failure
```

On Windows the host executable is `sgc.exe`. `SG_BUILD_SGC` defaults off for
cross builds; a Wasm compiler is never run as a build tool. Tests also consume
the native `laws/stategine_shape` executable (or `STATEGINE_SHAPE_EXECUTABLE`).
Emscripten automatically excludes native GL/GLFW, CUDA, ROCm, Vulkan, Metal
and libdatachannel probing. Validation, exceptions and rollback stay enabled.
Generated JS/Wasm and preloaded filesystem data remain in `build/wasm`.
Assets and TextStore keep their existing owner/path semantics; preload files
into Emscripten's filesystem rather than adding URL-owned world data.

## Shipping a world

What a game made with the engine ships to a browser is what its renderer
reads, kept by what made it (`sg::cache`): the packed pictures (`packed`),
the meshes of its models (`modeler`), the strokes its materials lay
(`strokes`), its terrain and characters - preloaded into Emscripten's file
system and named by `cache::set_folder`. A texture that names its pixels
(`Surface2D::name_now`, `pixels_digest`) is then found packed by that name and
never painted: the raw pixels (`paint`) need not ship. Packed pictures go to
the card as BC7 with every mip where the device has `texture-compression-bc`
(desktop browsers); elsewhere, as pixels. Meshes go indexed. Each is sent once,
and again only when it changes or after a frame that did not use it. Serve the
files compressed (HTTP `Content-Encoding`): packed pictures and meshes shrink
to about a third and a fifth, and the browser undoes it as it reads them.

## The renderer in a browser (WebGPU)

A game drawn by `sg/gl` is built for the browser as it is, and looks there as
it does on a desktop: its renderer unchanged, its GL calls answered by the
browser's WebGPU (`src/gl/native/WebGPU.cpp`, a third device behind the GL
front beside Vulkan and D3D12: [native.md](native.md); `SG_WEBGPU`, on by
itself in an Emscripten build). Nothing is translated or learned in the
page - it downloads, and draws:

- **Its programs arrive as WGSL.** Each is made when the game is built:
  GLSL to SPIR-V (glslang), what cannot run taken out (SPIRV-Tools), WGSL
  (Tint, Dawn's compiler, run as a tool), and kept by its text (`sg::cache`
  "wgsl": `kept_wgsl`, `src/gl/native/Glsl.hpp`). The browser's build has no
  compiler in it; a program whose WGSL was not shipped says so by its key.
- **Each is made for the game it is in.** Most of a scene program is for
  worlds this game is not - a planet's sky, a land's beds, water, a tube's
  glass - each behind a uniform that here is never set. The desktop's twin
  learns which by playing (every plain uniform that was nothing in every
  draw of every run: cache "frozen"), and the program is made again taking
  them as nothing wherever they are compared, so the branches they guard
  are gone: a fraction of the text, built by a card's compiler in a
  fraction of the time, and reading fewer pictures (a browser's stage reads
  sixteen). The whole program stands behind it: the moment one of those
  uniforms is set and drawn with, the whole one draws instead - a moment's
  wait, said on stderr - and the list is kept without it, so the next build
  is made for it. `SG_NO_FROZEN=1`: whole programs only.
- **Its pipelines are made before it asks.** WebGPU builds a pipeline for
  every way a program is drawn with (what into, how blended, which inputs),
  and a card's compiler takes its time over each. The twin keeps the list of
  those the game draws with (cache "pipelines", a list a program); where the
  window opens the device asks for them all at once (`Device::warm`), and
  the browser makes them on its own threads while the world is built.
  `gl::warming()` says how many are still being made (a page's loading bar:
  `Module.sgWarming`). `SG_NO_WARM=1`: none ahead.
- **A frame is never held for a card's compiler once the game is shown.**
  While it comes up (its first frames) a draw waits for its pipeline, so
  nothing is shown half made. After that a draw whose pipeline is not made
  yet - one the list did not have - asks for it and is left out until it is
  (a few frames; seconds for a scene program on a slow compiler), and where
  the whole program must take over from the one made for this game, that
  one goes on drawing until the whole one is ready (`Draw::instead`). The
  desktop's twin waits instead, so every picture it takes is whole
  (`SG_WEBGPU_WAIT=0` makes it a browser in this).
- **Each program is built once.** A program's text says which sampler each
  picture is read through; where a stage has a sampler for every picture
  (sixteen), each has its own, so the text is the same however the pictures
  are read and a card's compiler sees it once - not once for every way its
  pictures were bound (thirty-one times, for the bathroom's four scene
  programs, before). Only a program of more pictures shares samplers out.
- **The desktop's twin** is the same device on Dawn (`SG_GPU=webgpu`, a
  build with `-DSG_WEBGPU=ON -DSG_DAWN_DIR=<a Dawn release unpacked>`;
  `SG_DAWN_STDCXX` a newer libstdc++ where Dawn's was built against one):
  what a browser will draw is drawn and looked at on the desktop first, and
  what it keeps as it plays - WGSL, what is frozen, the pipelines, the
  pictures packed, the meshes - is what the browser is shipped.
  `SG_WEBGPU_PICTURES=16` makes it a card that reads sixteen pictures a
  stage (most browsers'), so those programs are kept too.
- The program's own loop stays as it is: linked with `-sJSPI`,
  `Window::swap` waits for the browser's next frame (`src/gl/native/Web.cpp`).
  The mouse is taken for a turn of the head as a page allows it - at a
  click (`Window::capture_mouse`: `web_pointer`), and `mouse_captured` is
  true only once the page has given it.
- `SG_WEBGPU_SAY=1` says the card, each pipeline that had to be made late,
  and a picture read where it is drawn into; `SG_WGSL_DUMP=<folder>` writes
  each program's GLSL and WGSL by its key, and `sg_wgsl <vs> <fs>` makes one
  by hand - to find what Tint will not take.

What WebGPU asks that GL does not is answered in the device: a pass begun
when a draw needs one; a layout for each way a program's pictures are read
(filtered, a depth read as it is, compared), its samplers shared so sixteen
serve any number of pictures; a vertex stage's inputs gathered buffer by
buffer (eight); GL's rows kept, turned over as the canvas is shown. What is
not there yet: questions put to the card (every door is taken as seen),
work on the card's own (compute), samples a pixel (smoothed over frames).

What was met making it (2026-11-09, Escape the Bathrooms, `tools/web.sh`):

- Tint loses a `sampler2D` handed to a function, in some programs and not
  others: no function is handed one (each is written out per picture it is
  called with, on the preprocessed text - `Unhanded`, Glsl.cpp).
- WGSL refuses constants GLSL only ran - a smoothstep between equal
  constants, a division by a constant zero: a frozen uniform is taken as
  nothing only where it is *compared*, never written into arithmetic.
- The optimiser's own pass list writes every function into every caller
  (three times the text): only dead branches, dead code and dead functions
  are taken out.
- A program that will not build must say so: a scene's cut-out twin failed
  silently, and pictures were drawn whole (it speaks now, as its other twins do).
- A headless Chrome draws WebGPU on the processor (SwiftShader) unless it is
  given a display and `--enable-features=Vulkan,WebGPU --use-angle=vulkan`:
  minutes of pipeline making that are seconds on the card. Look at which
  card answered before believing a time.
- On Windows a browser's WebGPU is Direct3D 12 and its compiler slow: a
  scene program is ten seconds and more to build there. A pipeline the list
  did not have, or the whole program taking over, froze the game for twenty
  or thirty seconds while sound went on - hence a frame never waits, and
  the plays the twin is given cover what a player does first (a tap, a
  switch, a flush).
- On an RTX 4080 in Chrome (Linux, Vulkan): the first picture 7.6 s after
  the download, 60 frames a second at 1280 x 720, the picture the
  desktop's.

## The GL renderer in a browser (WebGL 2)

A game drawn by `sg/gl` is built for the browser as it is, its renderer
unchanged: with Emscripten, `stategine_gl` is built too and its GL calls are
answered by WebGL 2 (`cmake/webgl.cmake`, `src/gl/webgl/WebGL.cpp`, on by
itself in a browser's build; `-DSG_WEBGL=ON` on the desktop answers them the
same way there, to try the browser's shaders on the desktop's GL first).
Every shader is made GLSL ES 3.00 as it is given - read by glslang as the GL
it was written for, written back by SPIRV-Cross - and kept on disk by what it
was made from (`sg::cache` "essl"). What WebGL takes more strictly is said
its way: sized formats, no border clamp, a picture never bound where it is
drawn into, a sampler the renderer never set kept off units holding another
kind of picture, a mirror's sizes drawn aside and copied in. What it has not
is answered by the nearest it has (a skin's joints a picture one texel
high, not a buffer); what it cannot do (compute, clip control, conditional
draws, timers) is absent, as on a driver without it.

- A card of fewer than 24 texture units a stage (16: most browsers' on
  Windows) draws the scene without the open world's pictures - clouds, the
  land's horizon, the planet's sky, moss, a land's beds (`SG_FEW_UNITS`;
  `SG_FEW_UNITS=1` makes any card do so).
- The program's own loop stays as it is: linked with `-sJSPI`, `Window::swap`
  waits for the browser's next frame, and `gl::answer` / `pump` give it a
  moment during long work. One core: work given to `sg::work` is done by the
  caller (no threads, so no cross-origin isolation is needed to serve it).
- What it reads is shipped beside it, made on the desktop by the same build
  with the same relative paths: what a cache key says of a file it does not
  read is `cache::stamp` (whole seconds, the same in any build), and the
  browser's files are given those times back as they are loaded. The cache is
  only read there (`cache::set_read_only`).
- A `Mover` with no model to run walks by the strides MotionBricks made
  before (`record_gaits`, `mover_gaits`).

What was met (2026-11-04, Escape the Bathrooms, parked: its `tools/web.sh`):

- On Windows a browser's WebGL is Direct3D 11 (ANGLE), and its compiler
  (fxc) took about ten minutes to link one scene program (~145 KB of GLSL ES,
  ~200 KB of HLSL): the browser lost the context first. WebGL there is for
  small shaders; a scene of the GL renderer's size wants WebGPU (Dawn's own
  compiler) or the desktop.
- The WebGPU view (sg/web) draws such a scene at once on a PC and a phone
  (Adreno), but plainer than `sg/gl`: no look passes (Hi8, grain), simpler
  light. (A game that must look as it does on the desktop is drawn by
  `sg/gl` itself on WebGPU: *The renderer in a browser (WebGPU)*, above.) It was mended to draw a picture tiled by its metres (a `one_tile`
  Texture), a model's own uv pictures, `unseen`/`mirrored` things and a
  mirror's reflection, and cutouts only where a picture says so.
- WebGPU needs a secure page: https (a self-signed certificate, clicked
  through) or localhost, never plain http on a LAN.
- What a body ships: its pictures may not be made smaller when something it
  wears is laid by their pixels, nor a picture with alpha made JPEG (hair).

## Run the example

`examples/browser` uses the existing `examples/pong/pong.sg`, native computations
and signed protocol. Make fresh credentials with the native tool:

```sh
build/sg_net_keys credentials 2 2 0 pong
python examples/ice_rendezvous.py --port 49280
python -m http.server 8080 --directory build/wasm
```

Open `http://localhost:8080` in a WebGPU-capable browser. Select the credential
folder, choose one peer and start; a second browser or native ICE Pong uses
the other peer. Use W/S or arrows. For Internet deployment use HTTPS/WSS and
provide STUN/TURN addresses through `IceConfig`. The relay routes signed
opaque signaling and has no world or agreement role.

The shell schedules existing `Engine::tick(dt)` with requestAnimationFrame.
It does not keep gameplay data in JS. Renderer `uTime` is the state's declared
`own_time`, otherwise its declared Temporal drive line, otherwise zero. Frame
intervals move disposable Look blend weights only; they never accumulate into
shader/world time. Native `Engine::run()` is unchanged.

The sample persists Agreement's opaque journal before voting. It refuses a
used identity starting again at tick zero. Loading a verified recovery
checkpoint is application work; deleting a journal is not a recovery protocol.
Use a fresh committee for independent demonstrations.

## Drawing and custom Looks

WebGPU executes instanced geometry, depth/shadows, graph-declared portal and
feed views, Surface2D textures, HDR, AO, bloom, composite/Look blending,
lighting, doorway clipping and CRT glass. GPU resources can be recreated
without changing StateGraph. No GLSL is translated at runtime.

Attach optional `wgsl` text to the **existing Look pass element**. `prepare()`
reports a custom GLSL pass without WGSL; `MissingShader::Refuse` is the default.
Applications may explicitly choose `BuiltinFallback`; diagnostics remain
visible. Changed shader source requires a new prepare. Custom modules use
the vertex/uniform ABI in `src/web/shaders.js`: `vs_main`/`fs_main` for scene
and post, `vs_shadow`/`fs_shadow` for shadow, and the same Frame bindings.

The executor additionally supplies binding 6 with 256 packed vec4 uniforms.
Preparation generates `sg_uFoo()`/`sg_uFoo_x()` accessors from the same Look
uniform keys, with the same blended values. Those `sg_` names are reserved.
`sg_uTime()` always reads declared state time. Custom code can copy the WGSL
executor's Frame declarations; it must not declare binding 6 again. This is
a shader ABI, not another Look registry or presentation model.

## Transport and verification

`WebRtcTransport` implements `net::Transport`. The same `IceSession` contract
defines stable offerer selection, Reliable/Latest lanes, session generations,
Description/Candidate/Restart signaling, `_sg` data channels and opaque channel
framing. Reliable is ordered; Latest is unordered with zero retransmissions.
Queues are bounded and report backpressure. Delivery uncertainty after a
restart requires replay of the existing signed idempotent protocol frontier.
Transport encryption adds privacy; pinned application signatures still define
protocol identity and independently verified quorum acceptance.

Wasm uses the unchanged double `CpuBackend`, Monocypher Ed25519/BLAKE2b,
canonical encoding, Verify, Agreement and Protocol. Browser `random_seed()`
uses `crypto.getRandomValues`. WebGPU rendering does not become an f32 network
solver or weaken numerical tolerance.

Run the real integration harness with a native libdatachannel build:

```sh
python tests/browser.py --native build --wasm build/wasm \
  --ice-build build/ice --node node --browser /path/to/chromium
```

It uses real WebGPU and native/browser WebRTC, compares native/Wasm graph
facts, laws, numerical values, hashes, signatures and receipts, exchanges
messages larger than 64 KB, reconnects, checks bounded queues and finalizes
the same Pong epochs. GPU or browser absence is a failure of that integration
run, not an emulated GPU success. Portable CTests run under Node separately;
native process/socket/GL tests run on their actual native platform.

To include this integration run in Wasm CTest, configure
`SG_BROWSER_NATIVE_DIR`, `SG_BROWSER_ICE_DIR`, `SG_BROWSER_EXECUTABLE` and
`SG_BROWSER_NODE`. Portable tests remain separate from this real GPU/network
test; setting those paths never substitutes mocks or CPU drawing.

## Verification of this pass

On Windows, Emscripten 6.0.10 and Edge ran the same source and DSL with
36 native tests and 28 Wasm tests (27 portable tests plus real browser
integration). Native CUDA networking checks and the two optional ICE/process
tests also passed. The browser/native integration exchanged 96 KB messages,
reconnected sessions and reached the identical receipt after 40 Pong epochs.
It exercised real WebGPU portals, camera feedback, Surface2D textures,
shadows, AO, bloom, custom WGSL, refusal/fallback and resource recreation.

The sibling lab ran its 14 tests, including foley, and all six screenshot
checks against this local engine without moving its pinned revision. The room
now declares its Temporal drive for relighting and shader time. Its graph
facts changed only by that drive and drive order. Screenshot expectations
were reviewed and refreshed for declared time: the preserved pre-browser
renderer already differed from all six old goldens, including the overview's
older room layout, and its grain depended on accumulated rendering time.
The new expectations pass on repeated runs; no game rules or portal relations
were changed to fit a picture.
