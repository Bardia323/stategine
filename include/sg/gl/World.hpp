// Stategine - the OpenGL view of a 3D spatial state.
//
// A view, not a state: it reads elements and draws them. Swapping it for the
// terminal view (or running both) changes nothing about the domain, and any
// 3D state gets this renderer for free as long as it uses the shared parameter
// vocabulary (x/y/z, sx/sy/sz, r/g/b, w/h/yaw).
//
// A mesh bound to a surface wears it as a skin: a texture atlas, one cell per
// face (see skin_uv in Shaders.hpp) - a book's spine and covers.
//
// A portal element shows whatever is bound to it:
//   bind_surface(portal, Surface2D*)                 a 2D state, as a panel
//   bind_world(portal, Spatial3D*, carry, back)      another 3D state, as a
//                                                    window you can walk through
//   bind_feed(portal, Spatial3D*, w, h)              another 3D state, as a
//                                                    picture on a screen
//
// And without being told: a portal with `feed` = 1 that the graph embeds a 3D
// state in, while that embedding is open, shows it as a feed (`feed_w` x
// `feed_h`, 640 x 480 unless it says; `live` = 0 holds the picture; `untone`
// = 0 shows it as paint, colour lit by the room, not as light; `lit` = 0
// takes no light of the room; `add` = 1 is light added over what is behind
// it - words in the air, its black nothing; `unseen` = 1 is in no picture;
// `uv_x` `uv_y` `uv_w` `uv_h` show only that part of a surface's picture,
// 0..1 of it from its left and top - a page of a spread; `curl` metres
// one edge of it goes back behind its face, `curl_side` 1 its picture's
// right edge (0 its left), over `curl_span` of its width - a page curving
// down into a book's gutter; `undim` 1, not dimmed with the room round it
// - a look's `uDim`, a screen leaned in to, or `uDimNear`, a page held up
// to read). What is
// shown is what the graph declares, and only that. The portal may belong to
// a state that is not drawn - a deck, whose output is what it plays - and a
// panel in a room shows it by `shows` = that embedding's name: a set cabled
// to the deck.
//
// A feed is that world drawn from its own camera in its own look - every
// pass, its composite too - at w x h, and laid on the panel as a surface is:
// so a `crt` panel shows it through its glass. The look belongs to the world,
// the glass to the screen: whoever shows the world, it looks as it looks.
//
// A world portal is seen from a camera of its own: the viewer's, carried
// across by `carry` - the seam's travel, handed in by the game - so a door and
// a window can open onto the same room by different gluings, and a room can
// even open onto itself. With no carry the guest's own camera is used (a View
// embedding keeps it aimed). A portal with `screen` = 1 is a projection: drawn
// only from the room it stands in (seen through another portal it is not
// there), cut by no plane, and screens showing the same world from the same
// eye share one view.
//
// An open world - `sky` = 1 on the state - has a sky instead of a ceiling and
// walls, and may carry a `terrain` element: ground that goes on for ever,
// sampled from a height function - the state's own (Spatial3D::terrain), or
// one bound with bind_terrain - and rebuilt around the viewer as they walk. A
// terrain that says `splat` (sg::terrain::lay) is covered by its layers. A state with `own_time` among its params keeps its own
// time: its shaders move by it (`uTime`), or its declared Temporal line - still
// when it is still. A thing with `unseen` = 1 is in no picture but casts its
// shadow (a walker's own body, seen from inside it); one that also says
// `mirrored` = 1 is seen in a mirror (that body, in the glass); `cast_lamps` = n casts in
// the n nearest lamps' shadows only. A light with `sun` = 1 is parallel light with an
// orthographic shadow that follows the viewer. How far anything is drawn is
// the state's `far` (120 m unless it says otherwise).
//
// Light goes through a doorway as the viewer does. A room is lit by its own
// lamps and also by those of each world its doorways open onto, carried into
// its frame by the doorway's own travel - and by that world's sky, as a glow
// standing just beyond the opening. Such light reaches only what sees it
// through the opening: the doorway is its aperture, the walls round it keep
// the rest out, and whatever stands in it (a door shut in its frame) keeps
// out as much as it covers. Both sides do it, so a lamp by the door lights
// the terrace beyond, and the terrace's sun falls in across the floor. A
// portal with `light` = 0 lets none through: its room lights it itself.
//
// Frame: for each world portal, render the other room into its own target from
// that room's own camera (a View embedding aims it) - only as much of it as
// its doorway shows on the screen; then the shadow pass, the room's lit air
// (when its look's scene pass says the air scatters, `scatter`: see air_fs),
// the scene into a multisampled HDR target - what stands in a room before its
// walls, and each batch nearest first, so what is hidden is refused by depth
// before it is shaded - resolve, ambient occlusion (when the look asks for
// it: the composite pass's `ao` setting is its strength, `ao.radius` its
// reach in metres), bright pass, blur, composite (the look's grade and curve,
// and the glow thick air spreads: film_glsl, fog_bloom_glsl), and - only when
// the look's composite pass says - its finish (gl::finish_fs): `deband`
// smooths the steps where nothing was drawn, and `smear` (`smear.blur`) lays
// the last frame shown, blurred, under this one. Both are 0 unless said, and
// then there is no such pass at all.
//
// A look's air (scene pass settings): `scatter`, how much of the light
// passing through it a metre of the air scatters towards the eye - 0, as
// every look is unless it says, gathers nothing and costs nothing;
// `scatter.ahead`, how much of that goes on ahead rather than back (-1..1,
// 0.5 unless it says); `scatter.far`, how far out from the eye it is gathered
// (the state's `far`, up to 90 m, unless it says). Each light scatters
// `scatter` times that (its own param, 1 unless it says). The air is
// gathered over cells of the view, slice by slice out from the eye, by every
// lamp and sun that lights the view, shadowed by their own maps, and dimmed
// by the fog the look already has (`uFogDensity`, `uFogStart`); the scene
// reads it at each pixel's distance. It is gathered for the view of the eye
// and the views one doorway on - seen through a doorway, only the air beyond
// it is the far world's - and gathered again only when its lights or their
// maps change; a view that moves carries what was gathered with it.
//
// How each pass looks is itself a state: a LookState worn by the room (see
// domains/Look.hpp). Each room is drawn with its own look, so fog and shaders
// can differ on either side of a doorway; the post passes follow the room the
// viewer stands in. When a room's look changes, or the viewer changes rooms,
// numbers fade over the incoming look's `fade` seconds and the composite pass
// crossfades between shaders. `prepare(graph)` compiles every look the graph
// can reach before the first frame, so none of that compiles mid-game.
#pragma once

#include <algorithm>
#include <array>
#include <chrono>
#include <cstring>
#include <cmath>
#include <cstdlib>
#include <cstdio>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <future>
#include <atomic>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "sg/core/Cache.hpp"
#include "sg/domains/Light.hpp"
#include "sg/domains/Look.hpp"
#include "sg/domains/Probe.hpp"
#include "sg/domains/Spatial.hpp"
#include "sg/domains/Surface.hpp"
#include "sg/gl/Renderer.hpp"
#include "sg/gl/Shaders.hpp"
#include "sg/render/Visibility.hpp"
#include "sg/render/ViewPlan.hpp"
#include "sg/render/Defaults.hpp"
#include "sg/render/Graphics.hpp"

namespace sg {
class Texture;
}

namespace sg::render {

namespace trace {
class Tracer;
}

// A model matrix in a room's own coordinates, before that room is placed.
//
// The distinction is load-bearing. Where a room sits depends on which room the
// viewer is standing in, so the placement belongs in the geometry (uModel) and
// nowhere near surface detail (uTexModel) - conflate them and every texture in
// the building slides when you walk through a door. Giving "not yet placed"
// its own type means the placement is applied exactly once, in one function,
// and handing an already-placed matrix to a room-local parameter will not
// compile.
struct RoomMatrix {
    gl::Mat4 m;
};

inline RoomMatrix room_local(const gl::Mat4& m) { return RoomMatrix{m}; }

using GLQuality = Quality;

class GLWorldView {
public:
    static constexpr std::size_t kMaxLights = 32;   // matches the scene shader: lamps one draw is lit by
    static constexpr std::size_t kAllLights = 64;   // lamps a frame keeps, over every room it draws
    static constexpr std::size_t kShadowMaps = 24;  // layers of the shadow array; matches the scene shader
    static constexpr std::size_t kShadowLights = 16;  // lights with maps: a lamp with no cone counts once for its six layers, a sun once for its boxes
    static constexpr std::size_t kOwnShadows = 12;  // a room's own strongest twelve cast, while the layers last (a room of downlights is mostly spots, one layer each); the rest are for doorways and a sun's close-up map
    static constexpr int kMaxBounds = 8;           // doorways per room; matches the scene shader
    static constexpr float kNear = 0.05f;          // the near plane, metres

    explicit GLWorldView(GLQuality q = {}) : q_(render::with_machine(q)), standard_(Key{"<standard>"}) {
        standard_look(standard_, q_);
    }

    struct LookStats {
        int programs = 0;       // compiled, shared by every look with the same source
        int late = 0;           // compiled mid-frame, because prepare() never saw them
        double compile_ms = 0;  // time spent compiling
    };
    const LookStats& stats() const { return stats_; }

    // Where the last frame's time went, in milliseconds, when timing is on
    // (it waits for the GPU between stages, so it is for finding stalls, not
    // for playing with).
    struct FrameTimes {
        double portals = 0, shadows = 0, scene = 0, post = 0, scene_cpu = 0;
        double feeds = 0;  // screens showing whole worlds, drawn before the rest
        int portal_views = 0, feed_views = 0;
        int captures = 0;  // faces of reflection captures drawn (none while nothing they were taken of moves)
        int draws = 0, instanced = 0;  // scene draw calls, and how many things were drawn in batches
        int shadow_maps = 0;           // shadow layers drawn again (most frames, none)
        int shadow_casters = 0;        // and the casters they were drawn with, summed
        double signature = 0;          // ms spent seeing whether anything that casts has moved
        double lights_ms = 0, layers_ms = 0;
        double mirrors_ms = 0;  // the eye's own mirrors (and what their pictures took)
        double part[6] = {};
        // Work a frame did that a still world needs only once: lights read,
        // casters listed, visibility indices built, a look's uniforms found by
        // name, questions put to the graph. Each is kept until what it was
        // made from changes - cheap by construction, for any room.
        int lights_read = 0, casters_listed = 0, indices_built = 0, uniforms_resolved = 0, graph_queries = 0;
        int air_built = 0;  // views' air gathered again (air_fs): none while nothing it is made from moves  // (where a drawing's time goes, on the CPU: before the scene, its setup, rooms' setup, things, batches, doorways)  // reading the lights; going through the casters for each map
        int skies_made = 0;   // skies' pictures made again (a look's `atmosphere`): none while the sun and the eye's height stay
        int horizons_made = 0;  // terrains' horizons made again: only as the sun's bearing turns or the eye goes far
        int proxied = 0;      // things drawn in their cell's merged mesh (Quality::proxies), and the calls it took
        int proxy_calls = 0;
        int proxies_merged = 0;
        int culled_on_card = 0;  // merged cells' draws the card culled for itself (Quality::gpu_cull)  // cells merged (again) this frame: a few at most
        int made_late = 0;     // things' shapes first made as a frame drew them (none, warmed)
        int warmed_ahead = 0;  // and made ahead, beside the frame (warm_ahead)
        int lod_drawn = 0;    // things drawn with fewer faces, far enough off that no pixel shows it (Quality::lod)
        int strewn = 0;       // things strewn by the many drawn (Spatial3D::placings), in view and within their `far`
        int domes_made = 0;   // clouds' domes made whole again (a look's `clouds.cover`): none while nothing jumps (a part of each is made every frame)
        int views_asked = 0;  // views drawn only if the card finds their doorway seen (Quality::skip_unseen)
        double asked_ms = 0;  // spent asking (ask_doorways), on the CPU
        double own_ms = 0;    // spent drawing windows onto worlds in their own look (draw_own), on the CPU
    };
    void set_timing(bool on) { timing_ = on; }
    // What the card spent on each stage of a frame, in milliseconds, as the
    // card itself says: the time it reached each point of the frame, stamped
    // as the frame is sent and read back a few frames later, once the card
    // has the answer. Nothing waits for it, so it can stay on while the game
    // is played (set_timing waits between stages; this never does). `relit`
    // is the rooms' light from all round worked out again (light_rooms);
    // `feeds` the screens' worlds; `views` those through doorways; `scene`
    // the eye's own view, all of it - its `mirrors`, its `shadows` maps, its
    // `air` gathered and then what it sees, `lit` (each said again on its
    // own); `post` all after it.
    // And of the views the eye's picture laid in its doorways, how many were
    // seen at all once everything else in front of them was drawn: a view
    // drawn whose doorway nothing of was seen was drawn for nothing.
    struct CardTimes {
        double relit = 0, feeds = 0, views = 0, scene = 0, mirrors = 0, shadows = 0, air = 0, lit = 0, post = 0, total = 0;
        int doors_laid = 0, doors_unseen = 0;
        uint64_t frame = 0;  // the frame they are of: 0 while none is known
    };
    void set_card_timing(bool on);
    // The last frame's ambient occlusion (GTAO, smoothed), as laid on the
    // light from all round: 1 open, 0 hidden; w x h, bottom row first. To
    // look at and to test - not every frame (it waits for the card).
    std::vector<float> occlusion(int& w, int& h) const;
    const CardTimes& card_times() const { return card_; }
    // The state the viewer is attending to - an interface they sit at, say.
    // Its active look is laid over every room's own (the uniforms it sets win),
    // blended by the look fader like any look: so what the eyes are adjusted
    // to belongs to that state, and switching its look is how they adjust.
    void attend(const State* s) { attend_ = s; }
    const FrameTimes& times() const { return times_; }
    // How each pixel of the eye's view moved since the last frame, kept from
    // the next frame on whoever else asks (DLSS does, for itself): in the
    // drawn pixels, RG, from where it was to where it is, the jitter left
    // out - what moves itself as it moved, the rest as the view moved past
    // it. Derived each frame, written nowhere but here; nothing asked, not
    // made (gl::RenderTarget invalid).
    void set_motion(bool kept) { motion_asked_ = kept; }
    const gl::RenderTarget& motion() const { return motion_; }
    // Whether the card's upscaler (Quality::upscaler) makes the eye's picture
    // now, and, where it was asked for and cannot, why (the TAA in its place).
    bool upscaled_by_card() const { return dlss_on(); }
    const std::string& upscaler_said() const { return dlss_why_; }
    // Whether models' fewer faces (Quality::lod) are still being made, or
    // made and not yet given to the card (the next frame gives them).
    bool lod_pending() const;

    // Supply a transient interpolation interval. No interval accumulates into
    // shader time. Zero keeps fades still; world time is declared by Temporal.
    void set_fixed_step(double seconds) { fixed_step_ = seconds; }
    void set_frame_delta(double seconds) { fixed_step_ = seconds; }

    // How things are drawn, as a state says (render::Graphics): read at the
    // start of each frame, as every state drawn is, and drawn by from then
    // on - each setting changed made good where it is kept (shadow maps of
    // the new size, targets with the new samples, the look's glow) and
    // nothing else made again. Null: the quality it was made with, kept.
    void follow(const render::Graphics* graphics) { graphics_ = graphics, graphics_stamp_ = 0; }
    // Drawn by `q` from the next frame: what it changes, made again.
    void set_quality(const GLQuality& q);
    const GLQuality& quality() const { return q_; }

    // The eye's exposure. A look whose scene pass says `exposure.auto` = 1
    // has the eye adjust to what it sees: the scene's light, measured each
    // frame (the log of its brightness, the middle of the view counting
    // most: `exposure.spot` how wide that middle is, 0.2 of the view;
    // `exposure.edge` how much the rest counts beside it, 0.25), is brought to `exposure.key` (0.18, mid-grey), opened or closed
    // by no more than `exposure.min` .. `exposure.max` stops (-8 .. 8), at
    // `exposure.rate` stops a second (1.5) of the interval handed in - the
    // look's own `uExposure` laid on top, as a bias. A look that says none
    // of it is drawn exactly as before. It is how the eye is, not how the
    // world is: nothing of it is written into a state or its time. Only the
    // eye's view adjusts; a screen's picture keeps its look's own exposure,
    // and a room seen through a doorway is seen with the eye's.
    //
    // Settled: the next frame takes the measured exposure at once, not eased
    // there - as the first frame the eye adjusts at all does, and as a look
    // first seen is shown as it is. A shot's first frame asks for it, so a
    // shot is the same picture however it was come to.
    void settle_exposure() { exposure_.settle = true; }
    // How many stops the eye is opened by now (0 when no look asks it to adjust).
    double exposure_stops() const { return exposure_.weight > 0.0f ? exposure_.ev : 0.0; }

    // Compile every look the graph can show - those worn by the states
    // reachable from its initial one - and check each against what this
    // renderer feeds it. Call once there is a GL context, before the first
    // frame. What comes back is what is wrong, as counterexamples; a look
    // whose shader fails is shown with the built-in one instead. And what
    // the world would show wrong, each a mistake met before (docs/
    // workflows.md section 11): things standing into walls (into_walls),
    // lamps that light nothing (lamp_faults), a space made one whose inner
    // doorways cannot be walked through (space_faults), surfaces of one size in one
    // plane (coinciding), a card wearing a painting over six cells, a cut-out
    // that wears a texture, glass that wears a picture or glows, light from
    // all round clamped coarser than asked. A program prints them.
    std::vector<std::string> prepare(const StateGraph& g);
    // The same, and from now on what the graph says things wear is shown on
    // them by itself: every embedding of a 2D state (a Texture, a sheet, a
    // screen's picture) in a portal is bound to that portal, now and again
    // whenever the graph changes - no program has to remember to. A portal
    // bound by hand (bind_surface) keeps what it was given. Given a const
    // graph instead, prepare says which portals wear a picture nothing bound.
    std::vector<std::string> prepare(StateGraph& g);
    // (prepare also makes the pictures of every texture bound by then -
    // colour, surface and normal maps - on every core, packed and kept on
    // disk where the quality says (as warm does), and sends them to the card:
    // none is made in a frame. Bind what things wear before calling it.)

    // Attach a 2D state to a portal element: its raster becomes the texture.
    void bind_surface(Key portal_element, Surface2D* surface) {
        surfaces_[portal_element].surface = surface;
        worn_.erase(portal_element);
    }

