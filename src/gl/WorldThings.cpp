// The GL view's things drawn one by one: pictures standing up (sprites),
// meshes and their skins, lamps.
#include "sg/gl/World.hpp"

#include <algorithm>
#include <atomic>
#include <set>
#include <thread>

#include "sg/domains/Ripple.hpp"
#include "sg/domains/Texture.hpp"
#include "sg/render/Geometry.hpp"
#include "sg/render/Pack.hpp"

namespace sg::render {

bool GLWorldView::is_sprite(const Element& e) {
    static const Key shape{"shape"};
    return e.params.is(shape, "sprite");
}

// Pictures are sent to the card once, for every view of the world: the views
// a view makes (through doorways, in mirrors, on screens) wear its.
GLWorldView& GLWorldView::pictures_home() {
    GLWorldView* v = this;
    while (v->root_ || v->home_) v = v->root_ ? v->root_ : v->home_;
    return *v;
}

bool GLWorldView::bind_picture(const State& st, const std::string& name, bool data) {
    const auto* space = dynamic_cast<const Spatial3D*>(&st);
    const Spatial3D::Picture* pic = space ? space->picture(Key{name}) : nullptr;
    if (!pic || pic->w <= 0 || pic->h <= 0) return false;
    GLWorldView& home = pictures_home();
    PictureTexture& t = (data ? home.data_textures_ : home.picture_textures_)[pic];
    if (!t.texture.valid() || t.texture.width() != pic->w || t.texture.height() != pic->h) {
        gl::Texture::making = "a thing's picture (data)";
        t.texture.create(pic->w, pic->h, /*mipmaps=*/false, /*srgb=*/!data, /*pixel=*/!data);
        t.revision = ~uint64_t{0};
    }
    if (t.revision != pic->revision) {
        t.texture.upload(pic->rgba);
        t.revision = pic->revision;
    }
    t.texture.bind(0);
    return true;
}

bool GLWorldView::bind_worn(const State& st, const std::string& name, bool srgb, int unit) {
    const auto* space = dynamic_cast<const Spatial3D*>(&st);
    const Spatial3D::Picture* pic = space ? space->picture(Key{name}) : nullptr;
    if (!pic || pic->w <= 0 || pic->h <= 0) return false;
    PictureTexture& t = pictures_home().worn_textures_[{pic, srgb}];
    if (t.revision != pic->revision || !t.texture.valid()) {
        // Packed where the quality packs (and the card takes it), kept on
        // disk by its pixels: a photograph is a quarter of the memory so.
        if (q_.pack && gl::Texture::packs() && render::packable(pic->w, pic->h)) {
            t.texture.create_packed(render::pack_kept(pic->rgba.data(), pic->w, pic->h, srgb), q_.stream_textures, q_.texture_most);
        } else {
            gl::Texture::making = "a thing's picture, unpacked";
            t.texture.create(pic->w, pic->h, /*mipmaps=*/true, srgb, /*pixel=*/false);
            t.texture.upload(pic->rgba);
        }
        t.texture.repeat();
        t.revision = pic->revision;
    }
    t.texture.bind(unit);
    return true;
}

// Its corners' ways, for the mesh as it is (a model's: any other shape's are
// found on the screen).
bool GLWorldView::reads_shape(const ::sg::Texture& tex) {
    const Params& m = tex.map().params;
    return m.num("edge", 0.0) > 0.0 || m.num("dirt_shut", 0.0) > 0.0 || m.num("dirt_crease", 0.0) > 0.0 || tex.has_wear("moss");
}

void GLWorldView::wear_shape(const State& st, const Element& e, const gl::Mesh& mesh, const ::sg::Texture& tex) {
    if (mesh.wear_made() || !e.params.is(Key{"shape"}, "model") || !reads_shape(tex)) return;
    const auto* space = dynamic_cast<const Spatial3D*>(&st);
    const std::vector<float>* corners = space ? space->model(Key{e.params.get_or<std::string>(Key{"model"}, "")}) : nullptr;
    const float size[3] = {static_cast<float>(e.params.num(keys::sx, 1.0)), static_cast<float>(e.params.num(keys::sy, 1.0)), static_cast<float>(e.params.num(keys::sz, 1.0))};
    if (corners) mesh.set_wear(render::wear(*corners, 32, 0.1, size));
}

std::vector<float> GLWorldView::tangents_of(const State& st, const Element& e) {
    const auto* space = dynamic_cast<const Spatial3D*>(&st);
    const std::vector<float>* corners =
        space && e.params.is(Key{"shape"}, "model") ? space->model(Key{e.params.get_or<std::string>(Key{"model"}, "")}) : nullptr;
    return corners ? render::tangents(*corners) : std::vector<float>{};
}

bool GLWorldView::bind_skin(const State& st, const Element& e) {
    static const Key skin{"skin"}, uv{"uv"}, smooth{"smooth"}, normal{"skin_normal"}, surface{"skin_surface"};
    const std::string name = e.params.get_or<std::string>(skin, "");
    const bool photo = e.params.num(uv, 0.0) > 0.5 && (e.params.num(smooth, 0.0) > 0.5 || e.params.has(normal) || e.params.has(surface));
    return photo ? bind_worn(st, name, true, 0) : bind_picture(st, name);
}

bool GLWorldView::cuts_out(const Element& e) {
    static const Key cutout{"cutout"}, skin{"skin"};
    return e.params.num(cutout, 0.0) > 0.0 && e.params.has(skin);
}

void GLWorldView::ready_worn(const std::vector<Spatial3D*>& worlds) {
    static const Key skin{"skin"}, uv{"uv"}, smooth{"smooth"}, normal{"skin_normal"}, surface{"skin_surface"};
    // Each picture once (colour or map), with the state that keeps it.
    struct Job {
        const Spatial3D* world;
        std::string name;
        bool srgb;
        const Spatial3D::Picture* pic;
        render::Packed packed;
    };
    std::vector<Job> jobs;
    std::set<std::pair<const Spatial3D::Picture*, bool>> seen;
    const auto want = [&](const Spatial3D& w, const std::string* name, bool srgb) {
        if (!name || name->empty()) return;
        const Spatial3D::Picture* pic = w.picture(Key{*name});
        if (!pic || pic->w <= 0 || pic->h <= 0 || !seen.insert({pic, srgb}).second) return;
        const auto& worn = pictures_home().worn_textures_;
        const auto at = worn.find({pic, srgb});
        if (at != worn.end() && at->second.revision == pic->revision && at->second.texture.valid()) return;
        jobs.push_back(Job{&w, *name, srgb, pic, {}});
    };
    for (const Spatial3D* w : worlds) {
        if (!w) continue;
        for (const Element& e : w->elements()) {
            // (A photographed ground too: its pictures laid over the land.)
            if (e.kind == terrain_kind() && e.params.has(skin)) {
                want(*w, e.params.text(skin), true), want(*w, e.params.text(normal), false), want(*w, e.params.text(surface), false);
                continue;
            }
            if (e.kind != kinds::mesh || e.params.num(uv, 0.0) <= 0.5 || !e.params.has(skin)) continue;
            const bool photo = e.params.num(smooth, 0.0) > 0.5 || e.params.has(normal) || e.params.has(surface);
            if (photo) want(*w, e.params.text(skin), true);
            want(*w, e.params.text(normal), false);
            want(*w, e.params.text(surface), false);
        }
    }
    if (jobs.empty()) return;
    const bool pack = q_.pack && gl::Texture::packs();
    if (pack) {
        std::atomic<std::size_t> next{0};
        const auto hand = [&] {
            for (std::size_t k; (k = next.fetch_add(1)) < jobs.size();) {
                Job& j = jobs[k];
                if (render::packable(j.pic->w, j.pic->h)) j.packed = render::pack_kept(j.pic->rgba.data(), j.pic->w, j.pic->h, j.srgb);
            }
        };
        std::vector<std::thread> hands;
        const std::size_t n = std::min<std::size_t>(std::max(1u, std::thread::hardware_concurrency()), jobs.size());
        for (std::size_t t = 1; t < n; ++t) hands.emplace_back(hand);
        hand();
        for (std::thread& t : hands) t.join();
    }
    for (Job& j : jobs) {
        PictureTexture& t = pictures_home().worn_textures_[{j.pic, j.srgb}];
        if (!j.packed.levels.empty()) {
            t.texture.create_packed(j.packed, q_.stream_textures, q_.texture_most);
            t.texture.repeat();
            t.revision = j.pic->revision;
        } else {
            bind_worn(*j.world, j.name, j.srgb, 0);
        }
    }
}

void GLWorldView::draw_sprite(const State& st, const Element& e) {
    if (!bind_picture(st, e.params.get_or<std::string>(Key{"picture"}, ""))) return;
    ++times_.draws;
    const gl::Vec3 c = (frame_matrix_ * box_matrix(st, e).m).transform_point({0, 0, 0});
    gl::Vec3 n, up;
    if (e.params.num(Key{"face"}, 0.0) > 0.5) {
        n = gl::normalize(cam_forward_ * -1.0f);
        up = gl::normalize(cam_up_ - n * gl::dot(cam_up_, n));
    } else {
        n = cam_eye_ - c;
        n.y = 0;
        n = gl::dot(n, n) > 1e-8f ? gl::normalize(n) : gl::Vec3{1, 0, 0};
        up = {0, 1, 0};
    }
    const gl::Vec3 side = gl::cross(n, up);  // the card's +z: to the eye's left
    const float w = static_cast<float>(e.params.num(keys::sx, 1.0)), h = static_cast<float>(e.params.num(keys::sy, 1.0));
    gl::Mat4 m;
    m.m[0] = n.x, m.m[1] = n.y, m.m[2] = n.z;
    m.m[4] = up.x * h, m.m[5] = up.y * h, m.m[6] = up.z * h;
    m.m[8] = side.x * w, m.m[9] = side.y * w, m.m[10] = side.z * w;
    m.m[12] = c.x, m.m[13] = c.y, m.m[14] = c.z;
    scene_->set("uModel", m);
    scene_->set("uTexModel", m);
    const float frames = static_cast<float>(std::max(1.0, e.params.num(Key{"frames"}, 1.0)));
    const float frame = std::fmod(std::max(0.0f, std::floor(static_cast<float>(e.params.num(Key{"frame"}, 0.0)))), frames);
    scene_->set("uUVRect", frame / frames, 0.0f, 1.0f / frames, 1.0f);
    scene_->set("uCutout", 0.5f);
    scene_->set("uAlbedo", gl::Vec3{1, 1, 1});
    scene_->set("uRoughness", 1.0f);
    scene_->set("uSurface", 0.0f);
    scene_->set("uEmissive", 0.0f);
    scene_->set("uHighlight", 0.0f);
    scene_->set("uMirror", 0.0f);
    scene_->set("uTexMix", 1.0f);
    scene_->set("uSkin", 0.0f);
    scene_->set("uScreenUV", 0.0f);
    scene_->set("uCRT", 0.0f);
    // `glow`: how much it lights itself - a lit thing, or one held up to
    // the eye, whatever the light where it is.
    scene_->set("uGlow", static_cast<float>(e.params.num(Key{"glow"}, 0.0)));
    quad_.draw();
    scene_->set("uUVRect", 0.0f, 0.0f, 0.0f, 0.0f);
    scene_->set("uCutout", 0.0f);
    scene_->set("uTexMix", 0.0f);
    scene_->set("uGlow", 0.0f);
}

void GLWorldView::draw_crate(const State& st, const Element& e) {
    ++times_.draws;
    // `straddle`: it hangs in a doorway, half in each room, and is lit as
    // that by one rule wherever it is drawn - in the room the eye is in, or
    // seen through the doorway - each point by the rooms it is in, as far as
    // it is in them (uStraddle): the two pictures of it are one, and shut or
    // ajar it is lit the same. Seen through the doorway it is drawn whole: no
    // plane cuts it - but a mirror's (the first the view is given, in a
    // mirror's view): what is behind the glass is not in it.
    struct Hung {
        const gl::Program* p;
        float on;
        int clips = -1;
        ~Hung() {
            if (on < 0.5f) return;
            p->set("uStraddle", 0.0f);
            if (clips >= 0) p->set("uClipCount", clips);
        }
    } hung{scene_, static_cast<float>(e.params.num(Key{"straddle"}, 0.0))};
    if (hung.on > 0.5f) {
        scene_->set("uStraddle", 1.0f);
        if (guest_pass_) hung.clips = clip_count_, scene_->set("uClipCount", mirroring_ ? std::min(clip_count_, 1) : 0);
    }
    // `lit` 0: no light on it - only what it gives itself (a black that
    // takes no light, a thing seen by its own glow alone).
    struct Unlit {
        const gl::Program* p;
        bool on;
        ~Unlit() {
            if (on) p->set("uUnlit", 0.0f);
        }
    } unlit{scene_, e.params.num(Key{"lit"}, 1.0) < 0.5};
    if (unlit.on) scene_->set("uUnlit", 1.0f);
    // Its depth layer, for this draw alone.
    struct Layer {
        const gl::Program* p;
        ~Layer() { p->set("uDepthLayer", 0.0f); }
    } layer{scene_};
    scene_->set("uDepthLayer", static_cast<float>(e.params.num(Key{"depth_layer"}, 0.0)));
    set_model(box_matrix(st, e));
    scene_->set("uAlbedo", color_of(e, {0.8f, 0.5f, 0.25f}));
    scene_->set("uRoughness", static_cast<float>(e.params.num(Key{"roughness"}, 0.6)));
    scene_->set("uSurface", static_cast<float>(e.params.num(Key{"surface"}, 3.0)));
    scene_->set("uEmissive", static_cast<float>(e.params.num(Key{"emissive"}, 0.0)));
    scene_->set("uHighlight", e.id == highlight_ ? 1.0f : 0.0f);
    scene_->set("uGlow", 0.0f);
    // `mirror`: how much of the real sky it reflects, rather than the
    // light from all round - glossy stone, still water, under a sky.
    const float mirror = static_cast<float>(e.params.num(Key{"mirror"}, 0.0));
    scene_->set("uMirror", mirror);
    // `metal`: how metal it is, 0..1 - for this draw alone (a texture's
    // surface map says instead, where it has one).
    struct Metal {
        const gl::Program* p;
        ~Metal() { p->set("uMetal", 0.0f); }
    } metal{scene_};
    scene_->set("uMetal", static_cast<float>(std::clamp(e.params.num(Key{"metal"}, 0.0), 0.0, 1.0)));
    // `grime`: how lived-in it is (0 as made) - for this draw alone.
    struct Grime {
        const gl::Program* p;
        bool on;
        ~Grime() { if (on) p->set("uGrime", 0.0f); }
    } grime{scene_, e.params.num(Key{"grime"}, 0.0) > 0.0};
    if (grime.on) scene_->set("uGrime", static_cast<float>(std::clamp(e.params.num(Key{"grime"}, 0.0), 0.0, 1.0)));
    // `bend`: how far it bends, its corners off its middle - for this draw alone.
    struct Bend {
        const gl::Program* p;
        bool on;
        ~Bend() { if (on) p->set("uBend", 0.0f); }
    } bend{scene_, e.params.num(Key{"bend"}, 0.0) != 0.0};
    if (bend.on) scene_->set("uBend", static_cast<float>(e.params.num(Key{"bend"}, 0.0)));
    // Ripples spreading on it (sg::ripple) - for this draw alone.
    struct Ripples {
        const gl::Program* p;
        bool on;
        ~Ripples() { if (on) p->set("uRippleCount", 0); }
    } ripples{scene_, e.params.has(Key{"ripple_next"})};
    if (ripples.on) {
        static const auto names = [] {
            std::array<std::array<Key, 4>, kRipples> k;
            std::array<std::string, kRipples> u;
            for (int i = 0; i < kRipples; ++i) {
                const std::string at = "ripple" + std::to_string(i);
                k[i] = {Key{at + "_x"}, Key{at + "_z"}, Key{at + "_t"}, Key{at + "_a"}};
                u[i] = "uRipple[" + std::to_string(i) + "]";
            }
            return std::make_pair(k, u);
        }();
        int n = 0;
        for (int i = 0; i < kRipples; ++i) {
            const auto& k = names.first[static_cast<std::size_t>(i)];
            if (!e.params.has(k[2])) continue;
            scene_->set(names.second[static_cast<std::size_t>(n++)].c_str(), static_cast<float>(e.params.num(k[0])), static_cast<float>(e.params.num(k[1])),
                        static_cast<float>(e.params.num(k[2])), static_cast<float>(e.params.num(k[3])));
        }
        scene_->set("uRippleCount", n);
    }
    // A whirl in it (`swirl`, 0..1: a flush, a drain) about (`swirl_x`,
    // `swirl_z`, the room's frame; else where it stands), `swirl_r` wide -
    // for this draw alone.
    struct Whirl {
        const gl::Program* p;
        bool on;
        ~Whirl() { if (on) p->set("uSwirl", 0.0f, 0.0f, 0.0f, 0.0f); }
    } whirl{scene_, e.params.num(Key{"swirl"}, 0.0) > 0.0};
    if (whirl.on) {
        const Vec3d at = world_position(st, e);
        scene_->set("uSwirl", static_cast<float>(e.params.num(Key{"swirl_x"}, at.x)), static_cast<float>(e.params.num(Key{"swirl_z"}, at.z)),
                    static_cast<float>(e.params.num(Key{"swirl_r"}, 0.1)), static_cast<float>(std::min(e.params.num(Key{"swirl"}, 0.0), 1.0)));
    }
    // A land's water, how deep; a road's lines.
    struct Land {
        GLWorldView* view;
        bool on;
        float lines;
        ~Land() {
            if (on) view->unbind_land();
            if (lines > 0.5f) view->scene_->set("uLines", 0.0f);
        }
    } land{this, false, static_cast<float>(e.params.num(Key{"lines"}, 0.0))};
    if (land.lines > 0.5f) scene_->set("uLines", 1.0f);
    if (e.params.has(Key{"splat"}) && bind_land(st, e)) {
        land.on = true;
        scene_->set("uTexMix", 0.0f);
        scene_->set("uSkin", 0.0f);
        shape_of(st, e).draw();
        if (mirror != 0.0f) scene_->set("uMirror", 0.0f);
        return;
    }
    // A picture of its state's, tiled over the world - or, if it says `uv`,
    // worn by its faces' own places on it (a model made with them), with
    // the maps that go with it read the same way: its normal map
    // (`skin_normal`) and surface map (`skin_surface`); cut out where its
    // alpha is clear (`cutout`), lit from whichever side it is seen
    // (`two_sided`), letting light through (`translucent`), and strands
    // (`hair`: lit across them, not off the card).
    static const Key skin_key{"skin"}, uv_key{"uv"}, normal_key{"skin_normal"}, surface_key{"skin_surface"}, cutout_key{"cutout"}, subsurface_key{"subsurface"}, hair_key{"hair"},
        two_key{"two_sided"}, through_key{"translucent"}, dx_key{"normal_dx"}, strength_key{"normal_strength"};
    if (e.params.has(skin_key) && bind_skin(st, e)) {
        const bool uv = e.params.num(uv_key, 0.0) > 0.5;
        scene_->set("uTexMix", 1.0f);
        scene_->set("uSkin", uv ? 0.0f : 2.0f);
        scene_->set("uTile", static_cast<float>(e.params.num(Key{"tile"}, 1.0)));
        scene_->set("uScreenUV", 0.0f);
        scene_->set("uCRT", 0.0f);
        const float cut = static_cast<float>(std::clamp(e.params.num(cutout_key, 0.0), 0.0, 1.0));
        const float two = e.params.num(two_key, 0.0) > 0.5 ? 1.0f : 0.0f;
        const float through = two > 0.0f ? static_cast<float>(std::clamp(e.params.num(through_key, 0.0), 0.0, 1.0)) : 0.0f;
        const std::string* nmap = uv ? e.params.text(normal_key) : nullptr;
        const std::string* smap = uv ? e.params.text(surface_key) : nullptr;
        const bool normals = nmap && bind_worn(st, *nmap, false, 10);
        const bool surface = smap && bind_worn(st, *smap, false, 9);
        const gl::Mesh& mesh = normals ? shape_of(st, e) : shape_seen(st, e);
        if (normals && !mesh.tangents_made()) mesh.set_tangents(tangents_of(st, e));
        scene_->set("uCutout", cut);
        const float subsurface = static_cast<float>(std::clamp(e.params.num(subsurface_key, 0.0), 0.0, 1.0));
        scene_->set("uSubsurface", subsurface);
        const float hair = static_cast<float>(std::clamp(e.params.num(hair_key, 0.0), 0.0, 1.0));
        if (hair > 0.0f) scene_->set("uHair", hair);
        scene_->set("uTwoSided", two);
        scene_->set("uTranslucent", through);
        scene_->set("uNormalMapOn", normals ? 1.0f : 0.0f);
        scene_->set("uSurfaceMapOn", surface ? 1.0f : 0.0f);
        if (normals) {
            scene_->set("uNormalStrength", static_cast<float>(e.params.num(strength_key, 1.0)));
            scene_->set("uNormalFlipY", e.params.num(dx_key, 0.0) > 0.5 ? 1.0f : -1.0f);
        }
        mesh.draw();
        if (cut > 0.0f) scene_->set("uCutout", 0.0f);
        if (subsurface > 0.0f) scene_->set("uSubsurface", 0.0f);
        if (hair > 0.0f) scene_->set("uHair", 0.0f);
        if (two > 0.0f) scene_->set("uTwoSided", 0.0f), scene_->set("uTranslucent", 0.0f);
        if (normals) scene_->set("uNormalMapOn", 0.0f), scene_->set("uNormalStrength", 1.0f);
        if (surface) scene_->set("uSurfaceMapOn", 0.0f);
        scene_->set("uSkin", 0.0f);
        scene_->set("uTexMix", 0.0f);
        if (mirror != 0.0f) scene_->set("uMirror", 0.0f);
        return;
    }
    // A surface bound to a mesh is its skin: an atlas, a cell a face - or a
    // texture worn by a thing it is part of.
    const Element* holder = skin_holder(st, e);
    auto skin = holder ? bound_surfaces().find(holder->id) : bound_surfaces().end();
    if (skin != bound_surfaces().end()) {
        BoundSurface& bound = skin->second;
        Surface2D& surf = *bound.surface;
        upload_skin(bound);
        bound.texture.bind(0);
        scene_->set("uTexMix", 1.0f);
        scene_->set("uSkin", 1.0f);
        scene_->set("uScreenUV", 0.0f);
        scene_->set("uCRT", 0.0f);
        // A texture says how it is worn: tiled round the thing by the metre,
        // and how softly a curve goes from one way's cell to the next.
        const auto* tex = dynamic_cast<const Texture*>(&surf);
        // A picture (not a texture's six cells) worn by a card - a thing one
        // way far thinner than the others - is seen whole on each face: a
        // card's edges are no faces to give five sixths of it to.
        const double sizes[3] = {holder->params.num(keys::sx, 1.0), holder->params.num(keys::sy, 1.0), holder->params.num(keys::sz, 1.0)};
        const bool card = !tex && std::min({sizes[0], sizes[1], sizes[2]}) < 0.05 * (sizes[0] + sizes[1] + sizes[2] - std::min({sizes[0], sizes[1], sizes[2]}) -
                                                                                  std::max({sizes[0], sizes[1], sizes[2]}));
        scene_->set("uSkinOne", card ? 1.0f : 0.0f);
        // (A thing that says `cutout` is cut away where the picture it wears is
        // clear - a card wearing a sheet that paints only some of itself.)
        const float cut = static_cast<float>(std::clamp(e.params.num(Key{"cutout"}, 0.0), 0.0, 1.0));
        if (cut > 0.0f) scene_->set("uCutout", cut);
        if (tex) {
            const Element& m = tex->map();
            const SkinFrame& f = skin_frame(st, *holder);
            scene_->set("uSkinFramed", 1.0f);
            scene_->set("uSkinFrame", f.to_unit);
            // (A texture that says `room_grid`: tiled from the room's origin, so
            // the pieces of one wall meet on one grid.)
            scene_->set("uSkinRoom", m.params.num(Key{"room_grid"}, 0.0) > 0.5 ? 1.0f : 0.0f);
            scene_->set("uSkinSize", f.size);
            scene_->set("uSkinTile", static_cast<float>(m.params.num("tile", 0.0)));
            scene_->set("uSkinScatter", static_cast<float>(m.params.num("scatter", 0.0)), static_cast<float>(m.params.num("scatter_turn", 3.14159265)));
            scene_->set("uSkinBlend", static_cast<float>(m.params.num("blend", 0.0)));
            scene_->set("uSkinRelief", static_cast<float>(m.params.num("relief", 0.0)));
            set_skin_maps(*scene_, &bound);
            wear_shape(st, e, shape_seen(st, e), *tex);
        }
        shape_seen(st, e).draw();
        if (tex) scene_->set("uSkinRoom", 0.0f), scene_->set("uSkinFramed", 0.0f), scene_->set("uSkinTile", 0.0f), scene_->set("uSkinScatter", 0.0f, 0.0f), scene_->set("uSkinBlend", 0.0f), scene_->set("uSkinRelief", 0.0f), set_skin_maps(*scene_, nullptr);
        if (card) scene_->set("uSkinOne", 0.0f);
        if (cut > 0.0f) scene_->set("uCutout", 0.0f);
        scene_->set("uSkin", 0.0f);
        scene_->set("uTexMix", 0.0f);
        if (mirror != 0.0f) scene_->set("uMirror", 0.0f);
        return;
    }
    scene_->set("uTexMix", 0.0f);
    shape_seen(st, e).draw();
    if (mirror != 0.0f) scene_->set("uMirror", 0.0f);
}

void GLWorldView::draw_lamp(const Spatial3D& world, const Element& e) {
    // A sun hangs from nothing; nor does a lamp that says it is no fixture.
    if (e.params.num(Key{"fixture"}, 1.0) < 0.5 || e.params.num(Key{"sun"}, 0.0) > 0.5) return;
    // (Seen from the lamp itself - its cube of distances - its own fitting
    // is not in the way of its light.)
    if (e.id == own_lamp_) return;
    const gl::Vec3 pos = to_vec3(pose_of(world, e).position);
    const gl::Vec3 color = color_of(e, {1.0f, 0.93f, 0.82f});
    const float room_h = static_cast<float>(world.params().num(Key{"room_h"}, 4.0));

    draw_solid(room_local(gl::Mat4::translate({pos.x, pos.y + 0.12f, pos.z}) *
                   gl::Mat4::scale({0.62f, 0.22f, 0.62f})),
               {0.12f, 0.11f, 0.10f}, 0.4f, 0.0f);
    // The shade glows while the lamp is on, and is only glass when it is off.
    const float lit = static_cast<float>(std::min(1.0, e.params.num(keys::intensity, 1.0) * 2.0));
    draw_solid(room_local(gl::Mat4::translate(pos) * gl::Mat4::scale({0.30f, 0.16f, 0.30f})), color, 0.2f,
               0.0f, 6.0f * lit + 0.02f);
    const float stem = std::max(0.05f, room_h - pos.y - 0.2f);
    draw_solid(room_local(gl::Mat4::translate({pos.x, pos.y + 0.2f + stem * 0.5f, pos.z}) *
                   gl::Mat4::scale({0.035f, stem, 0.035f})),
               {0.09f, 0.09f, 0.10f}, 0.8f, 0.0f);
}

}  // namespace sg::render
