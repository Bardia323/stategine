# stategine

<p align="center"><img src="docs/images/as-above.svg" width="700" alt="An inverted triangle: the graph of states above, one state below, the same laws at every level"></p>

A metaphysics engine written in C++17. It models what things are, how they are
joined, and what must hold when they are.

Its one idea is the **state**: a small category whose elements are objects and
whose events are arrows. States form a **graph**; data crosses between them only
through **functors** and **lenses**, boundaries meet at **seams**, and any state
can be **embedded** inside an element of another so an interface in one domain
edits a world in another. Each state runs on its own timeline, and the engine
holds the entire graph to its mathematical laws automatically — at compile time
where it can, and on live data where it must.

Physics, procedural modelling, terrain, characters, audio, networking, and
real-time renderers (OpenGL, Vulkan, D3D12, WebGPU, WebGL 2, and ASCII) all sit
above that core as derived machinery. A 3D world, a 2D computer desktop, a
painting you walk into, or a game running on a television inside another game
are all ordinary states connected through the same graph.

---

## Made with stategine

Scenes rendered in real time by `stategine::gl` (planar reflections, volumetric
air, light probes, radiance cascades, traced shadows and GI, highlight-weighted
auto-exposure, physical wet surfaces, and photographed materials):

| | |
| --- | --- |
| ![Tiled room with mirror reflection under tungsten light](docs/images/examples/tiled-mirror-tungsten.jpg) | ![Tiled room with mirror reflection under sodium light](docs/images/examples/tiled-mirror-sodium.jpg) |
| ![Dimly lit corridor with wall sconces and volumetric haze](docs/images/examples/corridor.jpg) | ![Warm lounge with chandelier, lamps, and velvet drapes](docs/images/examples/lounge.jpg) |
| ![Candlelit wooden desk with open book](docs/images/examples/candlelit-desk.jpg) | ![Study with mirror, doorway portal, and chalkboard diagram](docs/images/examples/study-mirror.jpg) |

---

## Embeddings, lenses, portals, and recursive worlds

Because every state is self-contained and joined only by declared bridges
(**seams**, **embeddings**, **functors**, and **lenses**), spaces and interfaces
compose freely across dimensions:

- **Doorways as portals between states** — A seam identifies two boundaries
  without forcing shared global coordinates. Walk through an open door from one
  state straight into another while reflections and light carry across the
  threshold.
- **Computers and UIs as separate states (and live host shells)** — A computer
  desktop inside a 3D room is its own independent 2D `Surface2D` state embedded
  into the monitor's portal. A live lens lets its floorplan/graph UI edit the
  3D room it sits inside, and a shell window can bridge directly to the host
  computer's real shell through a declared port.
- **Games inside games, and recursive loops** — A 2D game runs live on a CRT
  television inside a 3D room; stepping through its exit transitions from
  **3D → 2D → 2.5D raycasted corridor → 3D corridor → back into the original 3D
  room** — every leg an ordinary state connected through the same graph.

| Doorway portal between states | Embedded 2D OS on the 3D monitor | The 2D UI as its own standalone state |
| --- | --- | --- |
| ![Doorway portal looking into a 3D study with mirror reflection](docs/images/examples/doorway-portal.jpg) | ![3D CRT monitor displaying the embedded 2D room and graph editor](docs/images/examples/computer-embedded.jpg) | ![Standalone 2D Architect UI state showing rooms, doorways, and seams](docs/images/examples/computer-ui-state.jpg) |

| 2D game embedded on a CRT in 3D | Through its exit into a 2.5D world | Into a 3D corridor that loops back |
| --- | --- | --- |
| ![2D game running on a CRT television inside a 3D room](docs/images/examples/game-on-crt.jpg) | ![2.5D raycasted corridor entered through the 2D game](docs/images/examples/loop-25d.jpg) | ![3D white corridor looping back to the starting room](docs/images/examples/loop-3d.jpg) |

---

## The idea, in four frames

A map hangs on the wall of a 3D room. It is not a texture — it is a **2D state
embedded in the room**, joined to it by a live bidirectional lens. Open it and
push the yellow token three cells right: the crate it stands for slides across
the 3D floor in the same frame.

| Walk up to it | Open it | Before | After |
| --- | --- | --- | --- |
| ![Approaching the map](docs/images/approach.png) | ![The map in use](docs/images/open.png) | ![The crate near the camera](docs/images/before.png) | ![The crate moved with its token](docs/images/after.png) |

## Two rooms, and a moving doorway

Rooms keep their own local coordinates, related only by a **doorway seam**. A
map in the second room moves the doorway itself around the hall — from inside
the annex the hall swings round; from the hall the annex moves. Neither reading
is privileged.

| Through the doorway | Inside the annex | Door on the east wall | South | North |
| --- | --- | --- | --- | --- |
| ![The annex seen through the doorway](docs/images/doorway.png) | ![The annex](docs/images/annex.png) | ![East](docs/images/east.png) | ![South](docs/images/south.png) | ![North](docs/images/north.png) |

---

## What comes with it

| Layer | What it provides |
| --- | --- |
| **Core & Laws** (`stategine::stategine`) | States, typed graphs, functors, lenses, adjunctions, Kan extensions, independent per-state timelines (`Temporal`), sheafified spaces, deterministic saves, and automated parallel law verification (`sg::verify` / `sg::enforce`). |
| **Rendering** (`stategine::render`, `stategine::gl`, `stategine::web`) | PBR materials, physical wet films, triangular-lattice anti-tiling, volumetric air & atmosphere, GTAO with depth-aware bilateral upsampling, SH9 light probes, radiance cascades, traced shadows/GI/reflections, planar mirrors, TAA/DLSS, and native OpenGL, Vulkan, D3D12, WebGPU, WebGL 2, and ASCII backends. |
| **World Building** | Procedural architecture & CSG modeller (`Modeler`), procedural terrain & vegetation (`terrain`), statistical distributions & aging/wear (`Distribution`, `Wear`), director timelines, and dialogue. |
| **Physics & Characters** | Rigid bodies, ropes, vector fields, active ragdolls, skeletal animation with foot planting, IK, inertialized blending, and MotionBricks steering. |
| **DSL & Tooling** (`stategine::dsl`, `sgc`) | Declarative `.sg` graph notation compiled ahead of time or hot-reloaded, plus module hygiene checking (`stategine_shape`). |
| **Networking** (`stategine::net`) | Cellular sheaf reconciliation (CPU & CUDA), signed canonical epochs, verification, regional quorum finalization, and latency prediction over external transport. |

---

## Documentation

- **[AGENTS.md](AGENTS.md)** — The ontology, rules, and built-in machinery at a glance.
- **[Complete Engine Guide & API Reference](docs/guide.md)** — Full walkthrough, C++ & DSL examples, rendering pipeline details, layout, and build instructions.
- **Subsystem docs**:
  [Notation (`.sg`)](docs/notation.md) ·
  [Materials](docs/materials.md) ·
  [Modeler](docs/modeler.md) ·
  [Terrain](docs/terrain.md) ·
  [Traced Light](docs/trace.md) ·
  [Native GPU (Vulkan / D3D12 / DLSS)](docs/native.md) ·
  [Browser (WebGPU / WebGL 2)](docs/browser.md) ·
  [Networking](docs/networking.md) ·
  [Fields & Views](docs/fields-and-views.md) ·
  [Workflows](docs/workflows.md)