    // Shafts of daylight in `room`: toward `at` (a point in the room, where
    // the light comes in), as strong as `strength`, of `colour` - aimed from
    // whatever camera the room is drawn with. Strength 0, or another room
    // drawn first, and there are none.
    void rays(const Spatial3D* room, Vec3d at, double strength, Rgb colour) {
        rays_room_ = room;
        rays_at_ = at;
        rays_strength_ = strength;
        rays_colour_ = colour;
    }

    // How the viewer's camera crosses a portal into the room it shows: the
    // near room's camera in, the far room's eye out.
    using Carry = std::function<void(const Element& from, Element& to)>;

    // Attach another 3D state: the portal becomes a window into it. It is
    // rendered from the viewer's camera carried across by `carry` - the seam's
    // travel, which the game owns - or, with none, from that state's own
    // camera, which a `View` embedding keeps aimed (see sg::portal_carry).
    // Either way the renderer does no portal maths of its own. `back` is the
    // far side's own portal onto this one, left out of the view (it would fill
    // it); with none, any portal there bound to this room is.
    void bind_world(Key portal_element, const Spatial3D* world, Carry carry = {}, Key back = {});

    // The portal shows nothing any more: it is a plain opening again.
    void unbind_world(Key portal_element) { worlds_.erase(portal_element); }

    // Every seam of the prepared graph is bound so, both ways, by itself: its
    // doorways show the worlds they are glued to, from the eye carried by the
    // seam's own travel - made again whenever the graph changes. A seam needs
    // no binding by hand; bind_world is for what is not a seam (a projection).
    void bind_seams();
    // A ball onto a world of another scale (seam_scale), and not saying
    // `window` 0: drawn as a window onto that world, its view on the ball.
    bool ball_window(const Element& e) const;

    // Show another 3D state on a panel as a picture (see the top of this
    // file): drawn from its own camera, in its own look, `w` x `h` pixels.
    // Only drawn while the panel is in the room being drawn and in view.
    // Bound again with another world or size, it follows. Not `live`, it
    // holds the last picture it drew - a paused tape.
    void bind_feed(Key portal_element, const Spatial3D* world, int w, int h, bool live = true);
    void unbind_feed(Key portal_element);
    bool has_feed(Key portal_element) const { return feeds_.count(portal_element) != 0; }

    // Ground for a `terrain` element: its height at any (x, z) of the state.
    // The renderer samples it on a grid centred on the viewer - fine near
    // them, coarse far off - and resamples as they move, so the ground has no
    // edge however far they walk. Bump the element's `rev` to have it
    // resampled when the function itself changes. It is called from several
    // threads at once, in the background while the game goes on, so it must
    // be safe to call while the game is changing its state.
    void bind_terrain(Key terrain_element, std::function<double(double, double)> height);

    // Draw a highlight on one element for this frame (a "you can use this" cue).
    void highlight(Key element_id) { highlight_ = element_id; }

    // Draw each of `worlds` once, off screen, and forget it was done: every
    // program, target and texture the game will need is then used once before
    // it matters. Drivers finish a shader, or a framebuffer, the first time it
    // is drawn with, not when it is made - so without this the first step into
    // another world stalls. Fades are left exactly as they were.
    //
    // Every texture bound is packed first (sg/render/Pack.hpp), on as many
    // cores as there are and kept on disk, where the quality says and the
    // card takes it: what things wear goes to the card a quarter the size,
    // whole, before the first frame.
    void warm(const std::vector<Spatial3D*>& worlds, int fb_w, int fb_h);

    // Warming ahead, for a game that cannot warm every world at its start:
    // the worlds it may go to next made ready a few things a frame, beside
    // the frames it draws (half a millisecond of the processor a frame at
    // most) - their things' shapes made and sent, their pictures sent - so
    // the first frame one is seen makes none of them (FrameTimes::made_late
    // counts what a frame still had to make as it drew; warmed_ahead what was
    // made ahead). `ahead(g, from, steps)`: the worlds within `steps`
    // doorways or transitions of `from` - what to give it as the eye goes.
    void warm_ahead(const std::vector<Spatial3D*>& worlds);
    std::vector<Spatial3D*> ahead(StateGraph& g, const State& from, int steps) const;
    std::size_t warming_ahead() const { return ahead_.size(); }

    // The light probes of `room` baked (sg/domains/Probe.hpp): for each probe
    // and each of the room's lamps alone - lit at unit strength, in white,
    // nothing else glowing, no light from all round, no air - the room seen
    // every way from the probe's middle (a cube, `size` pixels a face) and
    // taken to spherical harmonics; then, `bounces` 2, again, the room lit
    // by that lamp and by what the probes saw of it, for the light that
    // comes back twice. Only the room's own lamps (not a sun, not one that
    // stands in for bounce). The renderer's work, handed back as data for
    // an edit to write (sg::bake_into): nothing of the world is changed
    // here. Needs prepare() first.
    std::vector<ProbeBake> bake_probes(const Spatial3D& room, int size = 32, int bounces = 2);

    // The same sets, with the lamps taken out of what is baked. What each
    // probe sees every way - where each surface is, which way it faces, what
    // of the light it scatters - is drawn once for the room's shell and
    // kept, lamps or none; a lamp's set is then its light on those surfaces
    // (shadowed by a cube of distances drawn from the lamp), sent back to
    // the probe - and, `bounces` 2, the probes' light on them again. A lamp
    // moved, turned or new costs its own set, and no drawing of the room
    // from the probes; one that did not move costs nothing. Needs prepare().
    // `changed`, if asked, says whether anything was worked out again.
    std::vector<ProbeBake> relight_probes(const Spatial3D& room, int size = 32, int bounces = 2, bool* changed = nullptr);

    // Light from all round, by default. A room that declares no probes (and
    // says how big it is, closed round, and not `gi` 0) has boxes of its own
    // (grid_of), relit before each frame as relight_probes relights - its
    // lamps placed are its light come back off it, with nothing declared;
    // a room's declared probes that hold no bake are relit so too. Nothing
    // of the world is written: what is shown is the renderer's, as its
    // shadows are. A box: in the room's frame, its middle, half its size,
    // how far it fades beyond each side, its turn.
    struct ProbeBox {
        Key id;
        Vec3d mid, half, soft_lo, soft_hi;
        double yaw = 0;
    };
    static std::vector<ProbeBox> grid_of(const Spatial3D& room);
    // An open land's - the eye's world, under the sky with no walls, its
    // ground a terrain, and not `gi` 0: boxes on the ground round the eye,
    // moving on with it a cell at a time, relit as a room's are - so what
    // the land gives back (the sun's light off the sand into the shade) is
    // the land's as it lies, in place of the look's stand-in for it.
    std::vector<ProbeBox> open_grid_of(const Spatial3D& room, const Vec3d& eye) const;

    // The ground round (cx, cz): squares one round another, `step` metres
    // apart in the middle one, each next twice as far apart, out to `reach`
    // - about as many cells as an `n` by `n` grid; every point of the world's
    // own lattice, and the points between two of the next coarser lattice
    // slid onto it towards each square's edge, so the eye moving on (taken
    // again each `eye_step` metres) changes it as smoothly as it moves.
    // Sampled on every core at once.
    static std::vector<float> sample_ground(const std::function<double(double, double)>& height, int n, double reach,
                                            double step, double cx, double cz, double eye_step = 2.0);

    // One room, standing on its own.
    void render(const Spatial3D& world, int fb_w, int fb_h);

    // (A room is seen from another eye of its own when its camera says so -
    // `seen_from`, an element of it: a camera hung there. What walks the room
    // is still its camera; only the picture is taken from elsewhere.)

    // A neighbourhood of rooms, each with the pose it has when seen from the
    // first one - which is the room the viewer is standing in. Nothing here
    // treats that room as special beyond being the one asked from: hand it a
    // different root and the same geometry is drawn from the other side.
    void render(const std::vector<PlacedRoom>& rooms, int fb_w, int fb_h);

private:
    struct Camera {
        gl::Vec3 eye;
        gl::Vec3 forward{0, 0, -1};
        gl::Vec3 up{0, 1, 0};
        float fov = 1.2f;
        // Seen square on, with no depth to it: half the height of the view,
        // in metres (the camera's `ortho`); 0 sees in perspective.
        float ortho = 0.0f;
    };
    // How a camera's view is projected onto the screen: in perspective, or
    // square on.
    static gl::Mat4 projection_of(const Camera& cam, float aspect, float znear, float zfar);

    using Light = DrawLight;

    struct BoundSurface {
        Surface2D* surface = nullptr;
        gl::Texture texture;
        uint64_t revision = 0;
        // The frame it was last asked whether it changed: once a frame, however
        // many things wear it, in however many copies of a room.
        uint64_t asked = 0;
        // Frames it has shown its last picture past being painted again
        // (the frame's painting spent: kPaintMs).
        uint32_t waits = 0;
        // The picture packed for the card (warm), and which of the surface's
        // pictures it is: shown packed while the surface still shows that one.
        std::shared_ptr<render::Packed> packed;
        uint64_t packed_revision = 0;
        // Its texture is the one its packed picture is on the card as, shared
        // by every surface that packs to the same (`packed_on_card_`): not its
        // own to make again or let go.
        bool shared = false;
        // A texture's surface map (occlusion, roughness, metal), linear, and
        // which of the texture's pictures (its revision) it holds; packed with
        // the colour (packed_revision), and then the card's one copy (shared).
        gl::Texture surface_map;
        uint64_t surface_revision = ~uint64_t{0};
        std::shared_ptr<render::Packed> packed_surface;
        bool surface_shared = false;
        // And its normal map, the same way.
        gl::Texture normal_map;
        uint64_t normal_revision = ~uint64_t{0};
        std::shared_ptr<render::Packed> packed_normal;
        bool normal_shared = false;
        // Its texture's dirt and damp (Texture::wear_raster), and which each is.
        gl::Texture dirt_map, damp_map, moss_map;
        uint64_t dirt_revision = ~uint64_t{0}, damp_revision = ~uint64_t{0}, moss_revision = ~uint64_t{0};
    };
    // The card's one copy of each photograph of wear (a texture's dirt, its damp), by what it is made of.
    std::unordered_map<std::string, gl::Texture> wear_cards_;
    // The card's one copy of a packed picture, made the first time it is asked for.
    const gl::Texture& on_card(const std::shared_ptr<render::Packed>& packed);
    // `own` shows `card` from now on (its own texture, if it had one, let go),
    // or has a texture of its own again.
    static void share(gl::Texture& own, bool& shared, const gl::Texture& card);
    static void unshare(gl::Texture& own, bool& shared);
    // A worn texture's surface map (normals false) or normal map, current, bound.
    bool bind_map(BoundSurface& bound, bool normals);
    // The surface map of what `bound` shows bound to unit 9, current, when it
    // has one: true then, and the scene's `uSurfaceMapOn` is the caller's to set.
    bool bind_surface_map(BoundSurface& bound);
    // Its normal map bound to unit 10 the same way (`uNormalMapOn`, `uNormalStrength`).
    bool bind_normal_map(BoundSurface& bound);
    // Both maps of a worn texture on the scene program, or both off.
    void set_skin_maps(const gl::Program& p, BoundSurface* bound);
    // Each packed picture on the card once, however many surfaces show it.
    struct PackedOnCard {
        std::shared_ptr<render::Packed> keep;
        gl::Texture texture;
    };
    std::unordered_map<const render::Packed*, PackedOnCard> packed_on_card_;
    // What was let go once the card holds it (pixels, packed blocks), given
    // back on a thread of its own, a frame later: a frame never waits on
    // memory being returned.
    struct LetGo {
        std::vector<std::vector<unsigned char>> pixels;
        std::vector<std::string> blocks;
        std::thread freeing;
        std::atomic<bool> hurry{false};  // (going: all of it at once)
        std::atomic<bool> busy{false};   // that thread still at it
        bool held = false;               // kept until warming is done
        void now();  // what there is, handed to that thread
        ~LetGo();
    };
    LetGo let_go_;

    // Where a doorway is on the view, in -1..1 each way, and what of it a
    // view through another leaves open.
    struct Rect {
        float x0, y0, x1, y1;
        bool empty() const { return x1 <= x0 || y1 <= y0; }
        Rect cut(const Rect& o) const { return {std::max(x0, o.x0), std::max(y0, o.y0), std::min(x1, o.x1), std::min(y1, o.y1)}; }
    };
    // Where a ball onto a world (ball_window) is on the screen, seen by `cam`.
    Rect ball_rect(const Spatial3D& world, const Element& e, const Camera& cam, float aspect) const;

    struct WorldPortal {
        const Spatial3D* world = nullptr;
        Carry carry;
        Key back;
        WorldPortal* shared = nullptr;  // this frame, showing another screen's view
        uint64_t drawn = 0;       // the frame its view was last drawn
        const gl::RenderTarget* shown = nullptr;  // that frame's picture of it (a view of the frame's own)
        float shown_near = 0, shown_far = 0;      // and the depth it was drawn with (its near and far): 0, none kept
        int width = 0, height = 0;
        // Where on the screen that picture was drawn, and how much of its
        // target it fills (a ball onto a world is drawn only where it is).
        Rect seen{-1, -1, 1, 1};
        float fx = 1.0f, fy = 1.0f;
        float laid_fx = 1.0f, laid_fy = 1.0f;     // (of the screen its picture fills each way: < 1 drawn at view_scale)
        // A glass's reflection: the room seen every way from its middle,
        // a face of it drawn again each frame in turn (capture_glass).
        gl::CubeMap env;
        gl::RenderTarget env_face;
        int env_next = 0, env_wait = 0;
        Vec3d env_at;  // where the glass was when last drawn
        // `own_look`: the far side drawn whole, in its own look, from the
        // carried eye - as it will be seen once through (its picture, and
        // the view that draws it) - but only where it is seen on the screen
        // (own_cut).
        GLWorldView* own = nullptr;  // (own_views_'s, for its world)
        gl::RenderTarget own_out;
        bool own_drawn = false;
        // The picture it shows this frame: its own, or another doorway's onto
        // the same world from the same eye (windows side by side onto one
        // sky: drawn once, shown by each - share_own), and the eye it was
        // drawn from.
        const gl::RenderTarget* own_pic = nullptr;
        Vec3d own_at;
        double own_yaw = 0, own_pitch = 0;
        // What its picture was last drawn of (the world as it was, the eye,
        // the screen's size, the part of it seen): drawn again only when that
        // changes - a still sky through a window is not drawn every frame.
        uint64_t own_key = 0;
        // The part of the screen its picture holds: where the doorway is on
        // the screen, with a margin - nothing else of it is drawn.
        Rect own_cut{-1, -1, 1, 1};
    };
    // `wp` given the picture another doorway drew this frame of its world in
    // its own look from the same eye, if one did and it holds the part of the
    // screen `wp` is seen in (and so not drawn again).
    bool share_own(WorldPortal& wp, const Element& eye, int fb_w, int fb_h, const Rect& seen);
    // The part of the screen a window in its own look draws of its world: the
    // window's rect, with a margin round it for what spreads in from beyond
    // it (its glow).
    static Rect own_cut_of(const Rect& seen);
    // A ball window's reflection of `world` round it, kept up to date.
    void capture_glass(const Spatial3D& world, const Element& e, WorldPortal& wp);

    struct TerrainMesh {
        std::function<double(double, double)> height;
        bool bound = false;     // the program's (bind_terrain), not the state's own
        double taken_rev = -1;  // the element's `rev` the state's own ground was taken at
        gl::Mesh mesh;
        double cx = 1e300, cz = 1e300, rev = -1;
        // A resample under way in the background, and where it is centred.
        std::future<std::vector<float>> job;
        double job_cx = 0, job_cz = 0, job_rev = -1;
        // Its horizon toward the sun (horizon_for): its heights on an even
        // grid round the eye, as far past where it is drawn as it looks for
        // land that hides the sun (`horizon`), sampled in the background as
        // the ground is (the grid sent: its corner, a cell); and, made on
        // the card from them, the horizon's tangent toward the sun from each
        // point and the ground's height there - for the sun's bearing it
        // was made for.
        std::future<std::vector<float>> grid_job;
        double grid_x = 0, grid_z = 0, grid_cell = 0, grid_rev = -1;
        double grid_job_x = 0, grid_job_z = 0, grid_job_cell = 0, grid_job_rev = -1;
        gl::RenderTarget heights, horizon;
        int grid_n = 512;  // its cells a side
        float bearing_x = 0, bearing_z = 0;
        bool horizon_made = false;
    };

    // Is any of the portal in front of the camera, inside what it sees (at
    // `aspect`, width to height), and near enough to draw?
    bool in_view(const Spatial3D& world, const Element& e, const Camera& cam, float aspect = 0.0f) const;

    // The plane of `portal` (in `host`) as seen on the far side, facing away
    // from it: the far side is drawn only beyond it. The turn and shift are
    // read off the two cameras - the guest's was carried from the host's by
    // the portal's own functor, so the pair of them is that functor.
    HalfSpace far_side(const Spatial3D& host, const Element& portal, const Element& gc) const;
    // What is seen of a world, wherever it is seen from: it, and the worlds
    // round it or in it (sg::nests), where they are.
    std::vector<PlacedRoom> seen(const Spatial3D& world) const;
    // The rooms made one space round `world` (sg::sheafify), placed in
    // `world`'s own frame, `world` first: a view of a room shows the space it
    // is part of, as the eye's does. Worked out again each frame (kept for
    // it alone); empty where no doorway of it is sheafified.
    const std::vector<PlacedRoom>& glued_round(const Spatial3D& world) const;
    Rect screen_rect(const Spatial3D& world, const Element& e, const Camera& cam, float aspect) const;
    // The views through the doorways of `world`, seen from `eye` through the
    // doorways `path` names - as deep into it as the world says
    // (`views_deep`), counted from where it was come into (`from`), and only
    // those the view before leaves open (`seen`) - never back through the
    // doorway it was come in by (`back`): planned, for draw_views to draw
    // this frame's best of. Its mirrors are planned with it (plan_mirrors),
    // each a view of the same world from the eye mirrored in its plane, whose
    // doorways are views as any eye's are: what is seen in a mirror is seen
    // as far, through as many doorways, as it would be in person. (`parent`:
    // the view the views planned are seen in, when it is not `path` - a
    // mirror's; `in_mirror`: a mirror's view, which plans no mirrors of its own.)
    void view_through(const Spatial3D& world, const Element& eye, float aspect, int depth, const std::string& path, Rect seen, int from, Key back,
                      const std::string* parent = nullptr, bool in_mirror = false);
    void plan_mirrors(const Spatial3D& world, const Element& eye, float aspect, int depth, const std::string& path, Rect seen, int from);
    // Of every view planned this frame, the biggest on the screen - as many
    // as the room in view says (`views_most`) - drawn before whatever shows it.
    void draw_views(const Spatial3D& world, float aspect);
    // A doorway whose door is shut stops the view through it: its portal says
    // so (`closed`, carried there from whatever hangs in it) and the eye is
    // not in the doorway's own thickness - walking through a shut leaf, what
    // is beyond is what is seen.
    bool shut_to(const Element& portal, const Vec3d& eye) const;
    // How far either side of its plane a doorway is a wall's thickness.
    static double slab_of(const Element& portal);
    // A view through the doorway `portal`, seen on its far side through
    // `back` from `cam`: everything it shows lies past the doorway, in the
    // pyramid from the eye through it. So its near plane can stand just short
    // of the doorway (`znear` - the depth buffer spent on the room beyond, not
    // on the air before it), and what is drawn of it is culled by that
    // pyramid's sides on the CPU too (`sides`). With the eye in the
    // doorway's thickness, or through a screen or a ball, neither: kNear and
    // no sides.
    struct Through {
        float znear = kNear;
        std::vector<spatial::HalfSpace> sides;
    };
    Through through(const Element& portal, const Spatial3D& guest, const Element& back, const Camera& cam) const;
    // While a view through a doorway is drawn: the planes besides the
    // picture's own that what it draws is culled by (its pyramid's sides,
    // the doorway's cut) - the same planes the GPU clips by, used on the CPU.
    std::vector<spatial::HalfSpace> cull_;

    void set_frame(const Pose& p);

    bool has_surface(const Element& e) const;
    // The portal whose feed a panel shows: its own, or - `shows` = an
    // embedding's name - that embedding's, wherever it is hosted.
    Key signal_of(const Element& e) const;
    // The panel of `room` that shows the feed of portal `id`, if one does.
    const Element* shown_in(const State& room, Key id) const;

    static Camera camera_of(const Spatial3D& world) { return camera_of(world.camera()); }
    // Where this view sees `world` from: the eye it was handed (a camera's
    // lens, a doorway's carried eye), or the world's own camera.
    const Element& eye_of(const Spatial3D& world) const { return eye_override_ ? *eye_override_ : world.camera(); }

    static Camera camera_of(const Element& cam);

    static gl::Vec3 to_vec3(const Vec3d& v);

    static gl::Vec3 color_of(const Element& e, gl::Vec3 fallback);

    void ensure_resources();

    // The targets a picture of this size is drawn into. A view that draws a
    // feed keeps the targets of each size the picture has been made at
    // (`keep_sizes`): going from one size to another is taking the set that
    // is already made - nothing is allocated mid-frame - while any other
    // view makes them again, as the window it draws is sized.
    void ensure_targets(int w, int h);
    struct Targets;
    void swap_targets(Targets& t);
    void make_targets(int w, int h);
    void keep_sizes(const std::vector<std::pair<int, int>>& sizes);
    void release_targets();

    // The shafts' aim, from the camera of the room drawn first - if it is the
    // room they are in.
    void aim_rays(const Spatial3D& first);

    // One room's own lamps, placed as the room is.
    std::vector<Light> own_lights(const Spatial3D& room, const Pose& pose) const;
    // Each lamp's standing (DrawLight::rank): the most it has given while it
    // hangs where it hangs, let down slowly (by half in some three thousand
    // frames), so a flicker, a stutter or a spell of dimness moves no shadow
    // map from lamp to lamp; one turned down for good gives way in time.
    struct Standing {
        float peak = 0.0f;
        uint64_t where = 0, frame = 0;
    };
    mutable std::unordered_map<uint64_t, Standing> standing_;
    float standing_of(const State& room, const Element& e, const Light& l) const;

    // What comes in through the doorways of `placed`: the lamps of each world
    // a doorway opens onto, and a glow of its sky, carried into this room by
    // the doorway's own travel and let through its opening only. The travel
    // is read as a turn and a shift, as far_side() reads it: a probe standing
    // in the doorway, carried across.
    std::vector<Light> through_doorways(const PlacedRoom& placed);

    // The doorways of a room, and the light from all round beyond each, for
    // the scene shader (around_at): a thing through a doorway is lit as one -
    // with what the far room's probe nearest the doorway holds, if it has any.
    // (`into`: a program of the tracer's instead of the scene's - its rays
    // leave by the same doorways.)
    void doors_to_program(const PlacedRoom& placed, const gl::Program* into = nullptr);

    // A room's light probes on the scene program (up to kMaxProbes): each
    // box placed as the room is, and what its lamps give it now (or, baking
    // its second bounce, what the first saw: probe_override_).
    static constexpr int kMaxProbes = gl::kShaderProbes;  // every shader's arrays held to it (sg_shader_counts)
    // (`into`: a program of the tracer's, lighting what its rays meet.)
    void probes_to_program(const PlacedRoom& placed, const gl::Program* into = nullptr);
    // A map over the boxes' floor plan, each cell the (at most four) boxes
    // whose blend reaches it - 254: more, look at all - so a pixel weighs
    // the few that hold it, not every box: made once for boxes where they are.
    struct ProbeBoxAt {
        float x, z, yaw, hx, hz;
    };
    void probe_index(const gl::Program& to, const std::vector<ProbeBoxAt>& boxes);
    struct ProbeIndex {
        gl::GLuint tex = 0;
        float x0 = 0, z0 = 0, inv = 0;
        int w = 0, h = 0;
    };
    std::map<uint64_t, ProbeIndex> probe_indices_;
    // A probe's sets, read from its params once while they stand.
    struct ProbeSets {
        uint64_t stamp = ~uint64_t{0};
        std::map<std::string, Sh9> sets;
    };
    mutable std::unordered_map<const Element*, ProbeSets> probe_sets_;
    const std::map<std::string, Sh9>& sets_of(const Element& probe) const;
    // Baking (bake_probes): this view draws its room lit by the lamp `solo_`
    // alone, at 1 in white, nothing glowing, no light from all round, none
    // through its doorways - the probes, if it says, lit as the first
    // bounce saw them. A sun is baked from one of its ways (`solo_way_`,
    // sg::sun_ways; -1 a lamp), shining as from there.
    bool baking_ = false;
    Key solo_;
    int solo_way_ = -1;
    const std::vector<Sh9>* probe_override_ = nullptr;
    std::unique_ptr<GLWorldView> baker_;  // the view that bakes, kept
    std::unique_ptr<GLWorldView> lamp_seer_, sun_seer_;  // the view that draws lamps' cubes of distances (relight_probes), kept
    // The room seen every way from `at`, lit as baking says, as harmonics.
    Sh9 capture(const Spatial3D& room, const Vec3d& at, int size);

    // Relighting (relight_probes). What the scene shader writes instead of
    // light (uSurfaceOnly): 1 where, 2 facing, 3 scattering, 4 distance;
    // kTraceSurface, what a ray needs (src/gl/trace).
    int surface_only_ = 0;
    static constexpr int kTraceSurface = 5;
    // Light traced along rays through the world, for the eye's view, where
    // its look asks (src/gl/trace, docs/trace.md): made the first time one
    // does, and nothing at all before.
    friend class trace::Tracer;
    struct TracerGone {
        void operator()(trace::Tracer* t) const;
    };
    std::unique_ptr<trace::Tracer, TracerGone> trace_;
    bool trace_beside_ = false;  // the eye's view this frame draws its surfaces beside it, for rays traced after
    bool tracing();
    // The lamp a view is drawn from (its cube of distances): its own
    // fitting is not drawn.
    Key own_lamp_;
    // One view of a room, `fov` high and wide, `size` square, as the shader
    // writes it in `mode`, nothing nearer than `znear` - into `into` at
    // (`x`, `y`), on the card: what a relight is drawn from.
    void see_into(const Spatial3D& room, const Vec3d& at, const Vec3d& forward, const Vec3d& up, float fov, int size, int mode,
                  float znear, const gl::RenderTarget& into, int x, int y);
    // A target that lets go of what it holds with whatever holds it.
    struct OwnedTarget {
        gl::RenderTarget t;
        OwnedTarget() = default;
        OwnedTarget(const OwnedTarget&) = delete;
        OwnedTarget& operator=(const OwnedTarget&) = delete;
        ~OwnedTarget() { t.destroy(); }
    };
    // And a buffer on the card the same way (what is read back through it).
    struct OwnedBuffer {
        gl::GLuint id = 0;
        OwnedBuffer() = default;
        OwnedBuffer(const OwnedBuffer&) = delete;
        OwnedBuffer& operator=(const OwnedBuffer&) = delete;
        ~OwnedBuffer();
    };
    // And a texture (a room's reflection captures).
    struct OwnedTexture {
        gl::GLuint id = 0;
        OwnedTexture() = default;
        OwnedTexture(const OwnedTexture&) = delete;
        OwnedTexture& operator=(const OwnedTexture&) = delete;
        ~OwnedTexture();
    };
    // A lamp's light on a room's surroundings (per bounce, per box), kept
    // while it stands where it was and the shell is the same (`place`).
    struct LampLight {
        bool let_in = false;  // let in at an opening: its set is as it is, not at 1 in white
        Digest place, shell;
        std::vector<Sh9> sets;  // per box: its light come back off the room, all its bounces
        OwnedBuffer pbo;        // what is read back through, a frame on
        bool pending = false;   // worked out, not yet read back
        uint64_t done_at = 0;   // the relight it was last worked out at
        // How far it sees every way (a lamp's six faces in a row; a sun's one
        // view), drawn a face a frame for `drawing`.
        Digest drawing;
        int faces = 0;
        OwnedTarget far;
    };
    // All a room's relighting keeps (relight_room): what moves in it and
    // what stands still, its shell (a digest of all that stands still), what
    // each box sees of it, each lamp's light on that - and what is shown:
    // each box's sets, by lamp.
    struct RoomLight {
        uint64_t structure = ~uint64_t{0};
        std::vector<uint64_t> stamps;   // each thing's params, as last seen
        std::vector<uint64_t> seen_as;  // and a digest of what of them the probes see (all but `reflects`)
        std::unordered_set<Key> holding;  // the anchors drawn things hang from (an anchor of none is not seen)
        std::vector<uint32_t> still;    // for how many relights it has not moved
        std::unordered_map<Key, std::size_t> index;
        std::unordered_set<Key> hidden;  // what moves, and what hangs from it: not seen by the probes
        bool restless = false;           // which things move is not yet what `hidden` says
        uint32_t quiet = 0;              // relights since anything started moving or came to rest
        Digest shell;
        bool shell_known = false;
        Digest first_shell;              // the shell it was first seen as: the one kept on disk (only it is ever read back)
        int size = 0, bounces = 0;
        std::vector<ProbeBox> boxes;
        bool open = false;  // an open land's boxes round the eye (open_grid_of), not a room's
        // An open land's as it last was whole - shown while the boxes of the
        // cells the eye has gone on to are drawn, a face a frame.
        std::vector<ProbeBox> shown_boxes;
        std::vector<std::map<std::string, Sh9>> shown_sets;
        std::vector<Sh9> shown_let_in;
        // What each box sees, on the card, a box a row of six faces: where
        // each surface is, which way it faces, what of the light it
        // scatters; that lit by one light (`light`), and in harmonics (`sh`).
        OwnedTarget where, facing, scatter, light, sh, sh2;  // (sh, sh2: one bounce's harmonics, the next's)
        uint64_t calls = 0;  // relights so far
        Digest kept;         // the shell whose sets were last kept on disk
        std::vector<Light> let_in_lights;  // what its openings let in, as last looked at
        uint64_t let_in_seen = 0;          // the relight that was at
        std::vector<Digest> drawn;  // per box and face: the shell that was drawn for
        std::map<std::string, LampLight> lamps;
        std::vector<std::map<std::string, Sh9>> sets;  // per box, per lamp of the room's own (at 1, in white)
        std::vector<Sh9> let_in;                       // per box, all that its openings let in, as it is
        uint64_t revision = 0;                         // moves whenever the sets do
        // Its reflection captures (capture_rooms): each box's room seen every
        // way from its middle, lit as it stands - an octahedron's map a layer,
        // its smaller sizes blurred as a rougher surface blurs what it
        // mirrors; what each was taken of; the box being taken a face a frame
        // (-1: none) and its faces so far. And each lamp as a capture takes
        // it - not this moment's flicker: the most it has given lately, and
        // the relight it last gave any.
        OwnedTexture captures;
        int capture_layers = 0;
        std::vector<Digest> captured;
        int capturing = -1, capture_faces = 0;
        struct Steady {
            float peak = 0.0f;
            uint64_t lit = 0, seen = 0;
        };
        std::map<std::string, Steady> steady;
        Digest lamps_stand;  // the lamps as they stand (a capture is of them)
        // The room's lamps' light (power by brightness, summed) as they
        // stand, and as the captures were taken in - what is seen in them is
        // scaled by the light now over that (captures_to), so a lamp switched
        // off darkens what shines at once, not when the captures are taken again.
        float light_stand = 0.0f, light_taken = -1.0f;
        int lamps_out = 0, hurry = 0;  // how many are out; frames left of taking faces quickly
    };
    std::unordered_map<const Spatial3D*, RoomLight> room_light_;
    // Reflection captures (README *Reflections*): each room relit this frame
    // (relit_) whose look asks (`reflect.captures`) taken - all of it the
    // first time it is seen, and after that, where what a box's capture was
    // taken of has changed (its shell, a lamp moved, one out or on, or its
    // standing gone a half stop), a face a frame - drawn as the eye's view
    // is, with each lamp at its standing; and put on the scene program with
    // the room's probes (captures_to). kCaptureFace pixels a face; kept
    // kCaptureSize square, kCaptureLevels sizes (the scene shader's).
    static constexpr int kCaptureFace = 128, kCaptureSize = 256, kCaptureLevels = 6, kCaptureUnit = 19;
    void capture_rooms();
    // One face of a box's capture drawn (into capture_faces_, its place in
    // the row); the six folded into the box's layer, and blurred.
    void capture_face(const Spatial3D& room, RoomLight& rl, int box, int face);
    void fold_capture(RoomLight& rl, int box);
    void captures_to(const PlacedRoom& placed, const RoomLight* rl, int count);
    // A lamp as a capture takes it: its standing, or 0 if it has been out a
    // while (a flicker's dark moment is not out). -1: no capture knows it.
    float steady_power(const Spatial3D& room, const Element& lamp) const;
    std::vector<const Spatial3D*> relit_;
    bool capturing_ = false;  // a capture being drawn: lamps as they stand; no captures, mirrors or traced light in it
    gl::RenderTarget capture_seen_, capture_faces_, capture_source_;
    std::unique_ptr<gl::Program> capture_fold_prog_, capture_blur_prog_;
    gl::GLuint capture_fbo_ = 0;
    std::unique_ptr<gl::Program> relight_prog_, relight_sh_prog_;
    // A picture's smaller sizes made so a glint does not flood them (gl::glint_down_fs):
    // what a mirror or a capture is read blurred from.
    void glint_mips(gl::RenderTarget& t);
    std::unique_ptr<gl::Program> glint_prog_;
    gl::GLuint glint_fbo_ = 0;
    // (In a browser a size is drawn aside, then put in its place: WebGL
    // never draws into a picture whose next size up it reads.)
    gl::GLuint glint_aside_ = 0, glint_aside_fbo_ = 0;
    int glint_aside_w_ = 0, glint_aside_h_ = 0;
    // A light's own uniforms as light `i` of a program that lights
    // (lights_glsl): all but its shadow maps'.
    // (A sun's light times `sun_air`: as much as gets down through a planet's air.)
    static void lamp_to(const gl::Program& p, std::size_t i, const Light& l, const gl::Vec3& sun_air = gl::Vec3{1.0f, 1.0f, 1.0f});
    // What the views that relight do not draw (relight_room: what moves).
    const std::unordered_set<Key>* hidden_ = nullptr;
    // The view the views that relight draw for (relight_room): its ground as
    // it has it round its eye, its meshes and its pictures on the card are
    // theirs - not each sampling, sending and keeping its own of a land
    // kilometres wide and all that stands on it, again as the boxes move on.
    GLWorldView* home_ = nullptr;
    // A room relit: its boxes' surroundings drawn for the shell as it is,
    // and each lamp's light on them worked out where it moved - all of it
    // now (`all_now`, or the first time), else a frame's share: one box
    // drawn, or one lamp worked out.
    RoomLight& relight_room(const Spatial3D& room, const std::vector<ProbeBox>& boxes, int size, int bounces, bool all_now);
    // Before a frame is drawn, each room seen relit (light_rooms), and what
    // it holds for the scene shader (live_light: the view on the screen's).
    void light_rooms(const std::vector<PlacedRoom>& rooms);
    const RoomLight* live_light(const Spatial3D& room) const;
    // The boxes of a room's declared probes, as relighting takes them.
    std::vector<ProbeBox> declared_boxes(const Spatial3D& room) const;

    // How much of a doorway's opening (half `half_w` across, `half_h` high)
    // the things of its room standing in it cover, 0 to 1: each box near the
    // opening's plane, seen square on to it - the most any one of them does
    // (a door's panels lie on its slab: covering the same, not more). A door
    // shut in its frame covers it all; swung open it is edge on, and covers
    // a sliver. `shut`: something lying flat in the opening fills it.
    float covered(const Spatial3D& room, const Element& portal, const Pose& door, float half_w, float half_h, bool& shut) const;

    // Every lamp that lights these rooms, strongest first: the first six of
    // their own get shadow maps (`shadowed` of them; one each, or six - a
    // face of a cube each - for a lamp with no cone, while the array holds
    // them), the rest light without casting. What comes in through their
    // doorways goes after the shadowed, before their fainter own.
    std::vector<Light> read_lights(const std::vector<PlacedRoom>& rooms, std::size_t& shadowed);

    // The doorway in `guest` that leads back to `host` - the one being looked
    // through. Its plane is where the portal view has to start, or the wall it
    // is set into hides everything; and it must not be drawn in that view, or
    // seen from the virtual camera it fills the whole frame.
    static bool is_screen(const Element& e) { return e.params.num(Key{"screen"}, 0.0) > 0.5; }

    static bool same_eye(const Element& a, const Element& b);

    const Element* back_portal(const Spatial3D& guest, const Spatial3D& host) const;

    // Shadow pass plus scene pass for one room, into one target. `depth` is the
    // portal recursion level: a room seen through a window does not itself open
    // further windows.

    // How far the eye at `eye` sees in these rooms: the first one's `far` -
    // and, where rooms are made one space with it, out to the far end of
    // every one of them, whatever its own says: a room joined to the one
    // stood in is never cut off black where the first room's sight ends.
    float far_of(const std::vector<PlacedRoom>& rooms, const gl::Vec3& eye) const;
    void draw_world(const std::vector<PlacedRoom>& rooms, const Camera& cam, float aspect,
                    gl::RenderTarget& target, int depth, float znear, Key skip_portal = Key{},
                    const std::vector<HalfSpace>& clips = {});

    // Where each element is, and each box's matrix: the shadow passes, the
    // scene and any view through a portal all ask, every frame. Kept from
    // frame to frame, and worked out again only when the element's
    // parameters, or those of what it hangs off, have changed - each change
    // is a new stamp, so their stamps together say whether it could have.
    struct Placed {
        uint64_t stamp = 0;
        bool posed = false, boxed = false, recorded = false, hashed = false;
        uint64_t where = 0;  // its box and its shape, as a shadow map sees it
        // The sphere that holds it in the world, kept while its room stands where it did.
        uint64_t held_in = 0;
        gl::Vec3 held_at;
        float held_r = 0;
        Pose pose;
        RoomMatrix box;
        std::array<float, gl::Mesh::kInstanceFloats> record{};  // as a batch carries it
        // A lamp's light, read with its room placed as `lit_at` says.
        bool lit = false;
        Pose lit_at;
        DrawLight light;
    };
    static uint64_t chain_stamp(const State& st, const Element& e);
    Placed& placed_of(const State& st, const Element& e) const;
    Pose pose_of(const State& st, const Element& e) const;
    const RoomMatrix& box_matrix(const State& st, const Element& e) const;
    // What a thing hangs off, as last found: the thing and each anchor up
    // from it, with the stamp each had, in the room's structure as it was.
    // While the structure and every one of those stamps hold, the anchors
    // are the same anchors (no name in the chain was changed) and their
    // stamps together, chain_stamp's, are the same - so asking again is a
    // comparison of stamps, not a search by name.
    struct Chain {
        uint64_t structure = ~uint64_t{0};
        uint64_t stamp = 0;
        std::size_t links = 0;
        std::array<const Element*, 9> link{};
        std::array<uint64_t, 9> seen{};
    };
    // Each thing's mesh, by its stamp - and, drawn as a model, by the
    // model's making (made again, the thing's params need not change), the
    // model's name read once for the stamp.
    struct ShapeMemo {
        uint64_t stamp = 0, made = 0;
        const gl::Mesh* mesh = nullptr;
        bool modelled = false, skinned = false;  // a model; one its joints move (Spatial3D::skin_model)
        Key model;
        // What the mesh was found from (find_shape reads these and nothing
        // else of the thing): a thing whose stamp moved but not these - one
        // carried, one recoloured - has the same mesh.
        std::string shape_name, model_name;
        double taper = 1.0, bevel = 0.0, sx = 1.0, sy = 1.0, sz = 1.0;
    };
    struct PlacedSlot {
        Placed placed;
        Chain chain;
        ShapeMemo shape;
        // Where its box stood before it last moved, and in which frame it
        // moved: the first frame of a thing's motion knows where it came from.
        RoomMatrix before;
        uint64_t moved_in = 0;
    };
    uint64_t chain_stamp(const State& st, const Element& e, Chain& memo) const;
    Placed& placed_in(PlacedSlot& slot, const State& st, const Element& e) const;
    // Each thing's slot, by where the thing is: an open table of addresses
    // to slots that never move once made (asked thousands of times a frame).
    PlacedSlot& slot_of(const Element& e) const;
    mutable std::vector<std::pair<const Element*, uint32_t>> placed_index_;
    mutable std::deque<PlacedSlot> placed_;

    static Key terrain_kind() {
        static const Key k{"terrain"};
        return k;
    }

    // The sky: a sphere round the viewer, inside the far plane, unlit.
    void draw_sky(const Camera& cam, float zfar);


    // Keep the ground centred on the viewer. When they have moved a grid step
    // the ground is resampled in the background, and the ground already there
    // is drawn until it is ready - it is only a step off centre, and the frame
    // never waits for it. Only with no ground yet, or after the element asks
    // (`rev`, as when a desert shifts its origin), does the frame wait.
    void ensure_terrain(const Element& e, const Camera& cam);

    void draw_terrain(const State& st, const Element& e);
    // A land's ground as this view draws it: its own, or ground_from_'s.
    const TerrainMesh* ground_of(Key terrain_element) const;
    // A land's ground or water says what its picture is (`splat`): bound,
    // and the uniforms that read it set (sg::terrain); false if it says none.
    bool bind_land(const State& st, const Element& e);
    void unbind_land();
    // A land laid with photographed beds (`bed0`..`bed3`, where each lies:
    // `beds`): their pictures stacked once, bound, and the uniforms that read
    // them set; false if it has none (or a picture it names is not there).
    bool bind_beds(const State& st, const Element& e);

    // A doorway (a portal bound to another room) has no solid frame in the
    // shadow pass: light should pass between the rooms.
    bool is_doorway(const State& host, const Element& e) const;

    // A mesh is a box unless it says otherwise: `shape` = "cylinder" (standing
    // on y; sx and sz are its diameters) or "sphere". All three share the same
    // unit size, so the same model matrix places any of them.
    //
    // A box may have `bevel`: its edges rounded to that many metres, as made
    // things' edges are, so they catch the light. A box or a cylinder may
    // have `taper`: the top that fraction of the bottom's width (a lamp's
    // shade, the back of a tube). Those are made once for each size and kept.
    const gl::Mesh& shape_of(const State& st, const Element& e) const;
    const gl::Mesh& shape_plain(const State& st, const Element& e) const;
    const gl::Mesh& find_shape(const State& st, const Element& e) const;

    // Boxes sit on the floor: y is the base, not the centre. The pose comes from
    // world_pose, so an anchored element follows its group for free. A mesh may
    // be tipped (pitch) and turned about its own length (roll) as a panel is,
    // pivoting on its centre; untilted, it stands on its base as always.
    RoomMatrix box_model(const State& st, const Element& e) const;

    // A panel hangs upright unless it says otherwise: `pitch` tips its face up
    // (a sheet lying on a desk faces the ceiling at pitch = pi/2) and `roll`
    // turns it in its own plane (a photo pinned crooked). Doorways ignore both;
    // they are hinged on the vertical, like the walk through them.
    static gl::Mat4 panel_turn(const Pose& pose, const Element& e);
    // A placement as a matrix (what set_frame puts the frame to).
    static gl::Mat4 frame_of(const Pose& p);

    // The way a panel's face points: its heading, raised by its pitch.
    static gl::Vec3 panel_normal(const Pose& pose, const Element& e);

    // A framed panel (the default) is mounted on a board; `frame = 0` makes it
    // a bare sheet - paper, a print - `thick` metres thick, in its own r/g/b.
    static bool framed(const Element& e) { return e.params.num(Key{"frame"}, 1.0) > 0.5; }
    static float sheet_thickness(const Element& e);

    RoomMatrix portal_frame_model(const State& st, const Element& e) const;

    // `local` is in the room's own coordinates. The room's placement is applied
    // here, once, and the unplaced matrix goes to the shader as well so that
    // procedural surfaces stay put when the viewer changes rooms.
    void draw_solid(const RoomMatrix& local, const gl::Vec3& albedo, float roughness,
                    float surface, float emissive = 0.0f, float highlight = 0.0f);

    static bool has_walls(const State& st);

    // A state that places its own wall elements gets only a floor and a
    // ceiling from its room_* parameters; one that does not gets the whole
    // implicit box, which is all a single-room scene needs.
    // What the camera can see: the six planes of its view, each as ax + by +
    // cz + d >= 0 inside (read off the view-projection's rows).
    using Frustum = spatial::ConvexVolume;
    static Frustum frustum_of(const gl::Mat4& vp);
    // Whether anything of a box - the unit cube `local` places, in this
    // room's frame - can be in view. A ball round it, a little generous, is
    // tested: what is wholly outside the view is not drawn, which is most of
    // a room when you lean into a screen.
    struct DrawBound {
        const Element* element=nullptr;
        uint64_t stamp=0;
        spatial::Aabb bounds;
        gl::Vec3 centre;
        float radius=0;
    };
    struct DrawPlan {
        Visibility visibility;
        std::vector<std::size_t> unbounded, portals;
        std::vector<DrawBound> bounds;
        gl::Mat4 frame;
        bool framed=false;
        std::size_t indexed=0;  // how many things its index holds: made again only when one came, went, or first moved
        // What has moved: culled each on its own, out of the index - so
        // snow falling, a thing carried, does not make the index again.
        std::vector<char> mover;
        std::vector<std::size_t> movers;
        // Each thing's slot, by its place in the room, while it is the thing
        // there (bounds[i].element): no search by address for each, each view.
        std::vector<PlacedSlot*> slots;
    };
    std::unordered_map<const Spatial3D*, DrawPlan> draw_plans_;
    // What of a room the view sees. A copy of a space that wraps (`shift`,
    // how far it is from the room as just planned) is that room moved: its
    // things are those, seen by the view moved back - nothing planned again.
    std::vector<std::size_t> plan_draws(const Spatial3D& room, const Frustum& view, const gl::Vec3* shift = nullptr);
    DrawBound query_bounds(const RoomMatrix& local) const;
    bool declared_world(const State& host, const Element& portal, const Spatial3D& guest) const;
    bool declared_feed(Key portal, const Spatial3D& guest) const;
    bool declared_surface(const Element& portal, const Surface2D& surface) const;
    struct SurfaceAccess {
        const StateGraph* graph=nullptr;
        const Surface2D* surface=nullptr;
        uint64_t revision=0, stamp=0;
        bool allowed=false;
    };
    mutable std::unordered_map<const Element*, SurfaceAccess> surface_access_;
    // The same for a world shown in a portal, and a portal's signal: asked
    // many times a frame, answered once while the graph and the portal stand.
    struct WorldAccess {
        const StateGraph* graph = nullptr;
        const State* host = nullptr;
        const Spatial3D* guest = nullptr;
        uint64_t revision = 0, stamp = 0;
        bool allowed = false;
    };
    mutable std::unordered_map<const Element*, WorldAccess> world_access_;
    struct SignalOf {
        const StateGraph* graph = nullptr;
        uint64_t revision = 0, stamp = 0;
        Key signal;
    };
    mutable std::unordered_map<const Element*, SignalOf> signal_memo_;

    // The one place a room's placement is applied.
    void set_model(const RoomMatrix& local);

    void draw_room(const Spatial3D& world);

    void draw_wall(const RoomMatrix& model, const gl::Vec3& color) {
        draw_solid(model, color, 0.9f, 2.0f);
    }

    // A wall element: level geometry placed by hand (or by an anchor), rather
    // than the implicit shell a plain room gets.
    void draw_wall_element(const State& st, const Element& e);

    // `surface` picks the material: 3 (the default) crate planks, 4 wood,
    // 5 brushed metal, 6 moulded plastic, 7 fabric, 0 plain.
    // --- batches: things of one shape, drawn in one call --------------------------------
    struct Batch {
        const gl::Mesh* mesh;
        std::vector<float> data;  // gl::Mesh::kInstanceFloats a thing
        BoundSurface* skin = nullptr;  // a texture all of them wear, each in its own frame
        bool ordered = false;          // laid nearest first already (strewn things, by their cells)
    };
    // Things strewn by the many (WorldStrewn.cpp): a strewn element's
    // placings laid into cells of the ground, each its instance record -
    // made again only when its placings are made again or it moves.
    struct StrewnCells {
        uint64_t made = 0;
        struct Cell {
            gl::Vec3 lo, hi;
            std::vector<float> records;
        };
        std::vector<Cell> cells;
    };
    std::unordered_map<uint64_t, StrewnCells> strewn_;
    std::vector<std::pair<float, std::size_t>> order_strewn_;
    const StrewnCells& strewn_cells(const Spatial3D& room, const Element& e);
    // Its cells within `far` of the eye and in `view` (none: every way) into
    // its model's batch, nearest first.
    void strewn_into(const Spatial3D& room, const Element& e, const Frustum* view, float far);
    // A mesh wearing a texture in its own frame goes with the others of its
    // shape wearing the same one: its frame is its own matrix.
    bool batch_skinned(const State& st, const Element& e);
    // Its matrix and material, as an instance of its batch (kept until it moves).
    void append_record(const State& st, const Element& e, Batch& b);
    // A thing's instance record, as a batch carries it (made once a stamp).
    const std::array<float, gl::Mesh::kInstanceFloats>& record_of(const State& st, const Element& e);
    // The still things of a room merged, cell by cell (Quality::proxies): each
    // cell's members (by their index in the room), what each was when merged,
    // and their corners in two meshes - boxes, whose far sides are not drawn,
    // and the rest - each corner carrying its thing's record.
    struct ProxyCell {
        std::vector<std::size_t> candidates;  // what stands in it that may be merged (by what it is)
        std::vector<std::size_t> members;     // what was, when it was last merged
        std::vector<uint64_t> stamps;
        gl::Mesh boxes, others;
        bool merged = false, any_boxes = false, any_others = false;
        // Where each member's corners are in its mesh, and the ball round it
        // in its room (x y z, radius), for culling on the card: a mesh's
        // members, then the draws the card says to itself for them.
        std::vector<float> spans[2], balls[2];
        gl::GLuint ball_buffer[2] = {0, 0}, span_buffer[2] = {0, 0}, draws[2] = {0, 0};
        uint64_t changed = 0;  // the frame a member was last found changed (0: none since it was merged)
    };
    static constexpr std::size_t kProxyCorners = 512;            // a thing of more corners is drawn with others of its shape
    static constexpr std::size_t kProxyCellCorners = 64 * 1024;  // and no cell merges more
    int proxy_budget_ = 0;                                       // cells that may still be merged this frame
    // Warming ahead: each world's things still to be made ready, a few a frame.
    std::deque<std::pair<Spatial3D*, std::size_t>> ahead_;
    std::set<const Spatial3D*> warmed_;  // worlds warmed (whole, or ahead)
    mutable bool making_ahead_ = false;  // (what is made now is made ahead - or in warm - not late)
    void warm_some();
    struct RoomProxies {
        uint64_t structure = 0;
        std::vector<std::unique_ptr<ProxyCell>> cells;
        std::vector<char> skip;      // (this draw's: members of the cells drawn whole)
        std::vector<uint64_t> last;  // each thing's stamp when last merged (one changed since stays out once)
    };
    std::map<const Spatial3D*, RoomProxies> proxies_;
    RoomProxies* proxies_in(const Spatial3D& room);
    void merge_cell(const Spatial3D& room, RoomProxies& rp, ProxyCell& c);
    void draw_proxies(const std::vector<const ProxyCell*>& cells);
    // Culling on the card (Quality::gpu_cull): whether it can, its program,
    // and the view's planes (each x y z w, in the room's frame) it culls by.
    bool gpu_culls();
    gl::GLuint cull_program_ = 0;
    int gpu_cull_state_ = 0;  // 0 not asked, 1 can, -1 cannot
    void cull_on_card(const ProxyCell& c, int which);
    // A thing's corners as its mesh has them (find_shape's, made again on the processor).
    std::vector<float> corners_for(const State& st, const Element& e) const;
    void upload_skin(BoundSurface& bound);
    // The surface's picture on the card as it is now: packed, while it is the
    // picture that was packed; its pixels, once it has changed.
    void refresh(BoundSurface& bound);
    // Every texture bound, packed (warm).
    void pack_skins();
    // `hand` run on every core, `jobs` the most that are worth one each,
    // this thread answering the window meanwhile.
    static void on_hands(const std::function<void()>& hand, std::size_t jobs);
    // ... and every one made on the card, its maps too (prepare, warm).
    void ready_skins();
    // A thing is drawn with the others of its shape unless it wears a skin (a
    // surface bound to it) or is being pointed at.
    bool instanceable(const Element& e) const;
    // What a mesh wears and in whose frame: itself, or a thing it hangs from
    // (its `parent`s) that a texture is embedded in - all its parts as one.
    const Element* skin_holder(const State& st, const Element& e) const;
    struct SkinFrame {
        uint64_t frame = ~uint64_t{0};
        gl::Mat4 to_unit;
        gl::Vec3 size{1, 1, 1};
    };
    mutable std::unordered_map<const Element*, SkinFrame> skin_frames_;
    // The room's frame to the unit box of the thing that wears a texture: a
    // mesh's own box, or the box round all of a thing's parts, in its turn.
    const SkinFrame& skin_frame(const State& st, const Element& holder) const;
    void batch_crate(const State& st, const Element& e);
    Batch& batch_for(const gl::Mesh& mesh, BoundSurface* skin = nullptr);
    // One more of `mesh` to draw, at `local` in the room being drawn.
    void batch(const gl::Mesh& mesh, const gl::Mat4& local, const gl::Vec3& albedo, float roughness, float surface,
               float emissive, float highlight, float mirror);
    // Everything batched, drawn: a call for each shape, in the room's frame.
    void flush_batches(const gl::Program& p, bool scene);
    // A batch's things in the order the eye meets them, the nearest first:
    // what stands behind is then refused by depth before it is shaded.
    void nearest_first(std::vector<float>& data);
    std::vector<std::pair<float, uint32_t>> order_;
    std::vector<float> sorted_;

    static bool is_sprite(const Element& e);
    // One of its state's pictures, made current on unit 0 - false if it keeps
    // none by that name.
    bool bind_picture(const State& st, const std::string& name, bool data = false);
    // One of its pictures worn through a model's own uv as a photograph is:
    // smooth, mipmapped, packed where the quality packs, laid again past its
    // edges - its colour (sRGB) or a map of it (linear: a normal or surface
    // map), made current on `unit`. False if the state keeps none by that name.
    bool bind_worn(const State& st, const std::string& name, bool srgb, int unit);
    // What a thing with `skin` wears, made current on unit 0: a picture
    // tiled as pixel art, or worn through its uv - smoothly where it says it
    // is a photograph (`smooth`, or it has a normal or surface map of its own).
    bool bind_skin(const State& st, const Element& e);
    // The ways along a thing's faces its normal map is laid by.
    static std::vector<float> tangents_of(const State& st, const Element& e);
    // Whether a texture asks its wearers' shapes of their wear (edge, dirt in
    // hollows and creases, moss); and, if it does, the mesh `e` is drawn with
    // given it (render::wear), once - a model wearing it whose wear was not
    // made before the first frame.
    static bool reads_shape(const ::sg::Texture& tex);
    static void wear_shape(const State& st, const Element& e, const gl::Mesh& mesh, const ::sg::Texture& tex);
    // A thing cut out of its picture (`cutout` > 0, with a `skin`), drawn
    // after the rest with the program that may cut (cutout_of), as a sprite is.
    static bool cuts_out(const Element& e);
    // Every picture the things of `worlds` wear through their uv as
    // photographs, packed on every core (kept on disk by their pixels) and
    // made on the card before any is drawn (warm): none is made in a frame.
    void ready_worn(const std::vector<Spatial3D*>& worlds);
    // A sprite: its picture on a flat card at its place, turned to the eye -
    // round about the upright, or (`face`) wholly, to lie square to the view.
    void draw_sprite(const State& st, const Element& e);

    void draw_crate(const State& st, const Element& e);

    // What stands half through a doorway is half in each room, and seen
    // whole from either: drawing a room, the things of the room beyond each
    // seam that admits things (Channel::Objects) whose bounds cross the
    // doorway are drawn too, carried by the seam's own transform and cut to
    // this room's side of it - as a door's leaf hangs in both (`straddle`).
    // Read from the room beyond, through the declared seam; nothing copied.
    void draw_straddlers(const PlacedRoom& placed, const Spatial3D& room);

    // A lamp hangs from the ceiling in a housing, unless `fixture` is 0: then
    // it is only light, for a lamp whose body is modelled elsewhere.
    void draw_lamp(const Spatial3D& world, const Element& e);

    void draw_portal(const State& st, const Element& e, int depth, const gl::RenderTarget& target,
                     bool frame_only = false);

    // Occlusion, at full resolution: the depth resolved, the occlusion
    // found and blurred along surfaces, and laid over the scene into `lit_`.
    void run_ao(float strength, float radius);
    // The light from all round near each surface, gathered in radiance
    // cascades over the depth (src/gl/WorldCascades.cpp; the composite's
    // `gi.cascades`): in place of the occlusion above - what stands near
    // shuts out the room's light, as the probes hold it, the way it stands,
    // and gives back its own; laid over the scene into `lit_`.
    void run_cascades(float strength);

    void run_bloom();

    // The eye's adjustment (settle_exposure): measured from the scene's
    // light into a small picture whose mipmaps average it, read back a frame
    // late (or at once, settling), and eased to by the interval handed in.
    struct Exposure {
        gl::RenderTarget meter;
        gl::GLuint pbo[2] = {0, 0};
        bool asked[2] = {};
        int next = 0;
        double ev = 0.0, target = 0.0;  // stops opened by now, and as the last measure says
        bool known = false, settle = false;
        float weight = 0.0f;  // how much the look on screen says auto (it fades as looks do)
    };
    static constexpr int kMeterW = 128, kMeterH = 64, kMeterLevels = 8;  // 128 x 64 down to 1 x 1
    Exposure exposure_;
    std::unique_ptr<gl::Program> meter_prog_;
    // At the start of the eye's frame: what was measured last frame, eased to.
    void adapt_exposure();
    // After the scene is drawn: measured, to be read the next frame - or at
    // once, when settling.
    void meter_exposure();
    // Where a measure (the meter's last level: the weighted log, the weight) puts the eye.
    double exposure_target(const float rgba[4]) const;
    // What the eye's adjustment multiplies a look's `uExposure` by in this
    // view: its own, the eye's (a doorway drawn in its own look), or none (a screen).
    float exposure_gain() const;

    // The wide glow (bloom_down_fs): the tight bloom taken down the chain and
    // back up, each level adding its own, then mixed into the tight bloom by
    // `wide` - how much of the glow spreads far rather than near.
    void run_wide_bloom(float wide);

    // The last pass, and the one a change of look is most visible in. Every
    // program in the blend on screen runs, and they are averaged by weight, so
    // a change of shader is as continuous as a change of number: it dissolves,
    // and a dissolve turned back half way dissolves back.
    void composite(int fb_w, int fb_h);

    // --- looks ------------------------------------------------------------------
    // The fading itself is GL-free and lives with the looks (LookFader); what
    // is here is only what a GL renderer does with it.
    using Mix = LookMix;

    static Key view_key() { return Key{"<view>"}; }

    // Real time by default; a fixed step makes headless frames reproducible.
    void advance_fades();

    const LookState& look_of(const State& s) const { return fader_.look_of(graph_, s); }
    Mix mix(Key who, const LookState& target) { return fader_.mix(who, target); }
    // Worlds shown last frame through a doorway in their own look, and the
    // world the viewer was in: come into one of them, its look is already on
    // the screen, and is taken at once.
    std::vector<const Spatial3D*> own_shown_, own_shown_now_;
    const Spatial3D* last_world_ = nullptr;

    double value(const LookState& l, Key pass, Key k, double fallback) const {
        return fader_.value(l, pass, k, fallback);
    }

    double setting(const Mix& m, Key pass, const char* name, double fallback) const {
        return fader_.value(m, pass, Key{name}, fallback);
    }
    // The light from all round near each surface, as the blend on screen
    // has it: each look's own `gi.cascades` and `ao` where it says one
    // (saying one, it has not asked for the other), else the machine's
    // (Quality::indirect).
    struct Indirect {
        double cascades = 0.0, ao = 0.0;
    };
    Indirect indirect(const Mix& m) const;
    // A world's own weather over what its look says of it: the world's
    // `weather.<name>`, where it says (set by its own laws as its time
    // goes: the clouds, the haze, the air - what the weather is), else its
    // look's scene setting `name` (how a world without weather of its own is
    // shown).
    double weather(const State* world, const Mix& m, const char* name, double fallback) const;

    // Every uniform the standard look and the looks in the blend give this
    // pass, weighted, and set. `name.x/.y/.z` components become a vector.
    // The attended state's look, over whatever was set: each scalar uniform
    // its looks name, as the blend on screen has it.
    void apply_attended(const gl::Program& p, Key pass);

    void apply_uniforms(const gl::Program& p, const Mix& m, Key pass);

    // The program for one pass of one look. Programs are shared by source, so
    // looks that only change numbers all use the built-in ones; a look's slot
    // remembers its source, so a shader edited while running is picked up.
    const gl::Program* program_for(const LookState& look, Key pass);

    const std::string& source(const LookState& look, Key pass, Key which) const;

    const gl::Program* shared_program(const std::string& vs, const std::string& fs,
                                      const std::string& tag, std::string& error);

    // Compile a look's passes and hold them to what this renderer feeds them.
    void check_look(const LookState& look, std::vector<std::string>& out);

    static const char* clip_uniform(int i);

    // Shadow uniform names (where each map sees from, its bias), built once.
    static const char* shadow_uniform(std::size_t i);

    // Light uniform names, built once: they are asked for every frame.
    static const char* light_uniform(std::size_t i, int field);

    struct PassProgram {
        std::string vs, fs;
        const gl::Program* program = nullptr;
        std::string error;
    };

    struct VectorUniform {
        std::string name;
        float v[3];
        int n;
    };

    GLQuality q_;
    const render::Graphics* graphics_ = nullptr;  // the state it draws by, if one (follow)
    uint64_t graphics_stamp_ = 0;                 // which of its settings were last read
    int msaa_ = 0;  // what the driver gave of q_.msaa
    bool ready_ = false;
    int target_w_ = 0, target_h_ = 0;

    // Looks, and the programs they compile to.
    const StateGraph* graph_ = nullptr;
    // What the graph says is worn, bound by itself (prepare(StateGraph&)):
    // the graph it reads, the revision it last read it at, and the portals
    // it bound (never one bound by hand).
    StateGraph* wearing_ = nullptr;
    uint64_t worn_at_ = ~uint64_t{0};
    std::set<Key> worn_;
    void bind_worn();
    // Drawn as the far side of an own-look doorway: what is cut away (the
    // near side of that doorway's plane), and the doorway left out.
    std::vector<HalfSpace> own_clips_;
    Key own_skip_;
    // And the part of the screen it is seen in (the doorway's rect, with a
    // margin): only that of its own scene is drawn.
    Rect own_seen_{-1, -1, 1, 1};
    // What bind_seams bound, and at which revision of the graph.
    std::vector<Key> seam_bound_;
    uint64_t seams_at_ = ~uint64_t{0};
    LookState standard_;
    std::unordered_map<Key, std::pair<std::string, std::string>> builtin_;
    std::unordered_map<std::string, std::unique_ptr<gl::Program>> programs_;
    // Each program's sources, and its twin for pictures cut out of their
    // cards (SG_CUTOUT): the same program, shading after the depth test.
    std::unordered_map<const gl::Program*, std::pair<std::string, std::string>> sources_of_;
    std::unordered_map<const gl::Program*, const gl::Program*> cutout_;
    // A scene program's twin for a view traced (SG_TRACED: src/gl/trace) -
    // the program a view not traced draws with has none of it.
    std::unordered_map<const gl::Program*, const gl::Program*> traced_;
    const gl::Program* traced_of(const gl::Program& p);
    const gl::Program* cutout_of(const gl::Program& p);
    std::unordered_map<Key, std::unordered_map<Key, PassProgram>> resolved_;
    LookFader fader_{standard_};
    Mix post_{{{&standard_, 1.0f}}};
    std::vector<std::pair<const gl::Program*, float>> programs_in_mix_;
    const gl::Program* scene_ = nullptr;  // the scene program currently bound
    std::vector<Key> uniform_keys_;
    std::vector<VectorUniform> vectors_;
    LookStats stats_;
    bool preparing_ = false;
    double dt_ = 0.0;
    // The time its shaders move by (`uTime`: water, clouds, stars, grain):
    // declared own_time or the world's Temporal line, so time that stands still
    // stands still in every pass too.
    double world_time_ = 0.0;
    double fixed_step_ = 0.0;

    gl::Mesh cube_, quad_, cylinder_, sphere_;
    // The cube cut finer, for a box that bends (`bend`); a panel's quad cut
    // into columns, for one that curls (`curl`).
    gl::Mesh bent_, curled_;
    // A tube's face, domed (a crt panel's `bulge`, metres): the panel's quad
    // as a grid lifted to a dome at its size, made once a size.
    std::map<std::tuple<int, int, int>, gl::Mesh> domes_;
    const gl::Mesh& dome_of(float w, float h, float bulge);
    mutable std::unordered_map<std::string, gl::Mesh> shaped_;  // bevelled and tapered, by size
    // Each model a state keeps, as a mesh: by the state and the model's
    // name, made again when the model is (by its making, `model_revision`).
    // A model first seen is sent to the card once for all that are the same
    // to the last corner (`shared`, by what it is: the same lamp in every
    // street, the same door in every room); one made again after has a mesh
    // of its own (`own`), changed in place as it is made again.
    struct ModelMesh {
        uint64_t revision = 0;
        gl::Mesh own;
        const gl::Mesh* shared = nullptr;
        const gl::Mesh& mesh() const { return shared ? *shared : own; }
    };
    mutable std::map<std::pair<const State*, std::string>, ModelMesh> model_meshes_;
    // Skins' meshes, their corners as bound (one a skin, sent once), posed on
    // the card from where their joints are (gl::Mesh::pose).
    mutable std::map<std::pair<const State*, std::string>, ModelMesh> skin_meshes_;
    static bool skinned(const Element& e);  // drawn as a skin its joints move
    // A model's meshes with fewer faces (Quality::lod, sg::shapes::fewer),
    // each with how far it moves the surface (in the model's own units), the
    // coarsest last: made in warm, by the mesh they stand for.
    struct Fewer {
        gl::Mesh mesh;
        float error = 0.0f;
    };
    mutable std::map<const gl::Mesh*, std::vector<std::unique_ptr<Fewer>>> fewer_;
    // Made by a hand of their own, below the frame's priority, from the
    // models warm found (their corners copied: a model made again meanwhile
    // is another), and given to the card a few a frame as they are done
    // (take_fewer) - never waited for: until then a model is drawn whole.
    struct FewerWork {
        struct Job {
            const gl::Mesh* mesh;
            std::vector<float> corners;
        };
        std::vector<Job> jobs;
        std::vector<std::pair<const gl::Mesh*, std::vector<std::vector<float>>>> done;
        std::mutex lock;
        std::atomic<bool> stop{false}, finished{false};
        std::thread hand;
        ~FewerWork() {
            stop = true;
            if (hand.joinable()) hand.join();
        }
    };
    std::unique_ptr<FewerWork> fewer_work_;
    void take_fewer();
    static constexpr std::size_t kFewerCorners = 3 * 400;              // a model of fewer faces is drawn whole
    static constexpr float kFewerErrors[3] = {0.002f, 0.006f, 0.02f};  // how far each may move its surface
    // What a thing is drawn with on this picture: its shape - or, far enough
    // off, the coarsest of its fewer that moves it less than half a pixel.
    const gl::Mesh& shape_seen(const State& st, const Element& e) const;
    // The meshes models first seen share, by what they are made of (their
    // corners' digest and count); never changed once sent.
    struct CornersKey {
        uint64_t a = 0, b = 0, n = 0;
        bool operator==(const CornersKey& o) const { return a == o.a && b == o.b && n == o.n; }
    };
    struct CornersHash {
        std::size_t operator()(const CornersKey& k) const { return static_cast<std::size_t>(k.a ^ (k.b * 0x9e3779b97f4a7c15ull) ^ k.n); }
    };
    mutable std::unordered_map<CornersKey, std::unique_ptr<gl::Mesh>, CornersHash> meshes_made_;
    // Corners by what they are: 128 bits of every one of their bits, and how many.
    static CornersKey corners_key(const std::vector<float>& corners);
    // Each picture a state keeps, as a texture - painted again when the
    // picture is.
    struct PictureTexture {
        gl::Texture texture;
        uint64_t revision = ~uint64_t{0};
    };
    // A picture as pixel art (sampled nearest, in colour), and as data (a
    // land's shares or depths: smooth, linear) - two textures of one picture.
    std::unordered_map<const Spatial3D::Picture*, PictureTexture> picture_textures_, data_textures_;
    // ... and as a photograph worn through a model's uv: its colour (sRGB)
    // and its maps (linear) - by the picture and which.
    std::map<std::pair<const Spatial3D::Picture*, bool>, PictureTexture> worn_textures_;
    // A land's beds stacked: colour with height, normal with roughness - made
    // again when any picture of theirs is (`made`: each picture's revision).
    struct BedArrays {
        gl::PictureArray color, normal;
        std::vector<uint64_t> made;
    };
    std::map<Key, BedArrays> beds_;
    // The view whose pictures every view it made wears (the first).
    GLWorldView& pictures_home();
    // The caster for a thing cut out of its picture (gl::depth_cut_vs/fs).
    const gl::Program* cut_caster_ = nullptr;
    gl::Vec3 cam_forward_{0, 0, -1}, cam_up_{0, 1, 0};  // and which way it looks
    gl::FullscreenTriangle screen_;
    // Shadow maps, a set for each world drawn, and what each was drawn of.
    std::vector<Batch> batches_;  // kept from frame to frame, emptied as drawn
    // Which batch is whose (its mesh and its skin), by place in batches_.
    std::map<std::pair<const void*, const void*>, std::size_t> batch_index_;
    bool batch_frames_ = false;   // a doorway's frame goes with the others of its shape (a copy of a space that wraps)
    gl::InstanceBuffer instances_;
    std::vector<float> instance_stream_;  // every batch of a flush, one after another: sent at once

    struct ShadowSet {
        gl::ShadowArray array;  // a layer for each light that casts, made as wanted
        // What stands still, kept apart (a layer for each light that has
        // something moving in it): a map is this laid under what moves, so
        // a thing that moves every frame costs its own few draws and a copy,
        // not the whole room's casters drawn again.
        gl::ShadowArray still;
        uint64_t sig[kShadowMaps] = {};  // what each map holds (0: never drawn)
        gl::Mat4 vp[kShadowMaps];  // the box each map was drawn for
        uint64_t ident[kShadowMaps] = {};  // which light, as far as what a map holds goes
        uint64_t still_at[kShadowMaps] = {};  // the flip clock when what stands still was laid (0: not laid)
        uint64_t layout[kShadowMaps] = {};  // and the rooms' casters it was laid from
        uint64_t movers[kShadowMaps] = {};  // what moves, as drawn over it (0: nothing)
        bool base[kShadowMaps] = {};  // `still` holds what stands still, for this map
        int mrect[kShadowMaps][4] = {};  // the pixels of the map what moves was drawn on
        uint32_t waits[kShadowMaps] = {};  // frames each has stood out of date
        uint64_t held[kShadowMaps] = {};   // the frame a light last had its map in each layer
        uint64_t used = 0;  // the frame a view last asked for it
        void forget();  // every map to be laid again
    };
    ShadowSet lightless_maps_;  // what a view asked only what surfaces are binds: one texel, never laid
    // The maps' depths as they are, not compared - how far what stands in a
    // sun's way is from what it shadows, for how wide its penumbra is: the
    // maps bound again on a unit no other picture takes, read through a
    // sampler of their own (made once).
    static constexpr int kShadowDepthsUnit = 16;
    // A land's beds: their colour and height, and their normal and
    // roughness (bind_beds) - the two units after it.
    static constexpr int kBedsUnit = 17;
    // A worn texture's dirt (Texture::dirt_raster): past the traced pictures' units.
    static constexpr int kDirtUnit = 24, kDampUnit = 25, kWearFieldUnit = 26, kMossUnit = 27;
    // Which probe boxes reach each part of a room's floor plan (probe_index).
    static constexpr int kProbeIndexUnit = 30;  // (28 and 29 are the tracer's: kSceneGi, kSkyLightUnit)
    float wear_age_ = 1.0f;  // the age of the room being drawn (sg/domains/Wear.hpp), for what wears a texture in it
    int wear_leaks_ = 0;     // ... and how many of its leaks the scene shader was given
    gl::GLuint shadow_depths_ = 0;
    void bind_shadow_depths(const ShadowSet& maps);
    // A view's air, lit by its lamps (air_fs): each slice's own light, a
    // metre of it (laid eight to a row), the slices added up from the eye
    // (what the scene reads), and what they were lit by - gathered again only
    // when that moves: a still view of a still world gathers them once. The
    // air is where it is, not where it is seen from: a view that moves takes
    // what was gathered with it - each cell's light found where the last
    // view had it - and lights only a part of each cell's points anew, the
    // rest over the next frames (kAirCarry).
    struct Air {
        gl::RenderTarget local[2];  // this gathering's, and the last (each a metre of each slice's light)
        int now = 0;                // which of them holds the last gathering
        gl::LayerArray light;
        uint64_t of = 0;            // what it was lit by: the lights, their maps, the air (not where it is seen from)
        gl::Mat4 seen_vp;           // where it was last gathered from (its view)
        gl::Vec3 seen_eye;
        uint64_t used = 0;  // the frame a view last asked for it
        float near = 0.3f, far = 60.0f;
        // How many gatherings of what it is made from now are in it, averaged,
        // and how many there have been in all (each samples other points).
        int gathered = 0;
        uint32_t spin = 0;
        int cells_x = 0, cells_y = 0;  // its cells across and up: only ever more
        double cloud_time = -1.0;      // the world's time of the clouds' shadow it was last gathered under
        uint64_t movers = 0;           // what moved in the maps of lamps it glows by, when last gathered
    };
    static constexpr int kAirGatherings = 16;  // averaged, while nothing it is made from moves
    // While its view moves: a cell's points lit over this many frames, what
    // was gathered before kept as much as that many gatherings would.
    static constexpr int kAirCarry = 4;
    static constexpr int kAirTile = 16;     // pixels of the view to a cell, each way (fewer in a small view: 120 cells across)
    static constexpr int kAirSlices = 64;   // slices out from the eye, each sampled once at a point jittered within it
    static constexpr std::size_t kAirs = 16;  // views' airs kept at once
    std::map<std::pair<const void*, std::string>, std::unique_ptr<Air>> airs_;
    std::vector<std::unique_ptr<Air>> air_spares_;  // airs let go, their pictures kept for the next
    std::unique_ptr<gl::Program> air_prog_, air_sum_prog_;
    Air& air_for(const Spatial3D* world);

    // A world's sky as a planet's (a look's `atmosphere`): what its look says
    // of it, and its three pictures (atmosphere_glsl) with what each was made
    // for - made again only when that changes: the air's make-up for the
    // first two, and the sun's height and the eye's for the sky view.
    struct Atmosphere {
        float weight = 0, scale = 0.001f, altitude = 0.2f, sun = 12, haze = 1, ground = 0.3f;
    };
    Atmosphere atmosphere_of(const Mix& look, const State* world = nullptr) const;
    // How much of a sun's light, of each colour, the planet's air `a` lets
    // down to the ground with the sun `up` (the sine of its height) - its
    // molecules, haze and ozone, as the sky's pictures have them; and the
    // frame's (white where the look has no planet's sky): what its suns'
    // light is times.
    static gl::Vec3 through_air(const Atmosphere& a, float up);
    gl::Vec3 sun_air_{1.0f, 1.0f, 1.0f};
    // The tracer's part (src/gl/trace/Tracer.cpp): whether the eye's look
    // asks it this frame; its frame (the surfaces, then the rays); what the
    // scene is told of it; and the eye's sun, lamps and sky as the scene
    // drew them, for the rays the next frame traces.
    void trace_frame(const std::vector<PlacedRoom>& rooms, const Camera& cam, float aspect);
    void trace_after(const std::vector<PlacedRoom>& rooms);
    void trace_to(const gl::Program& p) const;
    bool trace_sun_ready() const;  // the eye's sun traced this frame: its maps need not be laid
    void remember_for_trace(const std::vector<Light>& lights, const gl::Vec3& sun_dir, const gl::Vec3& sun_color, const Atmosphere& a,
                            const Spatial3D* world);
    // And its clouds as a volume (`clouds.cover` and the rest; cloud_dome_fs):
    // heights in metres over the ground, the wind in metres a second and the
    // way it blows (radians), the dome's texels each way.
    struct Clouds {
        float cover = 0, base = 1500, top = 4000, density = 1, size = 6000, fray = 0.35f, bright = 1, wind = 8, wind_dir = 0.6f,
              lean = 600, far = 40000;
        int steps = 48, dome = 1024;
        // High, thin cloud of ice drawn out by the wind (`clouds.cirrus`,
        // 0..1): a layer of its own above the rest, at `cirrus_height`,
        // its streaks `cirrus_size` across, carried by a wind of its own.
        float cirrus = 0, cirrus_height = 9000, cirrus_size = 4000, cirrus_wind = 30, cirrus_dir = 0.9f;
    };
    Clouds clouds_of(const Mix& look, const State* world = nullptr) const;
    struct Sky {
        gl::RenderTarget transmittance, multiple, view;
        uint64_t air = 0, seen = 0;  // what the air, and the sky view, were made for
        uint64_t used = 0;           // the frame a view last asked for it
        // The clouds' dome, the one drawn last and the one before (a part of
        // it made again each frame from the other), and what it was made for:
        // the clouds as the look says, from where, when (world time), the sun.
        gl::RenderTarget dome[2];
        int dome_now = 0, part = 0;
        uint64_t clouds = 0, dome_frame = 0;
        Clouds dome_clouds;  // the clouds as they were last marched (their weather moving on: a part made again, not all of it)
        float dome_haze = 0;
        gl::Vec3 dome_eye, dome_sun;
        double dome_time = 0;
        uint32_t spin = 0;
        int still = 0;  // frames nothing it is made for has moved: past enough of them it rests
        // Their shadow on the ground round the eye (cloud_shadow_fs), made
        // with the dome each frame: its middle and half its width, metres.
        gl::RenderTarget shadow;
        float shadow_x = 0, shadow_z = 0, shadow_half = 0;
        bool atmosphere = false, cloudy = false;  // what of it there is
    };
    std::map<const void*, std::unique_ptr<Sky>> skies_;
    std::unique_ptr<gl::Program> sky_transmittance_prog_, sky_multiple_prog_, sky_view_prog_, cloud_dome_prog_, cloud_shadow_prog_;
    gl::LayerArray cloud_noise_;  // the clouds' noise (cloud_noise_fs), made once
    // The sky of `world` seen from `eye` at world time `time`, with its sun
    // that way (`sun_dir`, towards it, and `sun_color`), made as it must be -
    // null when its look has neither a planet's sky nor clouds.
    const Sky* sky_for(const Spatial3D* world, const Atmosphere& a, const Clouds& clouds, const gl::Vec3& sun_dir, const gl::Vec3& sun_color,
                       const gl::Vec3& eye, double time, const Mix& look);
    // Its clouds' dome made again, a sixteenth of it - or all of it, when
    // what it was made for has moved too far for the rest to stand.
    void make_dome(Sky& s, const Atmosphere& a, const Clouds& clouds, const gl::Vec3& sun_dir, const gl::Vec3& sun_color, const gl::Vec3& eye,
                   double time, const Mix& look);
    // Its pictures and what the look says of it, on a scene program (the sky
    // view on unit 14, the transmittance on 15, the clouds' dome on 3 and
    // their shadow on the ground on 2); with none, none of it.
    void sky_to(const gl::Program& p, const Sky* sky, const Atmosphere& a) const;
    // The fog pooled where a view looks (sg/domains/Fog.hpp): the fogs of
    // its rooms nearest the eye, kMaxFogs at most, in the world, each with
    // the time of the world it is in (what its wisps move with) - and `of`,
    // what they are as they stand, their wisps aside: what the air of the
    // view is gathered again for.
    static constexpr int kMaxFogs = 4;
    struct Pooled {
        int count = 0;
        float at[kMaxFogs][4]{}, size[kMaxFogs][4]{}, make[kMaxFogs][4]{}, tint[kMaxFogs][4]{}, time[kMaxFogs]{};
        uint64_t of = 0;
    };
    Pooled pooled_fog(const std::vector<PlacedRoom>& rooms, const gl::Vec3& eye) const;
    static void pooled_to(const gl::Program& p, const Pooled& f);
    // The horizon toward the sun of the terrain of the view's own room
    // (WorldHorizon.cpp): made again as it must be when `own` (the eye's
    // view), else as it was made; null where there is none (no terrain, its
    // `horizon` 0, its room turned in the view, no sun).
    const TerrainMesh* horizon_for(const std::vector<PlacedRoom>& rooms, const gl::Vec3& eye, const gl::Vec3& sun_dir, bool own);
    // And on a program, at a texture unit of its own (none: off).
    void horizon_to(const gl::Program& p, const TerrainMesh* t, const PlacedRoom& here, int unit) const;
    std::unique_ptr<gl::Program> horizon_prog_;

    // How many maps the views seen through doorways may still lay this
    // frame, between them: past it, a map stays as it was last laid (with the
    // box it was laid for) and waits its turn - a few frames, never a stall.
    // A map never laid (a view just come into sight, or come back after its
    // maps were let go) is laid the frame it is asked for, every one: a view
    // is never seen without its shadows. The eye's own view lays every map
    // it must, the frame it must.
    static constexpr int kNestedShadowMaps = 6;
    static constexpr uint32_t kShadowWaits = 3;  // frames a map may stand out of date, in a view through a doorway
    int shadow_budget_ = kNestedShadowMaps;
    // What a frame spends painting the pictures things wear (screens moving
    // on their own, as fast as they are painted): past it, one that would be
    // painted again shows its last picture a frame longer - never more than
    // kPaintWaits frames - so screens painted in step are spread over frames.
    static constexpr double kPaintMs = 1.0;
    static constexpr uint32_t kPaintWaits = 3;
    uint64_t paint_frame_ = 0;
    double paint_spent_ = 0.0;
    static constexpr int kEyeShadowMaps = 6;  // maps the eye's own room lays again in a frame, before the rest wait
    int eye_shadow_budget_ = kEyeShadowMaps;
    std::map<std::pair<const void*, const void*>, std::unique_ptr<ShadowSet>> shadow_sets_;
    ShadowSet& shadows_for(const void* world, const void* view);
    // The card's room for shadow maps (Quality::shadow_budget_mb), kept to:
    // what a set lets go is spare until another that it holds takes it, or
    // given back when over. A set not asked for this frame or the last is
    // let go - the one asked for longest ago first - only when the maps
    // would not fit otherwise. Making a map costs a fraction of a
    // millisecond; making room on the card for one costs far more, and is
    // done as little as can be.
    std::vector<gl::ShadowArray> spare_shadows_;
    long long shadow_room_ = 0;  // bytes (0: not yet known; below 0: no limit)
    long long shadow_room();
    // Maps of `size` with at least `layers` in `maps`: true if they were made
    // anew (what was laid in them is gone). `keep`: grown, what was laid in
    // the layers it had is copied into the new - nothing to lay again.
    bool fit_shadows(gl::ShadowArray& maps, int size, int layers, bool keep = false);
    // Whose shadow sets these are: every view drawn for another (a doorway
    // in its own look, a feed) keeps its sets in the view it is drawn for -
    // one pool, one room on the card, let go of oldest first whoever laid
    // them (each set still its own view's: its key says whose).
    GLWorldView& shadow_pool();
    bool let_go_of_oldest_shadows();
    void keep_shadows_within_room();
    static void copy_depth(const gl::ShadowArray& from, const gl::ShadowArray& to, int layer, const int* rect = nullptr);
    static uint64_t mix_bits(uint64_t h, float f);
    // Everything that casts a shadow in a room, and where it is: its matrix,
    // bit for bit, and the sphere that holds it in the world being drawn.
    // Each is read again only when its own parameters (or those of what it
    // hangs off) have a new stamp - never the room's data as a whole, never
    // the camera: a creature moving, or a viewer walking, re-reads what
    // moved and nothing else. A thing that has changed lately is a mover; the
    // rest stand still, and a shadow map keeps them apart (ShadowSet::still).
    struct Caster {
        std::size_t room = 0;  // which of the rooms being drawn
        const Element* element = nullptr;
        gl::Vec3 centre;
        float radius = 0;
        float lx = 0, lz = 0;  // where it stands in its room, on the ground
        bool bounded = false;  // terrain and the like are held by nothing: they are in every map
        uint64_t where = 0;
        uint64_t stamp = 0;  // what it was last read at
        uint64_t moved = 0;  // the frame it last changed (0: not since it was listed)
        uint32_t hold = 0;   // frames it stays a mover once it stops (longer each time it starts again)
        bool chained = false;  // it hangs off another (its stamp is the chain's)
        bool alive = false, on = false;  // on: it casts (a shape, not a sprite, not shaded off)
        bool mover = false;
        PlacedSlot* slot = nullptr;  // its slot, found once with it
    };
    // A thing at rest that has changed, or come to rest: where it was, or is,
    // for the maps that laid it (`at` is the flip clock then).
    struct Flip {
        uint64_t at = 0;
        gl::Vec3 centre;
        float radius = 0;
        bool all = false;  // the list was made again
    };
    struct RoomCasters {
        uint64_t structure = ~uint64_t{0};
        uint64_t refreshed = ~uint64_t{0};  // the frame it was last read
        uint64_t used = 0;
        std::size_t room = 0;
        const State* state = nullptr;
        std::vector<Caster> list;        // meshes and walls, in element order
        std::vector<uint32_t> movers;    // of them, the ones that have changed lately
        uint64_t movers_key = 0;         // where they are
        std::vector<Caster> extras;      // terrain and panels: asked again each frame
        uint64_t extras_key = 0;
        std::vector<Flip> flips;         // newest last
        uint64_t trimmed = 0;            // flips up to here were let go
        uint64_t flip_count = 0;
    };
    static constexpr uint32_t kMoverFrames = 60;
    // How much of a doorway what stands in it covers, as last asked (covered).
    struct OccMemo {
        uint64_t key = 0;
        float value = 0;
        bool shut = false, known = false;
    };
    mutable std::unordered_map<const Element*, OccMemo> occlusion_;
    std::unordered_map<uint64_t, std::unique_ptr<RoomCasters>> room_casters_;
    uint64_t flip_clock_ = 1;  // (never 0: 0 is "not laid")
    RoomCasters& casters_in(const PlacedRoom& placed, std::size_t r);
    void refresh_casters(RoomCasters& rc, const PlacedRoom& placed);
    void flipped(RoomCasters& rc, gl::Vec3 centre, float radius, bool all);
    // What each state holds of the kinds the renderer reads on their own
    // (lamps, doorways, terrain), found again only when its structure moves.
    struct KindIndex {
        uint64_t structure = ~uint64_t{0};
        std::vector<const Element*> lights, portals, terrains, probes, fogs, strewn, leaks;
    };
    mutable std::unordered_map<const State*, KindIndex> kind_index_;
    const KindIndex& index_of(const State& s) const;
    // The lights and the casters of rooms are functions of their data (and
    // of the worlds their doorways open onto): kept by it, so the views of
    // one world in a frame - and every frame nothing changed in - read them
    // once.
    struct LightsMemo {
        std::vector<Light> lights;
        std::size_t shadowed = 0;
    };
    std::unordered_map<uint64_t, LightsMemo> lights_memo_;
    mutable std::unordered_map<const State*, std::pair<uint64_t, uint64_t>> stamps_;  // a state's data version, this frame
    uint64_t stamp_of(const State& s) const;
    // What the lights of these rooms are a function of: their lamps, their
    // doorways, and what moves across a doorway - not the room's other data.
    uint64_t lights_key(const std::vector<PlacedRoom>& rooms, const std::vector<RoomCasters*>& casters) const;
    uint64_t worlds_stamp() const;
    mutable std::pair<uint64_t, uint64_t> worlds_memo_{~uint64_t{0}, 0};  // that, and the frame it was worked out in
    // A look's uniforms as a program last took them - where each is, what it
    // was set to - kept by the look's data and its mix: set again straight
    // from this, no name looked up, while neither changes.
    struct UniformSet {
        gl::GLint at;
        int n;
        float v[3];
    };
    std::unordered_map<uint64_t, std::vector<UniformSet>> uniform_memo_;
    // A doorway's frame and casing, as drawn: kept while it stands where it did.
    struct Body {
        uint64_t stamp = ~uint64_t{0};
        bool window = false;
        std::vector<DrawInstance> parts;
    };
    std::unordered_map<const Element*, Body> bodies_;
    // Whether a caster can lie across the rays of a map: inside the volume the
    // light sees (a thing outside it shades nothing in it), and, for light let
    // in through a doorway, on this side of the opening.
    static bool shades(const Caster& c, const Frustum& sees, const Light& light);
    // Which mesh a box is drawn with (its shape, rounding and taper).
    gl::RenderTarget scene_target_, resolve_, bloom_a_, bloom_b_;
    // Where the scene is drawn, antialiased: its own, or - a doorway's own
    // view, drawn whole while the view it is drawn for has done with its
    // own for the moment - that view's, lent (lent_scene_), if it is the size.
    gl::RenderTarget* lent_scene_ = nullptr;
    gl::RenderTarget& scene_ms();
    // Temporal antialiasing (Quality::taa), for the view on the screen: the
    // views drawn at the screen's pixels this frame (the eye's, the doorways'
    // and a doorway's own view) moved by jitter_x_/y_ pixels, a different part
    // of a pixel each frame; and what was made of the frames before, in two
    // pictures taken in turn. The eye's view as it was drawn, unmoved, and in
    // which world, this frame and the last: how a pixel is found where it
    // was. Across a doorway the picture goes on, so it is taken as it stood.
    gl::RenderTarget taa_history_[2];
    int taa_front_ = 0;
    bool taa_held_ = false;
    // The eye's camera's `shot` last frame: when it changes, a cut.
    double shot_ = 0.0;
    bool shot_known_ = false;
    float jitter_x_ = 0.0f, jitter_y_ = 0.0f;
    // (The scale the doorway view being drawn is drawn at - q_.view_scale while one is, else 1: draw_world.)
    float view_scale_ = 1.0f;
    gl::Mat4 taa_vp_ = gl::Mat4::identity(), taa_last_vp_ = gl::Mat4::identity();
    const void* taa_world_ = nullptr;
    // Where each room drawn this frame and the last stood (the frame each was
    // drawn in): crossed into the next room, the picture of the last is
    // brought over by where that room stands in this one's frame.
    std::vector<std::pair<const void*, gl::Mat4>> taa_rooms_, taa_last_rooms_;
    const void* taa_last_world_ = nullptr;
    gl::Vec3 taa_eye_{0, 0, 0}, taa_last_eye_{0, 0, 0};
    std::unique_ptr<gl::Program> taa_prog_;
    // The eye's own view (not one drawn for another, nor baked): the only one
    // a picture is made of the frames before for.
    bool eye_view() const { return !root_ && !output_ && !baking_ && surface_only_ == 0; }
    // (Smoothed over frames: by the engine's TAA, or by the card's upscaler,
    // which smooths as it makes the picture whole - and, where the card has
    // none, by the TAA in its place.)
    bool taa_on() const { return (q_.taa || q_.upscaler != Quality::upscale_taa) && eye_view(); }
    // Drawn at a part of the screen's pixels each way, the TAA making the
    // screen's whole of them over frames (Quality::render_scale), or DLSS
    // (Quality::dlss_mode): how much (1: the screen's own); and the screen's
    // size it makes.
    float drawn_scale() const;
    int out_w_ = 0, out_h_ = 0;
    void run_taa();
    // The card's own upscaler (Quality::upscaler: NVIDIA's DLSS, drawn by the
    // Vulkan backend - gl::upscale): asked whether it can the first frame it
    // is wanted (0 not yet, 1 it can, -1 it cannot: the TAA instead, and why
    // said once), and the picture it makes, the screen's size.
    int dlss_can_ = 0;
    std::string dlss_why_;
    bool dlss_on() const { return q_.upscaler != Quality::upscale_taa && dlss_can_ > 0 && eye_view(); }
    gl::RenderTarget dlss_out_;
    void ask_dlss();
    void run_dlss();
    // How each pixel of the eye's view moved since the last frame (DLSS's
    // motion vectors; set_motion): kept only while something asks for it.
    // The scene says it where a thing moved itself - each thing drawn on its
    // own keeps where it stood (moved_now_, by its room and its name), and
    // the frame after reads it as where it was - and the rest is found from
    // depth, as the view moved past it (run_motion: motion_fs). What a
    // skin's joints do within it is not said: a skin moves as its thing does.
    bool motion_asked_ = false;
    bool motion_on() const { return (motion_asked_ || dlss_on()) && eye_view(); }
    gl::RenderTarget motion_, motion_seen_;
    std::unique_ptr<gl::Program> motion_prog_;
    std::unordered_map<std::uint64_t, gl::Mat4> moved_now_, moved_last_;
    // The thing being drawn on its own (the eye's view, while motion is
    // kept), and which of its draws: set_model keeps where it stands.
    const void* moving_room_ = nullptr;
    const Element* moving_ = nullptr;
    int moving_part_ = 0;
    bool motion_pass_ = false;  // the scene being drawn says how each pixel moved
    void draw_moving(const Spatial3D& room, const Element& e);
    // The last frame's view, its world, its rooms and eye, for the motion -
    // kept whoever smooths the frames.
    gl::Mat4 motion_last_vp_ = gl::Mat4::identity();
    const void* motion_last_world_ = nullptr;
    std::vector<std::pair<const void*, gl::Mat4>> motion_last_rooms_;
    gl::Vec3 motion_last_eye_{0, 0, 0};
    bool motion_held_ = false;
    // The last frame's view with a room where it stood then (for the scene's
    // uMotionWas), or this frame's frame where it was not drawn then.
    gl::Mat4 motion_was_of(const void* room, const gl::Mat4& now_frame) const;
    // A scene program's twin that says how each pixel moved (SG_VELOCITY).
    std::unordered_map<const gl::Program*, const gl::Program*> moving_twin_;
    const gl::Program* moving_of(const gl::Program& p);
    // And one that says each pixel's diffuse colour (SG_DIFFUSE), for the
    // cascades' bounce: drawn while `diffuse_pass_` says.
    bool cascades_beside_ = false;  // the eye's view this frame gathers its light from all round in cascades
    bool diffuse_pass_ = false;
    bool diffuse_wanted_ = false;   // and says each pixel's diffuse colour beside it, for the bounce
    std::unordered_map<const gl::Program*, const gl::Program*> diffuse_twin_;
    const gl::Program* diffuse_of(const gl::Program& p);
    void run_motion();
    void keep_motion();
    // How a pixel of this frame's view is found in a last one (its view, its
    // world, where its rooms stood, its eye): clip space to clip space. False
    // where it cannot be (a world not drawn with it, a jump): identity then.
    bool reprojection(const gl::Mat4& last_vp, const void* last_world, const std::vector<std::pair<const void*, gl::Mat4>>& last_rooms,
                      const gl::Vec3& last_eye, gl::Mat4& out) const;
    // Data moshing (a look's `mosh`, composite: mosh_fs): the moshed picture
    // in two taken in turn, the last frame as it was drawn, and the last
    // view - kept across a crossing (what was seen goes on into the world
    // come into: the point of it), started again once the look stops.
    gl::RenderTarget mosh_history_[2], mosh_last_;
    int mosh_front_ = 0;
    bool mosh_held_ = false;
    gl::Mat4 mosh_last_vp_ = gl::Mat4::identity();
    const void* mosh_last_world_ = nullptr;
    std::vector<std::pair<const void*, gl::Mat4>> mosh_last_rooms_;
    gl::Vec3 mosh_last_eye_{0, 0, 0};
    std::unique_ptr<gl::Program> mosh_prog_;
    void run_mosh(float amount);
    // Mirrors (Quality::reflections; WorldMirrors.cpp): the planes a view's
    // room says reflect - the eye's own, and every room seen through a
    // doorway, however deep, from the eye carried there - a thing's top face
    // (`reflects`) or its floor (`floor_reflects`), each with the room seen
    // in it this frame - drawn from the eye mirrored in the plane, only what
    // stands above it, only where the plane is on the screen, at
    // `reflection_scale` of its pixels - or a window's glass (a doorway that
    // `reflects`), over what is seen through it, as much as glass reflects
    // from where it is seen - with the room's own shadow maps and light and
    // no air, its doorways showing the views planned for the mirrored eye
    // (plan_mirrors); kept while nothing it shows has moved. Everything on
    // one plane shares one. The view reads it where a surface lies in the
    // plane, blurred as it roughens.
    struct Mirror {
        gl::Vec3 normal{0, 1, 0};
        float offset = 0.0f, strength = 0.0f, fx = 1.0f, fy = 1.0f;
        Rect seen{-1, -1, 1, 1};
        gl::RenderTarget target;
        uint64_t of = 0;
        Key glass;  // the window whose glass it is (a doorway that `reflects`), if it is one
    };
    static constexpr int kMirrors = 2, kMirrorUnit = 12;
    int mirror_of(const Element& portal) const;  // 1 + which mirror a window's glass reads, 0: none
    // A view's mirrors, kept by the way the eye came to it (its path; the
    // eye's own view: none), as its air is: a view seen again next frame
    // keeps what it drew.
    struct MirrorSet {
        Mirror at[kMirrors];
        int count = 0;
        uint64_t used = 0;  // the frame they were last made good for
    };
    std::unordered_map<std::string, MirrorSet> mirror_sets_;
    // Mirrors' pictures not in use: a view gone from sight gives its back,
    // and a view come into sight takes one - never makes one in the middle
    // of a frame (tens of milliseconds, the first time a polished floor is
    // seen through a doorway). `warm` leaves a few ready.
    std::vector<gl::RenderTarget> mirror_spares_;
    static constexpr std::size_t kMirrorSpares = 6;
    // The mirrors of the view being drawn (path_), if they were made for it this frame.
    const MirrorSet* mirrors_now() const;
    bool mirroring_ = false;  // a mirror's view being drawn: it shows no mirror
    bool mirroring_eye_ = false;  // ...and it is a mirror of the eye's own room
    // The eye a mirror is seen from, as it draws (unmoved): in a mirror, a
    // doorway shows the picture drawn through it for that eye this frame,
    // each point of it where the eye sees it - what is far off through a
    // window is the same seen from either side of a floor.
    gl::Mat4 mirror_eye_vp_ = gl::Mat4::identity();
    Rect seen_rect(const std::vector<gl::Vec3>& corners, const Camera& cam, float aspect) const;
    // The mirrors of the view drawn next (path_), seen from `eye`, only
    // where they are within `within` of the screen (a doorway's view: the
    // doorway's part of it).
    void draw_mirrors(const std::vector<PlacedRoom>& rooms, const Camera& eye, float aspect, Rect within = Rect{-1, -1, 1, 1});
    // A plane a room says reflects, as `eye` sees it: where, how much, and
    // where on the screen (within `within`); a window's glass says which.
    struct MirrorPlane {
        gl::Vec3 normal{0, 1, 0};
        float offset = 0.0f, strength = 0.0f;
        Rect seen{1, 1, -1, -1};
        Key glass;
    };
    // The planes of `room` seen from `eye` that are drawn: the most of the
    // screen first, as many as there are mirrors (kMirrors).
    std::vector<MirrorPlane> mirror_planes(const Spatial3D& room, const Camera& eye, float aspect, Rect within) const;
    // The eye mirrored in a plane, as a camera of the world it is in.
    static Element mirrored_eye(const Element& eye, const Camera& seen_by, const MirrorPlane& p);
    // This frame's planes, by the way the eye came to the view they are in.
    std::unordered_map<std::string, std::vector<MirrorPlane>> mirror_plans_;
    void mirror_uniforms(const gl::Program& p, bool use);
    // A doorway's own view makes none of the pictures its frame works in and
    // throws away (lit, occlusion, glow): the view it is drawn for hands it
    // its own for the time it is drawn (trade_scratch), and writes its own
    // in them only after. (Its scene and depth it keeps: a still view is
    // developed again from them, not drawn again.)
    bool scratch_lent_ = false;
    bool warming_ = false;  // `warm` is drawing: doorways shut now are seen through
    // The views that draw a far world whole in its own look (`own_look`
    // doorways): one for each such world, however many doorways show it -
    // a view is a renderer of its own (its programs, its targets), and made
    // the first time a doorway onto it came into sight it stopped the frame
    // for a tenth of a second. Made by `warm`, before anything is walked.
    std::unordered_map<const Spatial3D*, std::unique_ptr<GLWorldView>> own_views_;
    GLWorldView& own_view_of(const Spatial3D* world);
    // A camera of a room, seen from the frame the room is placed in.
    static Camera placed_camera(const Camera& c, const Pose& at);
    void draw_own(const Spatial3D& world, const Element& e, WorldPortal& wp, Element& eye, int fb_w, int fb_h, const Rect& seen = Rect{-1, -1, 1, 1});
    void trade_scratch(GLWorldView& with);
    void make_scratch(int w, int h);
    // Where the composite writes: the screen, or a feed's picture.
    const gl::RenderTarget* output_ = nullptr;
    // The picture at a part of the screen's size (Quality::pixel), laid on
    // the screen whole.
    gl::RenderTarget pixel_out_;
    std::unique_ptr<gl::Program> pixel_prog_;
    const Element* eye_override_ = nullptr;  // drawn from this eye, not the world's camera (a doorway's own look)
    // The agent's lens (SG_LENS, src/gl/WorldLensSheet.cpp): this frame drawn from one of its eyes, read back; false when no lens is asked.
    bool lens_frame(const std::vector<PlacedRoom>& requested, int fb_w, int fb_h);
    float lens_gain_ = 1.0f;   // its `bright`: the picture's exposure times this while it looks
    bool lens_clean_ = false;  // its `clean`: no grain, readout or dither while it looks
    // Seen through a window or doorway by another view: its film is the
    // viewer's, laid over the whole picture - its own grain would be a second
    // layer, and a still one wherever the world beyond keeps its time still.
    bool film_of_viewer_ = false;
    // The picture of a feed that stands for what the viewer will see (Feed::viewer_film): the rooms glued to its world are one with it, as in the viewer's own.
    bool viewer_feed_ = false;
    struct Feed {
        const Spatial3D* world = nullptr;
        const Element* eye = nullptr;  // seen from this (a camera's lens), not the world's camera
        int w = 0, h = 0;      // as the screen asks for it
        int rw = 0, rh = 0;    // as it is drawn: a fraction of that, while the screen is small
        int div = 1;           // that fraction's denominator (1, 2, 4 or 8)
        int slack = 0;         // frames a smaller picture would have done
        bool live = true, drawn = false;
        bool from_graph = false, seen = false;
        // Developed by the eye that looks at it (`viewer_film` = 1): its
        // exposure that eye's, no grain of its own - a picture seen as the
        // place it shows would be seen (a painting gone into).
        bool viewer_film = false;
        // A picture painted once (`painted` = 1, held): painted again only
        // as its eye or its size changes - not as the world it shows does.
        bool painted = false;
        bool made_raw = false;  // its pictures made as light (a viewer's film: Feed::format), not as developed
        // What its pictures are made in: a viewer's film, as light itself
        // (the eye that looks at it develops it); any other, as developed.
        unsigned format() const { return viewer_film ? gl::GL_RGBA16F : gl::GL_SRGB8_ALPHA8; }
        // Its picture, made at each size it may be drawn at (by `div`: 1, 2, 4,
        // 8) and kept, so that a screen coming near or leaving is only a
        // change of which is drawn into - never made again mid-frame.
        gl::RenderTarget outs[4][2];
        static int slot_of(int div) { return div >= 8 ? 3 : div >= 4 ? 2 : div >= 2 ? 1 : 0; }
        gl::RenderTarget* out() { return outs[slot_of(div)]; }
        const gl::RenderTarget* out() const { return outs[slot_of(div)]; }
        int front = 0;  // the one shown; the other is drawn into
        uint64_t drawn_at = 0;  // the frame it was last drawn
        uint64_t drawn_of = 0;  // what its picture was drawn from (feed_key): drawn again only when that moves
        const gl::RenderTarget& shown() const { return out()[front]; }
        std::unique_ptr<GLWorldView> view;
    };
    std::unordered_map<Key, Feed> feeds_;
    // A feed let go: its pictures and its view's targets are given back.
    static void release_feed(Feed& f);
    // The denominator of the fraction of a `declared` pixels tall picture that
    // is enough for a screen `shown` pixels tall: a pixel and six tenths of the
    // picture to each of the screen's, so it is never seen coarser than it is
    // made, and never smaller than a few dozen.
    static int feed_detail(float shown, int declared);
    // Everything a feed's picture is made from: its world's data and look,
    // its time there, the eye it is seen from, its size, and the worlds its
    // own doorways open onto. A still world on a wall is drawn once.
    // The frames a held picture waits between draws, however much has changed.
    static constexpr uint64_t kHeldEvery = 40;
    uint64_t feed_key(const Feed& f) const;
    // What a held picture of a room is made of (feed_key): its drawn things that are seen, and the rooms beyond them.
    uint64_t seen_stamp(const Spatial3D& room, bool camera, std::vector<const Spatial3D*>& walked, const Camera* seen_by = nullptr, float aspect = 0.0f) const;
    // Draw a feed's picture through its own view, unless nothing it is made
    // from moved since it was last drawn (feed_key). Whether it was drawn.
    bool draw_feed(Feed& f);
    // Everything the scene pass of a picture is drawn from: what it draws
    // (things, walls, lamps, doorways, their anchors, the ground, the eye),
    // its world's params, the look's scene and shadow passes, its time, its
    // size, the pictures shown in it, and the worlds its doorways open onto.
    // A feed whose scene is as it was is only developed again (post): light
    // falling on a painting changes how it is seen, not what it shows.
    uint64_t scene_key(const std::vector<PlacedRoom>& rooms, int w, int h) const;
    uint64_t scene_drawn_ = 0;
    // The view on the screen, for a view it draws a feed or a far room with:
    // the feeds are that one's, and every view shows the same pictures.
    GLWorldView* root_ = nullptr;
    const std::unordered_map<Key, Feed>& shared_feeds() const { return root_ ? root_->feeds_ : feeds_; }
    static constexpr int kBloomLevels = 5;
    gl::RenderTarget bloom_chain_[kBloomLevels];
    int bloom_levels_ = 0;
    std::unique_ptr<gl::Program> bloom_down_, bloom_up_;
    // Ambient occlusion: the resolved depth, the occlusion and its blur, and
    // the scene with it laid on. `scene_src_` is what the post chain reads.
    gl::RenderTarget depth_, ao_a_, ao_b_, lit_;
    bool fog_depth_ = false;  // this frame's composite reads depth_ (uFogBloom, uDof, uHalation)
    // What the eye's lens keeps sharp this frame (its camera's `focus`): the
    // composite's uFocus and uFocusFall (blur 0: all of it sharp).
    float focus_[4] = {0, 0, 0, 0}, focus_fall_ = 0;
    void focus_of(const Spatial3D& world, const Camera& eye, float aspect);
    // The eye's lens this frame, as its camera says (WorldLens.cpp; README
    // *The lens*): a thin lens's depth of field (`fstop`, `focal` or
    // `sensor`, `focus_distance` or `focus`) and its shutter's motion blur
    // (`shutter`, `shutter_time`). Both off unless the camera says: nothing
    // made, no pass run. What it was drawn of last frame (the view, its
    // world, its rooms, its eye) is how a pixel's motion is found.
    struct Lens {
        float aperture = 0.0f;  // the aperture (A = f / N) over the sensor's height; 0: no depth of field
        float focal = 0.0f;     // metres
        float focus = 0.0f;     // metres; 0: on what is in the middle of the picture
        float shutter = 0.0f;   // the shutter's time open over the frame's; 0: no motion blur
        // The glass the camera has mounted (sg/domains/Lens.hpp), in place of its look's.
        bool mounted = false;
        float barrel = 0.0f, fringe = 0.0f, vignette = 0.0f, corner_soft = 0.0f, edge_smear = 0.0f;
        bool on() const { return aperture > 0.0f || shutter > 0.0f; }
    } lens_;
    static constexpr int kLensTile = 16;  // pixels of the picture a square of its tiles holds
    void lens_of(const Spatial3D& world, const Camera& eye, float aspect);
    void run_lens();
    gl::RenderTarget lens_half_, lens_fill_, lens_bokeh_, lens_tiles_, lens_spread_, lens_sharp_, lens_moved_;
    std::unique_ptr<gl::Program> lens_setup_prog_, lens_fill_prog_, lens_tiles_prog_, lens_spread_prog_, lens_bokeh_prog_, lens_merge_prog_,
        lens_motion_prog_;
    bool lens_held_ = false;  // last frame's view known: motion can be found
    gl::Mat4 lens_last_vp_ = gl::Mat4::identity();
    const void* lens_last_world_ = nullptr;
    std::vector<std::pair<const void*, gl::Mat4>> lens_last_rooms_;
    gl::Vec3 lens_last_eye_{0, 0, 0};
    // The lamps the eye sees this frame, on the screen (a look's halation
    // gathers round them): where (0..1), how far along the view, their light.
    static constexpr int kHaloLamps = 16;
    struct HaloLamp {
        float u = 0, v = 0, z = 0;
        gl::Vec3 light;
    };
    std::vector<HaloLamp> halo_lamps_;
    // What a look lays over its composited picture (gl::finish_fs): `deband`
    // where nothing was drawn, `smear` of the last frame shown. Both off
    // unless the look says, and then the composite writes the screen as it
    // always did, with no pass and no picture more.
    struct Finish {
        float deband = 0.0f;  // 0..1
        float keep = 0.0f;    // how much of the last frame stays this frame (0: none)
        float blur = 1.0f;    // the last frame's blur, its taps apart in pixels
        bool smear = false;   // the last frame is kept: the view on the screen, smearing
        bool on() const { return deband > 0.0f || smear; }
    };
    Finish finish_of();
    // The composited picture (post_frame_) finished into the output: debanded,
    // and laid over the last frame shown, which it then is.
    void finish(int fb_w, int fb_h, const Finish& f);
    // Its programs, built once; null (and why, in `error`) if they do not build.
    const gl::Program* finish_program(std::string* error = nullptr);
    // Whether a seam joining two worlds lets the picture through it (its
    // doorways' `admits`, absent: all): a step through one goes on smearing.
    bool view_carried(Key from, Key to) const;
    gl::RenderTarget post_frame_;
    std::unique_ptr<gl::Program> finish_prog_, present_prog_;
    bool finish_tried_ = false;
    std::string finish_error_;
    // The last frame shown - presentation history, as a TAA's is, never a
    // state's - two pictures, one read while the other is drawn; and what
    // it was drawn of (the world, and whether its look cuts), so a cut or
    // a world reached by no seam that lets the view through lets it go.
    gl::RenderTarget smear_hist_[2];
    int smear_front_ = 0;
    bool smear_valid_ = false;
    Key smear_world_, smear_look_;
    bool smear_look_cuts_ = false;
    const gl::RenderTarget* scene_src_ = &resolve_;
    std::unique_ptr<gl::Program> ao_prog_, ao_blur_prog_, ao_apply_prog_;
    // The cascades' programs and pictures: the depth and light at half the
    // pixels, each cascade's intervals (merged with those above it), the
    // diffuse colour resolved, and what the gather gives each pixel.
    std::unique_ptr<gl::Program> rc_prep_prog_, rc_trace_prog_, rc_gather_prog_, rc_blur_prog_, rc_apply_prog_;
    static constexpr int kCascades = 5;
    gl::RenderTarget rc_prep_, rc_level_[kCascades], rc_diffuse_;
    struct ViewParams {
        float fov = 1.2f, aspect = 1.0f, znear = 0.05f, zfar = 120.0f;
    } view_;
    // How fast the eye's view turned, across the screen (parts of the
    // screen a second, x and y), from the last frame's way to this one's:
    // what a rolling shutter skews by (composite `uReadout`).
    gl::Vec3 turn_fwd_{0, 0, 0};
    float turn_rate_[2] = {0, 0};

    Pose frame_;              // the placement of the room currently being drawn
    gl::Mat4 frame_matrix_;   // the same thing, ready to multiply
    std::unordered_map<Key, BoundSurface> surfaces_;
    // What things wear, as the view on the screen has it bound: a view drawn
    // for it (a feed, a lens) wears the same pictures, not none.
    std::unordered_map<Key, BoundSurface>& bound_surfaces() { return root_ ? root_->bound_surfaces() : surfaces_; }
    const std::unordered_map<Key, BoundSurface>& bound_surfaces() const { return root_ ? root_->bound_surfaces() : surfaces_; }
    const Spatial3D* rays_room_ = nullptr;
    Vec3d rays_at_{}, rays_dir_{}, rays_fwd_{};
    double rays_strength_ = 0, rays_tan_ = 0.7;
    Rgb rays_colour_{1, 1, 1};
    bool rays_on_ = false;
    std::unordered_map<Key, WorldPortal> worlds_;
    // Views through doorways seen through doorways, by the way the eye came.
    struct Nested {
        gl::RenderTarget target;
        uint64_t frame = 0;
        // Where on the screen the view was drawn (its doorway's rect, in the
        // eye's frame, to the pixel), in the corner of `target` it filled.
        Rect rect{-1, -1, 1, 1};
        float fx = 1, fy = 1;
        std::string owner;  // the view it last drew (its path): kept by it from frame to frame
    };
    // The least of the screen (of 4, the whole) a view through a doorway is drawn for.
    static constexpr float kLeastView = 1e-5f;
    // The part of the screen the drawing now going on is (the eye's own frame,
    // -1..1; all of it but for a view drawn where its doorway is), and its
    // viewport in pixels.
    Rect sub_{-1, -1, 1, 1};
    float vp_w_ = 1, vp_h_ = 1;
    // Of a doorway's view drawn whole, the part of it that is seen (its
    // doorway's rect on the screen, with a margin): only that is drawn.
    Rect cut_{-1, -1, 1, 1};
    // Draw only into `r` (-1..1 each way) of a `w` x `h` picture: true if
    // that is less than all of it, and the scissor is on.
    static bool scissor_to(const Rect& r, int w, int h);
    // The air of the world a view is seen from, while it is drawn: the way
    // to what it shows goes through that air up to the doorway (uHostFog).
    struct HostAir {
        bool on = false;
        float density = 0, start = 0, full = 0;
        gl::Vec3 color{0, 0, 0};
    };
    HostAir host_air_;
    HostAir air_of(const Spatial3D& world) const;
    // A picture of the screen's part `r`, drawn into the corner (fx, fy) of
    // its target, sampled where it is seen from the drawing now going on.
    void sample_screen(const Rect& r, float fx, float fy) const;
    // A view lives only within its frame: the views drawn share a set of
    // pictures, handed out by rank, each as big as the part of the screen it
    // was given - as many as the views the frame has (to kViewPoolMost), so
    // which are drawn is the views' own rule (how deep, how far the air
    // lets one see, how small), never which won a place this frame.
    std::vector<Nested> pool_;
    std::unordered_map<std::string, std::size_t> slot_;  // this frame's view, by the way the eye came
    static constexpr std::size_t kViewPool = 12, kViewPoolMost = 128;
    void fit(Nested& n, int w, int h, bool anew = false);
    // And the pictures of the doorways of the room the eye is in: as many as
    // are seen at once (made with the screen's targets, and more the first
    // frame more are in sight), not one for every doorway the world has.
    // A doorway's view, as the frame shows it: drawn (antialiased) in the
    // scene's own target - the eye's view is drawn there after them all, and
    // each is taken out of it the moment it is drawn - and kept here.
    struct RootView {
        gl::RenderTarget target;
    };
    std::vector<RootView> root_pool_;
    static constexpr std::size_t kRootViews = 8, kRootViewsMost = 32;
    void make_root_view(RootView& v, int w, int h);
    // Everything ensure_targets makes for one size of picture.
    struct Targets {
        int w = 0, h = 0;
        gl::RenderTarget scene, resolve, depth, lit, ao_a, ao_b, bloom_a, bloom_b, chain[kBloomLevels];
        gl::RenderTarget post;  // the composited picture, when a look finishes it (finish)
        int levels = 0;
        std::vector<RootView> roots;
        std::vector<Nested> nested;
    };
    // The sets of the other sizes this view has been drawn at (see keep_sizes),
    // and whether it keeps them: a view that draws a feed does.
    std::vector<Targets> parked_;
    bool keeps_sizes_ = false;
    std::vector<std::pair<int, int>> sizes_;  // the sizes a feed's picture may be drawn at
    bool sizes_kept_ = true;                  // and that their sets are made
    // A view through a doorway lives in a slot of the pool; the slot it had
    // the frame before is its again (by path), so it is not handed to another
    // and regrown.
    std::unordered_map<std::string, std::size_t> bound_;
    struct ViewJob {
        std::string key;
        const Spatial3D* host;
        const Element* portal;
        Element from, there;
        const WorldPortal* wp;
        int depth;
        float area;
        Rect seen;  // its doorway's rect on the screen, cut by the views it is seen through
        std::string parent;  // the view it is seen in (its path, or a mirror's view's)
    };
    std::vector<ViewJob> jobs_;  // this frame's views through doorways seen through doorways
    // The near and far of the world last set out to be drawn (draw_world):
    // a doorway's view keeps its own, the room it is laid in has these.
    float drawn_near_ = 0, drawn_far_ = 0;
    // The doorways' views laid in the room the eye is in this frame, with
    // their depths: each quad drawn again after the room, depth only, where
    // it was drawn (as the scene's own vertex stage put it), at the depth of
    // what it shows - for the passes after (smoothing over frames, air, focus).
    struct DeepView {
        float model[16], view_proj[16], frame[16], clip[32], rect[4], uv_rect[4], viewport[2];
        int clips = 0;
        float layer = 0, nudge = 0, view_near = 0, view_far = 0;
        const gl::RenderTarget* target = nullptr;
    };
    std::vector<DeepView> deep_views_;
    // What the scene's program was last given, kept here as it is given (read
    // back from the card, it would stop the frame to wait for it).
    gl::Mat4 last_model_ = gl::Mat4::identity(), last_view_proj_ = gl::Mat4::identity();
    float last_nudge_ = 0, last_clip_[8][4] = {}, last_rect_[4] = {0, 0, 1, 1}, last_uv_rect_[4] = {0, 0, 0, 0}, last_viewport_[2] = {1, 1};
    std::unique_ptr<gl::Program> deep_prog_;
    void lay_deep_views();
    std::string path_;          // the way the eye came, while a view through doorways is drawn
    uint64_t frame_count_ = 0;
    struct GluedRound {
        uint64_t frame = ~uint64_t{0}, revision = ~uint64_t{0};
        std::vector<PlacedRoom> rooms;
    };
    mutable std::unordered_map<const Spatial3D*, GluedRound> glued_round_;
    std::unordered_map<Key, TerrainMesh> terrains_;
    gl::Vec3 cam_eye_;  // the camera of the view being drawn
    // Drawing a world seen through a doorway (not the viewer's own), and how
    // many planes cut this room's geometry: what hangs in a doorway is drawn
    // whole there, for the viewer's side to blend into (draw_crate).
    bool guest_pass_ = false;
    int clip_count_ = 0;
    // How many pixels a thing one metre across takes at a metre's distance,
    // on the picture being drawn; and the least a thing may take (its
    // radius, in pixels) to be drawn at all: smaller, it is a speck nobody
    // could tell, and costs a draw. A room's `lod_px` sets it; 0 draws all.
    float lod_px_ = 0.0f, lod_least_ = 0.0f;
    Key highlight_;
    bool timing_ = false;
    const State* attend_ = nullptr;
    mutable FrameTimes times_;  // (counted from const questions too)
    // The card's own clock (set_card_timing): for each of the last few frames,
    // a stamp at each point of it, asked for as it was sent - read once the
    // card has answered the last of them, never waited for.
    enum CardPoint {
        kCardStart, kCardRelit, kCardFeeds, kCardViews, kCardMirrors, kCardShadowsFrom, kCardShadowsTo, kCardAir, kCardScene, kCardPost,
        kCardPoints
    };
    struct CardFrame {
        gl::GLuint stamp[kCardPoints] = {};
        bool laid[kCardPoints] = {};
        std::vector<gl::GLuint> doors;  // whether any of each doorway laid was seen (made as needed)
        std::size_t doors_asked = 0;
        uint64_t frame = 0;  // 0: free
        CardFrame() = default;
        CardFrame(const CardFrame&) = delete;
        CardFrame& operator=(const CardFrame&) = delete;
        ~CardFrame();
    };
    static constexpr std::size_t kCardFrames = 4;
    std::array<CardFrame, kCardFrames> card_frames_{};
    CardFrame* card_now_ = nullptr;  // the frame being stamped (null: none)
    bool card_on_ = false;
    CardTimes card_;
    // A stamp at `at` in the frame being sent, if the card's clock is on.
    void card_stamp(CardPoint at);
    // Begin a frame's stamps (in the slot it was last read from), and take
    // what the card has answered for any frame before it.
    void card_begin();
    void card_read();
    // The doorways the eye's picture laid a view in this frame (draw_portal),
    // each where it was laid; asked, once the picture is whole, whether any
    // of each is seen (card_doors).
    std::vector<gl::Mat4> card_doorways_;
    void card_doors(const gl::Mat4& view_proj, bool reversed);

    // Doorways the eye cannot see (Quality::skip_unseen). Before the views
    // are drawn, what stands in the rooms the eye is in - their shells,
    // walls and what stands in them, at the size of a hand or more - is laid
    // as depth alone, at half the screen's size, from the eye; each doorway a
    // view is drawn through is asked of it whether any of it is seen (a
    // little nearer the eye and a little wider than it is: when in doubt,
    // seen). A view whose doorway is not seen is planned and its shadow maps
    // and air kept as ever - they are kept from frame to frame and must be
    // what they say - but the card leaves out what it would draw of it: its
    // scene, the views seen through it, what is made out of their samples
    // (gate_now_, glBeginConditionalRender). Nothing is asked where a mirror
    // is planned: a doorway hidden from the eye may be seen in one.
    struct Asked {
        const Spatial3D* room = nullptr;
        Camera cam;
        const std::vector<Key>* openings = nullptr;  // its doorways made one with the eye's room: no view
        bool sheafed = false;                        // part of a space made one (its shell as the room draws it)
        std::vector<Camera> mirrored;                // the eye as its mirrors show it: what they see is never asked
    };
    void ask_doorways(const std::vector<Asked>& rooms, float aspect);
    // This frame's question for each doorway a view is drawn through, by the
    // view's path ("/<doorway>"); asked again each frame.
    std::unordered_map<std::string, gl::GLuint> doorway_asked_;
    std::vector<gl::GLuint> questions_;  // made once, asked again each frame
    gl::RenderTarget occluders_;
    // What stands in a room that hides what is behind it - its walls, and
    // what nothing is seen through and hangs off nothing (a thing that hangs
    // off another moves with it, and its own stamp does not say so: left out,
    // so in doubt a doorway is seen) - each with its shape, where it is and
    // how big, worked out again only when its own stamp moves; the list
    // found again only when the room's structure moves.
    // They are sent to the card once, a run for each shape, and again only
    // when one of them, or the room's own shell, has changed.
    struct Occluder {
        const Element* element = nullptr;
        const gl::Mesh* shape = nullptr;
        gl::Mat4 model;
        float radius = 0.0f;
        uint64_t stamp = ~uint64_t{0};
        bool alive = false;
    };
    struct RoomOccluders {
        uint64_t structure = ~uint64_t{0}, shell = ~uint64_t{0};
        std::vector<Occluder> list;
        std::vector<std::pair<const gl::Mesh*, std::pair<std::size_t, std::size_t>>> runs;  // each shape's: first, how many
        std::unique_ptr<gl::InstanceBuffer> buffer;
        gl::GLuint stream = 0;
    };
    std::unordered_map<const Spatial3D*, RoomOccluders> occluders_of_;
    // A room's occluders, sent to the card as they are now (`shell`: its floor,
    // walls and ceiling as the room draws them).
    RoomOccluders& occluders_in(const Spatial3D& room, bool shell);
    gl::GLuint gate_now_ = 0;  // the question what is being drawn now is left out by, if not seen (0: none)
    gl::GLuint gate_of(const std::string& path) const;

    // Which of the frame's lamps can light each part of the view being drawn
    // (Quality::lamp_cells; lights_glsl's lamp_cell): the view cut into
    // cells, about kLampCell pixels across and up, and kLampShells shells out
    // from the eye, each holding two words of bits, a bit a lamp. A lamp whose
    // light ends (`range`) is set only in the cells its range reaches; every
    // other lamp in all of them. Made again only when the view or its lamps
    // move; none at all where fewer than kLampCellsFrom lamps say a range
    // (what so few could save is less than the cells cost).
    struct LampCells {
        gl::GLuint tex = 0;               // this view's: one of `ring`, in turn
        std::vector<gl::GLuint> ring;     // (never one the card may still be reading made again)
        std::size_t next = 0;
        int cx = 0, cy = 0;
        float near = 0.1f, far = 100.0f;
        uint64_t key = 0;
        bool on = false;  // the view being drawn has cells
        std::vector<uint32_t> bits;
    };
    LampCells lamp_cells_;
    static constexpr int kLampCell = 64, kLampShells = 16, kLampCellsFrom = 4;
    static constexpr std::size_t kLampCellRing = 32;
    void lamp_cells(const std::vector<Light>& lights, const gl::Mat4& view_proj, const gl::Vec3& eye, float zfar, bool images);
    // The cells to a program that lights (unit 11).
    void lamp_cells_to(const gl::Program& p) const;
    // Per room: which of its things move, and so may stand half through a
    // doorway (draw_straddlers). Made again only when what says so changed -
    // the room's structure, or what a thing says of it (`says`, looked at
    // again only when its params' stamp moved) - asked once a frame
    // (`checked`); usually empty.
    struct Straddlers {
        struct Ball {
            std::size_t index;
            Vec3d centre;
            double radius;
            bool shown;
        };
        uint64_t structure = ~uint64_t{0};
        uint64_t checked = ~uint64_t{0};
        std::vector<uint64_t> stamps, says;
        std::vector<char> moved;                      // whose params moved this frame
        std::vector<Ball> balls;                      // each that moves, where it is
        std::vector<std::vector<std::size_t>> chains;  // it and what it hangs from
    };
    std::unordered_map<const Spatial3D*, Straddlers> straddlers_;
};

}  // namespace sg::render
