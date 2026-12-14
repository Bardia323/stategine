#include <fstream>
// The GL view's passes after the scene: ambient occlusion, bloom, the
// eye's exposure, the composite and the finish; and what makes the eye's
// picture whole over frames - the TAA, or the card's own upscaler (DLSS).
#include "sg/gl/World.hpp"

#include <cstdio>
#include <cstdlib>

#if defined(SG_NATIVE_GPU)
#include "sg/gl/Native.hpp"
#endif

namespace sg::render {

bool GLWorldView::reprojection(const gl::Mat4& last_vp, const void* last_world, const std::vector<std::pair<const void*, gl::Mat4>>& last_rooms,
                               const gl::Vec3& last_eye, gl::Mat4& out) const {
    // How the view moved since the last frame - in one world; carried across
    // a doorway into a room drawn in both frames (one space: a room beside
    // it), by where that room stood in each - so what was seen is brought
    // over to where it is now, not left where it was on the screen.
    out = gl::Mat4::identity();
    if (taa_world_ == last_world) {
        const gl::Vec3 d = taa_eye_ - last_eye;
        if (gl::dot(d, d) > 4.0f) return false;  // (put somewhere else)
        out = last_vp * taa_vp_.inverse();
        return true;
    }
    // (A room in both frames: from this frame to its own, and on to the last's.)
    for (const auto& [room, now] : taa_rooms_)
        for (const auto& [was_room, was] : last_rooms)
            if (room == was_room && room == last_world) {
                out = last_vp * was * now.inverse() * taa_vp_.inverse();
                return true;
            }
    return false;
}

void GLWorldView::run_mosh(float amount) {
    if (!mosh_prog_) mosh_prog_ = std::make_unique<gl::Program>(gl::post_vs(), gl::mosh_fs(), "mosh");
    const int w = scene_src_->width(), h = scene_src_->height();
    bool fresh = !mosh_held_;
    for (gl::RenderTarget* t : {&mosh_history_[0], &mosh_history_[1], &mosh_last_})
        if (!t->valid() || t->width() != w || t->height() != h) t->create(w, h, gl::GL_RGBA16F, 0, false), fresh = true;
    // (Across a crossing it goes on: what cannot be found where it was is
    // carried by nothing of the view's this frame - not started again.)
    gl::Mat4 reproject;
    reprojection(mosh_last_vp_, mosh_last_world_, mosh_last_rooms_, mosh_last_eye_, reproject);
    gl::RenderTarget& out = mosh_history_[1 - mosh_front_];
    gl::glDisable(gl::GL_DEPTH_TEST);
    gl::glDisable(gl::GL_BLEND);
    out.bind();
    gl::glViewport(0, 0, w, h);
    const gl::Program& p = *mosh_prog_;
    p.use();
    p.set("uCurrent", 0);
    p.set("uMoshed", 1);
    p.set("uLast", 2);
    p.set("uDepth", 3);
    scene_src_->bind_color(0);
    mosh_history_[mosh_front_].bind_color(1);
    mosh_last_.bind_color(2);
    depth_.bind_depth(3);
    p.set("uReproject", reproject);
    p.set("uTexel", 1.0f / static_cast<float>(w), 1.0f / static_cast<float>(h));
    p.set("uAmount", amount);
    p.set("uBlock", std::max(8.0f, std::round(static_cast<float>(h) / 56.0f)));  // (16 at 900: a codec's macroblock)
    p.set("uFresh", fresh ? 1.0f : 0.0f);
    p.set("uReversedZ", gl::reversed_depth() ? 1.0f : 0.0f);
    screen_.draw();
    gl::glActiveTexture(gl::GL_TEXTURE0);
    scene_src_->blit_to(mosh_last_);
    mosh_front_ = 1 - mosh_front_;
    mosh_held_ = true;
    scene_src_ = &out;
    mosh_last_vp_ = taa_vp_;
    mosh_last_world_ = taa_world_;
    mosh_last_rooms_ = taa_rooms_;
    mosh_last_eye_ = taa_eye_;
}

float GLWorldView::drawn_scale() const {
    float s = 1.0f;
    if (dlss_on()) s = render::dlss_scale(q_.upscaler == Quality::upscale_dlaa ? Quality::dlss_native : q_.dlss_mode);
    else if (taa_on() && q_.render_scale < 0.999f) s = std::max(q_.render_scale, 0.5f);
    if (q_.max_pixels > 0 && out_w_ > 0 && out_h_ > 0) {
        const double px = static_cast<double>(out_w_) * static_cast<double>(out_h_);
        if (px > static_cast<double>(q_.max_pixels))
            s = std::min(s, std::max(0.5f, static_cast<float>(std::sqrt(static_cast<double>(q_.max_pixels) / px))));
    }
    return s;
}

void GLWorldView::run_taa() {
    if (!taa_prog_) taa_prog_ = std::make_unique<gl::Program>(gl::post_vs(), gl::taa_fs(), "taa");
    const int w = scene_src_->width(), h = scene_src_->height();
    // (Drawn at fewer pixels than the screen's: what it makes is the screen's.)
    const bool up = drawn_scale() < 1.0f && out_w_ > w;
    const int ow = up ? out_w_ : w, oh = up ? out_h_ : h;
    bool fresh = !taa_held_;
    for (gl::RenderTarget& t : taa_history_)
        if (!t.valid() || t.width() != ow || t.height() != oh) t.create(ow, oh, gl::GL_RGBA16F, 0, false), fresh = true;
    // How the view moved since the last frame (reprojection).
    gl::Mat4 reproject;
    // (Not drawn with the last, or jumped: what was seen cannot be put where
    // it is now, and left as it stood it would ghost over the room come into.)
    if (!reprojection(taa_last_vp_, taa_last_world_, taa_last_rooms_, taa_last_eye_, reproject)) fresh = true;
    gl::RenderTarget& out = taa_history_[1 - taa_front_];
    gl::glDisable(gl::GL_DEPTH_TEST);
    gl::glDisable(gl::GL_BLEND);
    out.bind();
    gl::glViewport(0, 0, ow, oh);
    const gl::Program& p = *taa_prog_;
    p.use();
    p.set("uCurrent", 0);
    p.set("uHistory", 1);
    p.set("uDepth", 2);
    scene_src_->bind_color(0);
    taa_history_[taa_front_].bind_color(1);
    depth_.bind_depth(2);
    p.set("uReproject", reproject);
    p.set("uJitter", 2.0f * jitter_x_ / static_cast<float>(w), 2.0f * jitter_y_ / static_cast<float>(h));
    p.set("uTexel", 1.0f / static_cast<float>(w), 1.0f / static_cast<float>(h));
    p.set("uOutTexel", 1.0f / static_cast<float>(ow), 1.0f / static_cast<float>(oh));
    p.set("uUp", up ? 1.0f : 0.0f);
    p.set("uFresh", fresh ? 1.0f : 0.0f);
    p.set("uReversedZ", gl::reversed_depth() ? 1.0f : 0.0f);
    screen_.draw();
    gl::glActiveTexture(gl::GL_TEXTURE0);
    taa_front_ = 1 - taa_front_;
    taa_held_ = true;
    scene_src_ = &out;
    taa_last_vp_ = taa_vp_;
    taa_last_world_ = taa_world_;
    taa_last_rooms_ = taa_rooms_;
    taa_last_eye_ = taa_eye_;
}

gl::Mat4 GLWorldView::motion_was_of(const void* room, const gl::Mat4& now_frame) const {
    for (const auto& [r, was] : motion_last_rooms_)
        if (r == room) return motion_last_vp_ * was;
    return motion_last_vp_ * now_frame;
}

void GLWorldView::run_motion() {
    if (!motion_prog_) motion_prog_ = std::make_unique<gl::Program>(gl::post_vs(), gl::motion_fs(), "motion");
    const int w = depth_.width(), h = depth_.height();
    for (gl::RenderTarget* t : {&motion_seen_, &motion_})
        if (!t->valid() || t->width() != w || t->height() != h) t->create(w, h, gl::GL_RG16F, 0, false);
    // What the scene said of each pixel (made one of its samples), or, where
    // it said nothing this frame, nothing known.
    if (scene_ms().has_third() && scene_ms().width() == w && scene_ms().height() == h) {
        scene_ms().third_to(motion_seen_);
    } else {
        motion_seen_.bind();
        gl::glClearColor(1e4f, 1e4f, 0.0f, 0.0f);
        gl::glClear(gl::GL_COLOR_BUFFER_BIT);
    }
    gl::Mat4 reproject;
    const bool held = motion_held_ && reprojection(motion_last_vp_, motion_last_world_, motion_last_rooms_, motion_last_eye_, reproject);
    gl::glDisable(gl::GL_DEPTH_TEST);
    gl::glDisable(gl::GL_BLEND);
    motion_.bind();
    gl::glViewport(0, 0, w, h);
    const gl::Program& p = *motion_prog_;
    p.use();
    p.set("uMoved", 0);
    p.set("uDepth", 1);
    motion_seen_.bind_color(0);
    depth_.bind_depth(1);
    p.set("uReproject", reproject);
    p.set("uJitter", 2.0f * jitter_x_ / static_cast<float>(w), 2.0f * jitter_y_ / static_cast<float>(h));
    p.set("uSize", static_cast<float>(w), static_cast<float>(h));
    p.set("uReversedZ", gl::reversed_depth() ? 1.0f : 0.0f);
    p.set("uFresh", held ? 0.0f : 1.0f);
    screen_.draw();
    gl::glActiveTexture(gl::GL_TEXTURE0);
}

void GLWorldView::keep_motion() {
    if (!motion_on()) {
        motion_held_ = false;
        moved_last_.clear(), moved_now_.clear();
        return;
    }
    motion_last_vp_ = taa_vp_;
    motion_last_world_ = taa_world_;
    motion_last_rooms_ = taa_rooms_;
    motion_last_eye_ = taa_eye_;
    moved_last_.swap(moved_now_);
    moved_now_.clear();
    motion_held_ = true;
}

void GLWorldView::ask_dlss() {
    if (q_.upscaler == Quality::upscale_taa || dlss_can_ != 0 || !eye_view()) return;
    std::string why;
#if defined(SG_NATIVE_GPU)
    const bool can = gl::can_upscale(why);
#else
    const bool can = false;
    why = "the engine was built without its native backends (SG_NATIVE_GPU)";
#endif
    dlss_can_ = can ? 1 : -1;
    if (!can) {
        // (Said once: the eye is smoothed by the TAA in its place.)
        dlss_why_ = why;
        std::fprintf(stderr, "render: DLSS asked for, but %s - smoothed by TAA instead\n", why.c_str());
        return;
    }
    dlss_why_.clear();
    // (Its picture is of one sample a pixel: targets made again without any.)
    if (msaa_ > 0 && target_w_ > 0) {
        parked_.clear();
        make_targets(target_w_, target_h_);
    }
}

void GLWorldView::run_dlss() {
    run_motion();
    if (!dlss_out_.valid() || dlss_out_.width() != out_w_ || dlss_out_.height() != out_h_) dlss_out_.create(out_w_, out_h_, gl::GL_RGBA16F, 0, false);
    gl::Mat4 reproject;
    const bool held = taa_held_ && motion_held_ && reprojection(motion_last_vp_, motion_last_world_, motion_last_rooms_, motion_last_eye_, reproject);
    std::string why;
    bool done = false;
#if defined(SG_NATIVE_GPU)
    // (Its jitter as it sees it: the part of a drawn pixel the view was moved
    // by, its rows as the pictures keep them - GL's, the lowest first, for
    // the motion and the depth alike. SG_DLSS_JITTER turns either way over,
    // to try.)
    static const auto turned = [] {
        float x = 1.0f, y = 1.0f;
        if (const char* j = std::getenv("SG_DLSS_JITTER")) std::sscanf(j, "%f,%f", &x, &y);
        return std::make_pair(x, y);
    }();
    static const auto back = [] {
        float x = -1.0f, y = -1.0f;
        if (const char* j = std::getenv("SG_DLSS_MOTION")) std::sscanf(j, "%f,%f", &x, &y);
        return std::make_pair(x, y);
    }();
    gl::Upscale u;
    u.color = scene_src_->color_texture();
    u.depth = depth_.depth_texture();
    u.motion = motion_.color_texture();
    u.output = dlss_out_.color_texture();
    u.jitter_x = jitter_x_ * turned.first, u.jitter_y = jitter_y_ * turned.second;
    // (The motion is from where a pixel was to where it is: DLSS asks the way back.)
    u.motion_x = back.first, u.motion_y = back.second;
    u.reset = !held;
    u.reversed = gl::reversed_depth();
    u.quality = q_.upscaler == Quality::upscale_dlaa ? Quality::dlss_native : q_.dlss_mode;
    u.frame_ms = static_cast<float>(fixed_step_ * 1000.0);
    // (The eye's exposure, as the composite will give it: its look's and its own adjustment.)
    u.exposure = static_cast<float>(setting(post_, passes::composite, "uExposure", 1.0)) * exposure_gain();
    done = gl::upscale(u, why);
#else
    why = "the engine was built without its native backends";
#endif
    if (!done) {
        // (It could not, after all: the TAA from now on, and why said once.)
        dlss_can_ = -1;
        dlss_why_ = why;
        std::fprintf(stderr, "render: DLSS did not run (%s) - smoothed by TAA instead\n", why.c_str());
        return;
    }
    taa_held_ = true;
    scene_src_ = &dlss_out_;
}

void GLWorldView::run_ao(float strength, float radius) {
    if (!ao_prog_) {
        ao_prog_ = std::make_unique<gl::Program>(gl::post_vs(), gl::ao_fs(), "ao");
        ao_blur_prog_ = std::make_unique<gl::Program>(gl::post_vs(), gl::ao_blur_fs(), "ao blur");
        ao_apply_prog_ = std::make_unique<gl::Program>(gl::post_vs(), gl::ao_apply_fs(), "ao apply");
    }
    gl::glDisable(gl::GL_DEPTH_TEST);
    scene_ms().blit_depth_to(depth_);
    const float tan_half = std::tan(view_.fov * 0.5f);

    ao_a_.bind();
    ao_prog_->use();
    ao_prog_->set("uDepth", 0);
    depth_.bind_depth(0);
    ao_prog_->set("uTexel", 1.0f / static_cast<float>(ao_a_.width()), 1.0f / static_cast<float>(ao_a_.height()));
    ao_prog_->set("uNear", view_.znear);
    ao_prog_->set("uReversedZ", gl::reversed_depth() ? 1.0f : 0.0f);
    ao_prog_->set("uFar", view_.zfar);
    ao_prog_->set("uTanHalf", tan_half);
    ao_prog_->set("uAspect", view_.aspect);
    ao_prog_->set("uRadius", radius);
    // (Turned each frame where frames are averaged - the average is the integral; still where they are not.)
    ao_prog_->set("uFrame", taa_on() || dlss_on() ? static_cast<float>(frame_count_ % 64) : 0.0f);
    ao_prog_->set("uSlices", static_cast<int>(setting(post_, passes::composite, "ao.slices", 3.0)));
    ao_prog_->set("uSteps", static_cast<int>(setting(post_, passes::composite, "ao.steps", 6.0)));
    screen_.draw();

    ao_b_.bind();
    ao_blur_prog_->use();
    ao_blur_prog_->set("uAO", 0);
    ao_blur_prog_->set("uDepth", 1);
    ao_a_.bind_color(0);
    depth_.bind_depth(1);
    ao_blur_prog_->set("uTexel", 1.0f / static_cast<float>(ao_b_.width()), 1.0f / static_cast<float>(ao_b_.height()));
    ao_blur_prog_->set("uNear", view_.znear);
    ao_blur_prog_->set("uReversedZ", gl::reversed_depth() ? 1.0f : 0.0f);
    ao_blur_prog_->set("uFar", view_.zfar);
    screen_.draw();

    lit_.bind();
    ao_apply_prog_->use();
    ao_apply_prog_->set("uScene", 0);
    ao_apply_prog_->set("uAO", 1);
    ao_apply_prog_->set("uStrength", strength);
    ao_apply_prog_->set("uBounce", static_cast<float>(setting(post_, passes::composite, "ao.bounce", 0.3)));
    ao_apply_prog_->set("uShow", static_cast<float>(setting(post_, passes::composite, "ao.show", 0.0)));
    ao_apply_prog_->set("uDepth", 2);
    ao_apply_prog_->set("uNear", view_.znear);
    ao_apply_prog_->set("uReversedZ", gl::reversed_depth() ? 1.0f : 0.0f);
    ao_apply_prog_->set("uFar", view_.zfar);
    ao_apply_prog_->set("uTexel", 1.0f / static_cast<float>(lit_.width()), 1.0f / static_cast<float>(lit_.height()));
    ao_apply_prog_->set("uBilateral", ao_b_.width() < lit_.width() ? 1.0f : 0.0f);
    resolve_.bind_color(0);
    ao_b_.bind_color(1);
    depth_.bind_depth(2);
    screen_.draw();
    gl::glActiveTexture(gl::GL_TEXTURE0);
}

void GLWorldView::run_bloom() {
    gl::glDisable(gl::GL_DEPTH_TEST);
    // A view seen only in part (own_seen_: a window in its own look) gathers
    // its glow only there: the rest of its pictures is nothing.
    if (scissor_to(own_seen_, bloom_b_.width(), bloom_b_.height())) {
        gl::glDisable(gl::GL_SCISSOR_TEST);
        bloom_b_.bind();
        gl::glClear(gl::GL_COLOR_BUFFER_BIT);
    }
    bloom_a_.bind();
    gl::glClear(gl::GL_COLOR_BUFFER_BIT);
    const bool part = scissor_to(own_seen_, bloom_a_.width(), bloom_a_.height());
    const gl::Program& bright = *program_for(post_.shown(), passes::bright);
    bright.use();
    apply_uniforms(bright, post_, passes::bright);
    // How bright a thing must be to glow is as the eye sees it: an eye
    // adjusted down for a bright place (the gain under 1) glows only at what
    // is bright for there - not at all of a sunlit desert.
    if (const float gain = exposure_gain(); gain != 1.0f)
        bright.set("uThreshold", static_cast<float>(setting(post_, passes::bright, "uThreshold", q_.bloom_threshold)) / std::max(gain, 1e-6f));
    bright.set("uScene", 0);
    scene_src_->bind_color(0);
    screen_.draw();

    const gl::Program& blur = *program_for(post_.shown(), passes::blur);
    blur.use();
    apply_uniforms(blur, post_, passes::blur);
    blur.set("uSource", 0);
    const float tx = 1.0f / static_cast<float>(bloom_a_.width());
    const float ty = 1.0f / static_cast<float>(bloom_a_.height());
    const long rounds = std::lround(setting(post_, passes::blur, "passes", q_.bloom_passes));
    for (long i = 0; i < rounds; ++i) {
        bloom_b_.bind();
        blur.set("uDirection", tx, 0.0f);
        bloom_a_.bind_color(0);
        screen_.draw();

        bloom_a_.bind();
        blur.set("uDirection", 0.0f, ty);
        bloom_b_.bind_color(0);
        screen_.draw();
    }
    // (The wide glow's levels are small: whole.)
    if (part) gl::glDisable(gl::GL_SCISSOR_TEST);
    run_wide_bloom(static_cast<float>(setting(post_, passes::blur, "wide", 0.5)));
}

void GLWorldView::run_wide_bloom(float wide) {
    if (wide <= 0.0f || bloom_levels_ == 0) return;
    if (!bloom_down_) {
        bloom_down_ = std::make_unique<gl::Program>(gl::post_vs(), gl::bloom_down_fs(), "bloom down");
        bloom_up_ = std::make_unique<gl::Program>(gl::post_vs(), gl::bloom_up_fs(), "bloom up");
    }
    const auto texel = [](const gl::RenderTarget& t) {
        return std::pair{1.0f / static_cast<float>(t.width()), 1.0f / static_cast<float>(t.height())};
    };
    bloom_down_->use();
    bloom_down_->set("uSource", 0);
    const gl::RenderTarget* from = &bloom_a_;
    for (int i = 0; i < bloom_levels_; ++i) {
        bloom_chain_[i].bind();
        from->bind_color(0);
        const auto [tx, ty] = texel(*from);
        bloom_down_->set("uTexel", tx, ty);
        bloom_down_->set("uFirst", i == 0 ? 1.0f : 0.0f);
        screen_.draw();
        from = &bloom_chain_[i];
    }
    bloom_up_->use();
    bloom_up_->set("uSource", 0);
    bloom_up_->set("uWeight", 1.0f);
    gl::glEnable(gl::GL_BLEND);
    gl::glBlendFunc(gl::GL_ONE, gl::GL_ONE);
    for (int i = bloom_levels_ - 1; i > 0; --i) {
        bloom_chain_[i - 1].bind();
        bloom_chain_[i].bind_color(0);
        const auto [tx, ty] = texel(bloom_chain_[i]);
        bloom_up_->set("uTexel", tx, ty);
        screen_.draw();
    }
    // Every level has added the whole of the light once: their sum,
    // divided among them, is as bright as the tight bloom it came from.
    bloom_a_.bind();
    bloom_chain_[0].bind_color(0);
    const auto [tx, ty] = texel(bloom_chain_[0]);
    bloom_up_->set("uTexel", tx, ty);
    bloom_up_->set("uWeight", 1.0f / static_cast<float>(bloom_levels_));
    gl::glBlendColor(0.0f, 0.0f, 0.0f, std::min(wide, 1.0f));
    gl::glBlendFunc(gl::GL_CONSTANT_ALPHA, gl::GL_ONE_MINUS_CONSTANT_ALPHA);
    screen_.draw();
    gl::glDisable(gl::GL_BLEND);
}

void GLWorldView::adapt_exposure() {
    if (root_) return;  // a screen's picture, or a doorway's: the eye is the view on the screen's
    Exposure& x = exposure_;
    x.weight = static_cast<float>(std::clamp(setting(post_, passes::scene, "exposure.auto", 0.0), 0.0, 1.0));
    if (x.weight <= 0.0f) {
        // Not adjusting: the next time it does, it starts where it measures.
        x.known = false, x.ev = 0.0;
        x.asked[0] = x.asked[1] = false;
        return;
    }
    // What was asked for last frame is on the card's side by now: read
    // without waiting for this frame's drawing.
    const int last = x.next ^ 1;
    if (x.asked[last]) {
        float rgba[4] = {0, 0, 0, 0};
        gl::glBindBuffer(gl::GL_PIXEL_PACK_BUFFER, x.pbo[last]);
        gl::glGetBufferSubData(gl::GL_PIXEL_PACK_BUFFER, 0, sizeof rgba, rgba);
        gl::glBindBuffer(gl::GL_PIXEL_PACK_BUFFER, 0);
        x.asked[last] = false;
        if (rgba[1] > 0.0f && std::isfinite(rgba[0])) x.target = exposure_target(rgba);
    }
    if (!x.known || x.settle) return;  // measured at once this frame (meter_exposure)
    // A camera opens up slowly in the dark and stops down faster in bright light
    // (`exposure.rate.up`, `exposure.rate.down`, stops a second; down defaults to 2x rate).
    const double rate = std::max(0.0, setting(post_, passes::scene, "exposure.rate", 1.5));
    const double up = std::max(0.0, setting(post_, passes::scene, "exposure.rate.up", rate));
    const double down = std::max(0.0, setting(post_, passes::scene, "exposure.rate.down", rate * 2.0));
    x.ev += std::clamp(x.target - x.ev, -down * dt_, up * dt_);
}

void GLWorldView::meter_exposure() {
    if (root_ || exposure_.weight <= 0.0f || !scene_src_->valid()) return;
    Exposure& x = exposure_;
    if (!meter_prog_) {
        meter_prog_ = std::make_unique<gl::Program>(gl::post_vs(), gl::exposure_meter_fs(), "exposure meter");
        x.meter.create(kMeterW, kMeterH, gl::GL_RGBA16F, 0, false);
        gl::glGenBuffers(2, x.pbo);
        for (gl::GLuint b : x.pbo) {
            gl::glBindBuffer(gl::GL_PIXEL_PACK_BUFFER, b);
            gl::glBufferData(gl::GL_PIXEL_PACK_BUFFER, 4 * sizeof(float), nullptr, gl::GL_STREAM_READ);  // (room for all four: a browser reads a picture back RGBA)
        }
        gl::glBindBuffer(gl::GL_PIXEL_PACK_BUFFER, 0);
    }
    gl::glDisable(gl::GL_DEPTH_TEST);
    x.meter.bind();
    meter_prog_->use();
    meter_prog_->set("uScene", 0);
    meter_prog_->set("uCell", 1.0f / kMeterW, 1.0f / kMeterH);
    meter_prog_->set("uSpot", static_cast<float>(std::max(0.02, setting(post_, passes::scene, "exposure.spot", 0.2))));
    meter_prog_->set("uEdge", static_cast<float>(std::max(0.0, setting(post_, passes::scene, "exposure.edge", 0.25))));
    meter_prog_->set("uCeiling", static_cast<float>(std::max(0.0, setting(post_, passes::scene, "exposure.ceiling", 0.0))));
    scene_src_->bind_color(0);
    screen_.draw();
    x.meter.mipmap();  // (leaves the meter's picture bound to unit 0)
    if (!x.known || x.settle) {
        // Settling: read now, and the eye is where it measures this frame.
        float rgba[4] = {0, 0, 0, 0};
        gl::glGetTexImage(gl::GL_TEXTURE_2D, kMeterLevels - 1, gl::GL_RGBA, gl::GL_FLOAT, rgba);
        x.target = rgba[1] > 0.0f && std::isfinite(rgba[0]) ? exposure_target(rgba) : 0.0;
        x.ev = x.target;
        x.known = true, x.settle = false;
        x.asked[0] = x.asked[1] = false;
        return;
    }
    gl::glBindBuffer(gl::GL_PIXEL_PACK_BUFFER, x.pbo[x.next]);
    gl::glGetTexImage(gl::GL_TEXTURE_2D, kMeterLevels - 1, gl::GL_RGBA, gl::GL_FLOAT, nullptr);
    gl::glBindBuffer(gl::GL_PIXEL_PACK_BUFFER, 0);
    x.asked[x.next] = true;
    x.next ^= 1;
}

double GLWorldView::exposure_target(const float rgba[4]) const {
    const double mean_log = static_cast<double>(rgba[0]) / static_cast<double>(rgba[1]);
    const double hl = std::max(0.0, setting(post_, passes::scene, "exposure.highlight", 0.0));
    double protect = 0.0;
    if (hl > 0.0 && std::isfinite(rgba[2])) {
        const double bright = static_cast<double>(rgba[2]) / static_cast<double>(rgba[1]);
        const double ht = std::clamp((bright - 0.064) / (0.39 - 0.064), 0.0, 1.0);
        protect = std::log2(1.0 + hl * (ht * ht * (3.0 - 2.0 * ht)));
    }
    const double key = std::max(1e-4, setting(post_, passes::scene, "exposure.key", 0.18));
    const double lo = setting(post_, passes::scene, "exposure.min", -8.0);
    const double hi = setting(post_, passes::scene, "exposure.max", 8.0);
    return std::clamp(std::log2(key) - mean_log - protect, std::min(lo, hi), std::max(lo, hi));
}

float GLWorldView::exposure_gain() const {
    // A doorway drawn in its own look is seen by the eye on the screen: with
    // its adjustment. A screen's picture is a picture: its look's own.
    const Exposure& x = root_ ? (film_of_viewer_ ? root_->exposure_ : exposure_) : exposure_;
    if (root_ && !film_of_viewer_) return 1.0f;
    if (x.weight <= 0.0f || !x.known) return 1.0f;
    return static_cast<float>(std::exp2(static_cast<double>(x.weight) * x.ev));
}

void GLWorldView::composite(int fb_w, int fb_h) {
    // A look that finishes its picture (deband, smear) has it composited
    // aside first; one that does not, straight to the output, as ever.
    Finish fin = finish_of();
    // (A finish that does not build - prepare() says so - is left off.)
    if (fin.on() && !finish_program()) fin = Finish{};
    if (fin.on()) {
        if (!post_frame_.valid() || post_frame_.width() != fb_w || post_frame_.height() != fb_h)
            post_frame_.create(fb_w, fb_h, gl::GL_RGBA16F, 0, false);
        post_frame_.bind();
    } else if (output_) {
        output_->bind();
    } else {
        gl::glBindFramebuffer(gl::GL_FRAMEBUFFER, 0);
        gl::glViewport(0, 0, fb_w, fb_h);
    }
    gl::glClear(gl::GL_COLOR_BUFFER_BIT | gl::GL_DEPTH_BUFFER_BIT);
    // (Seen only in part: composited only there.)
    const bool part = scissor_to(own_seen_, fb_w, fb_h);
    scene_src_->bind_color(0);
    bloom_a_.bind_color(1);
    if (fog_depth_) depth_.bind_depth(2);
    const float air_density = static_cast<float>(setting(post_, passes::scene, "uFogDensity", 0.0));
    const float air_start = static_cast<float>(setting(post_, passes::scene, "uFogStart", 0.0));
    // The eye's adjustment, on whatever exposure the looks set: the room's,
    // or the attended state's over it.
    const float gain = exposure_gain();
    float exposure = 1.0f;
    if (gain != 1.0f) {
        exposure = static_cast<float>(setting(post_, passes::composite, "uExposure", 1.0));
        if (attend_) {
            const Mix& am = mix(Key{"attend:" + attend_->id().str()}, look_of(*attend_));
            for (const Mix::Part& part : am.parts)
                if (const Element* e = part.look->find(passes::composite); e && e->params.has(Key{"uExposure"}))
                    exposure = static_cast<float>(fader_.value(am, passes::composite, Key{"uExposure"}, 0.0));
        }
        exposure *= gain;
    }

    const auto draw = [&](const gl::Program& p) {
        p.use();
        apply_uniforms(p, post_, passes::composite);
        apply_attended(p, passes::composite);
        if (gain != 1.0f) p.set("uExposure", exposure);
        if (film_of_viewer_) p.set("uGrain", 0.0f);
        // (The agent's lens, asked to see in the dark or clean of the film's noise: SG_LENS bright / clean.)
        if (lens_gain_ != 1.0f && !film_of_viewer_)
            p.set("uExposure", (gain != 1.0f ? exposure : static_cast<float>(setting(post_, passes::composite, "uExposure", 1.0))) * lens_gain_);
        if (lens_clean_ && !film_of_viewer_) p.set("uGrain", 0.0f), p.set("uReadout", 0.0f), p.set("uDither", 0.0f);
        // (Nor its lens: the viewer's bows and fringes the whole picture,
        // this one in it - a lens here too would bow it twice, and reach
        // past the part of the screen it was drawn in.)
        // The glass is the eye's lens's alone (rule 7; sg/domains/Lens.hpp):
        // bowed, fringed, soft and smeared at its edges as the lens it has
        // mounted is - none with none. (Its corners darkened by its lens's
        // vignette where that says one, else by the look's grade.)
        if (film_of_viewer_ || !lens_.mounted) p.set("uBarrel", 0.0f), p.set("uFringe", 0.0f), p.set("uCornerSoft", 0.0f), p.set("uEdgeSmear", 0.0f);
        else {
            p.set("uBarrel", lens_.barrel), p.set("uFringe", lens_.fringe), p.set("uCornerSoft", lens_.corner_soft), p.set("uEdgeSmear", lens_.edge_smear);
            if (lens_.vignette > 0.0f) p.set("uVignette", lens_.vignette);
        }
        // (How fast the eye's view turns across the screen: what a rolling
        // shutter skews the picture by - none in a picture inside the eye's.)
        p.set("uTurnRate", film_of_viewer_ ? 0.0f : turn_rate_[0], film_of_viewer_ ? 0.0f : turn_rate_[1]);
        if (viewer_feed_) p.set("uRaw", 1.0f);
        if (rays_on_) {
            p.set("uRayDir", to_vec3(rays_dir_));
            p.set("uCamFwd", to_vec3(rays_fwd_));
            p.set("uTanHalf", static_cast<float>(rays_tan_));
            p.set("uRays", static_cast<float>(std::max(0.0, rays_strength_)));
            p.set("uRayColor", gl::Vec3{static_cast<float>(rays_colour_.r), static_cast<float>(rays_colour_.g), static_cast<float>(rays_colour_.b)});
        }
        p.set("uScene", 0);
        p.set("uBloom", 1);
        p.set("uDepth", 2);
        if (fog_depth_) {
            p.set("uDepthView", view_.znear, view_.zfar, std::tan(view_.fov * 0.5f), view_.aspect);
            p.set("uFogReversed", gl::reversed_depth() ? 1.0f : 0.0f);
            p.set("uAirThick", air_density, air_start);
        }
        p.set("uTime", static_cast<float>(world_time_));
        // The lamps the eye sees (a halation round each, if the look has one).
        if (p.has("uHaloCount")) {
            const int n = root_ ? 0 : static_cast<int>(halo_lamps_.size());
            p.set("uHaloCount", n);
            for (int i = 0; i < n; ++i) {
                const HaloLamp& h = halo_lamps_[static_cast<std::size_t>(i)];
                const std::string at = "uHaloAt[" + std::to_string(i) + "]", light = "uHaloLight[" + std::to_string(i) + "]";
                p.set(at.c_str(), gl::Vec3{h.u, h.v, h.z});
                p.set(light.c_str(), h.light);
            }
        }
        p.set("uTexel", 1.0f / static_cast<float>(fb_w), 1.0f / static_cast<float>(fb_h));
        p.set("uEdgesSmooth", taa_on() ? 1.0f : 0.0f);
        p.set("uFocus", focus_[0], focus_[1], focus_[2], focus_[3]);
        p.set("uFocusFall", focus_fall_);
        screen_.draw();
    };
    // A viewer's feed is the light itself, undeveloped: the eye that looks at
    // it develops it, with its grade, curve, lens, film and steps - once,
    // not once for the look it was drawn in and again for the look it is seen in.
    if (viewer_feed_) {
        draw(*program_for(standard_, passes::composite));
        if (part) gl::glDisable(gl::GL_SCISSOR_TEST);
        if (fin.on()) finish(fb_w, fb_h, fin);
        gl::glEnable(gl::GL_DEPTH_TEST);
        return;
    }
    // Looks that share a program share its draw.
    programs_in_mix_.clear();
    for (const Mix::Part& part : post_.parts) {
        const gl::Program* p = program_for(*part.look, passes::composite);
        auto it = std::find_if(programs_in_mix_.begin(), programs_in_mix_.end(),
                               [p](const auto& e) { return e.first == p; });
        if (it == programs_in_mix_.end()) {
            programs_in_mix_.emplace_back(p, part.weight);
        } else {
            it->second += part.weight;
        }
    }
    // A look that says `dissolve` (and whose program can: `uDissolve`) goes
    // over to the next pixel by pixel - each pixel of the one or the other,
    // as its own lot falls (its share of the picture, the weight): never two
    // pictures laid over each other.
    bool dissolve = programs_in_mix_.size() > 1;
    for (const Mix::Part& part : post_.parts)
        if (fader_.value(*part.look, passes::composite, Key{"dissolve"}, 0.0) < 0.5) dissolve = false;
    for (const auto& e : programs_in_mix_)
        if (!e.first->has("uDissolve")) dissolve = false;
    if (dissolve) {
        float from = 0.0f;
        for (const auto& e : programs_in_mix_) {
            e.first->use();
            e.first->set("uDissolve", from, from + e.second);
            draw(*e.first);
            e.first->set("uDissolve", 0.0f, 1.0f);
            from += e.second;
        }
        programs_in_mix_.clear();
    }
    // A running weighted mean: the k-th program is blended over the ones
    // before it with alpha = its weight / the weight drawn so far.
    float drawn = 0.0f;
    for (const auto& e : programs_in_mix_) {
        drawn += e.second;
        if (drawn == e.second) {
            draw(*e.first);
            continue;
        }
        gl::glEnable(gl::GL_BLEND);
        gl::glBlendColor(0.0f, 0.0f, 0.0f, e.second / drawn);
        gl::glBlendFunc(gl::GL_CONSTANT_ALPHA, gl::GL_ONE_MINUS_CONSTANT_ALPHA);
        draw(*e.first);
        gl::glDisable(gl::GL_BLEND);
    }
    if (part) gl::glDisable(gl::GL_SCISSOR_TEST);
    if (fin.on()) finish(fb_w, fb_h, fin);
    gl::glEnable(gl::GL_DEPTH_TEST);
}

GLWorldView::Finish GLWorldView::finish_of() {
    Finish f;
    const Spatial3D* world = last_world_;
    // Debanding is for what nothing was drawn over: a world with a sky has
    // none of that, and pays nothing.
    if (world && world->params().num(Key{"sky"}, 0.0) <= 0.5)
        f.deband = static_cast<float>(std::clamp(setting(post_, passes::composite, "deband", 0.0), 0.0, 1.0));
    // Only the view on the screen smears: a feed's picture, or a view drawn
    // for another, is this frame's alone.
    const double smear = root_ ? 0.0 : std::clamp(setting(post_, passes::composite, "smear", 0.0), 0.0, 1.0);
    f.smear = smear > 0.0;
    if (!f.smear) {
        // Nothing kept while nothing is smeared: no picture held, and the
        // next smear starts from its own first frame.
        if (smear_hist_[0].valid()) smear_hist_[0].destroy(), smear_hist_[1].destroy();
        smear_valid_ = false;
        smear_world_ = Key{};
        smear_look_ = Key{};
        return f;
    }
    // Let go on a cut: a look cut to or from (fade 0), or a world reached by
    // anything but a seam that lets the picture through.
    const LookState* look = world ? &look_of(*world) : nullptr;
    const Key world_id = world ? world->id() : Key{};
    const Key look_id = look ? look->id() : Key{};
    const bool look_cuts = look && look->fade_seconds() <= 0.0;
    if (smear_valid_ && look_id != smear_look_ && (look_cuts || smear_look_cuts_)) smear_valid_ = false;
    if (smear_valid_ && world_id != smear_world_ && !view_carried(smear_world_, world_id)) smear_valid_ = false;
    smear_world_ = world_id;
    smear_look_ = look_id;
    smear_look_cuts_ = look_cuts;
    // `smear` stays of each thirtieth of a second, so a trail is as long at
    // any frame rate. The shell's transient interval, as look fades use: a
    // frame with none (a still, drawn on its own) is shown as it is.
    f.keep = smear_valid_ && dt_ > 0.0 ? static_cast<float>(std::pow(smear, dt_ * 30.0)) : 0.0f;
    const double blur = setting(post_, passes::composite, "smear.blur", 0.0);
    f.blur = blur > 0.0 ? static_cast<float>(blur) : 1.0f;
    return f;
}

bool GLWorldView::view_carried(Key from, Key to) const {
    if (!graph_ || from == Key{} || to == Key{}) return false;
    const auto admits_view = [&](Key state, Key doorway) {
        const State* st = graph_->find(state);
        const Element* e = st ? st->find(doorway) : nullptr;
        if (!e || !e->params.has(Key{"admits"})) return true;
        const auto* words = std::get_if<std::string>(&e->params.get(Key{"admits"}));
        if (!words) return true;
        for (std::size_t at = 0; at < words->size();) {
            const std::size_t end = std::min(words->find(' ', at), words->size());
            if (words->compare(at, end - at, "view") == 0) return true;
            at = end + 1;
        }
        return false;
    };
    for (const Seam& s : graph_->seams()) {
        if (!((s.a == from && s.b == to) || (s.a == to && s.b == from))) continue;
        for (std::size_t i = 0; i < s.boundary_a.size() && i < s.boundary_b.size(); ++i)
            if (admits_view(s.a, s.boundary_a[i]) && admits_view(s.b, s.boundary_b[i])) return true;
    }
    return false;
}

const gl::Program* GLWorldView::finish_program(std::string* error) {
    if (!finish_tried_) {
        finish_tried_ = true;
        try {
            finish_prog_ = std::make_unique<gl::Program>(gl::post_vs(), gl::finish_fs(), "finish");
            present_prog_ = std::make_unique<gl::Program>(gl::post_vs(), gl::present_fs(), "present");
        } catch (const std::exception& e) {
            finish_error_ = e.what();
            finish_prog_.reset();
            present_prog_.reset();
        }
    }
    if (error) *error = finish_error_;
    return finish_prog_ && present_prog_ ? finish_prog_.get() : nullptr;
}

void GLWorldView::finish(int fb_w, int fb_h, const Finish& f) {
    const auto to_output = [&] {
        if (output_) {
            output_->bind();
        } else {
            gl::glBindFramebuffer(gl::GL_FRAMEBUFFER, 0);
            gl::glViewport(0, 0, fb_w, fb_h);
        }
        gl::glClear(gl::GL_COLOR_BUFFER_BIT | gl::GL_DEPTH_BUFFER_BIT);
    };
    gl::glDisable(gl::GL_DEPTH_TEST);
    gl::glDisable(gl::GL_BLEND);
    const gl::Program* p = finish_program();  // (built: composite asked)
    // Where nothing was drawn is read from the view's depth: resolved already
    // if the occlusion or the air's glow read it this frame, else now.
    if (f.deband > 0.0f && !fog_depth_ && indirect(post_).ao <= 0.0)
        scene_ms().blit_depth_to(depth_);
    if (f.smear)
        for (gl::RenderTarget& h : smear_hist_)
            if (!h.valid() || h.width() != fb_w || h.height() != fb_h) {
                h.create(fb_w, fb_h, gl::GL_RGBA16F, 0, false);
                smear_valid_ = false;
            }
    const bool keep = f.smear && smear_valid_ && f.keep > 0.0f;
    // Smearing, the picture is drawn into the history first (it is the last
    // frame shown, next frame) and then put on the output as it is.
    if (f.smear) smear_hist_[1 - smear_front_].bind();
    else to_output();
    // The textures are put back as the composite left them (its picture,
    // its bloom, the depth if it read it, that unit last): what comes after
    // finds the units as it always did, finished or not.
    const auto as_composite_left = [&] {
        scene_src_->bind_color(0);
        bloom_a_.bind_color(1);
        if (fog_depth_) {
            depth_.bind_depth(2);
        } else if (f.smear) {
            // (Nor is the history left on a unit: it is drawn into next frame.)
            gl::glActiveTexture(gl::GL_TEXTURE0 + 2u);
            gl::glBindTexture(gl::GL_TEXTURE_2D, 0);
            gl::glActiveTexture(gl::GL_TEXTURE0 + 1u);
        }
    };
    p->use();
    p->set("uFrame", 0);
    p->set("uDepth", 1);
    // (Not smearing, the history is never read: it shares the frame's unit.)
    p->set("uHistory", f.smear ? 2 : 0);
    post_frame_.bind_color(0);
    depth_.bind_depth(1);
    if (f.smear) smear_hist_[smear_front_].bind_color(2);
    p->set("uTexel", 1.0f / static_cast<float>(fb_w), 1.0f / static_cast<float>(fb_h));
    p->set("uDeband", f.deband);
    p->set("uDebandReversed", gl::reversed_depth() ? 1.0f : 0.0f);
    p->set("uSmearKeep", keep ? f.keep : 0.0f);
    p->set("uSmearBlur", f.blur);
    screen_.draw();
    if (f.smear) {
        smear_front_ = 1 - smear_front_;
        smear_valid_ = true;
        to_output();
        present_prog_->use();
        present_prog_->set("uFrame", 0);
        smear_hist_[smear_front_].bind_color(0);
        screen_.draw();
    }
    as_composite_left();
}

std::vector<float> GLWorldView::occlusion(int& w, int& h) const {
    // (The last frame's, smoothed: what was laid on the light from all round.)
    w = ao_b_.width(), h = ao_b_.height();
    std::vector<float> px(static_cast<std::size_t>(w) * h);
    if (w <= 0 || h <= 0) return px;
    ao_b_.bind();
    gl::glReadPixels(0, 0, w, h, gl::GL_RED, gl::GL_FLOAT, px.data());
    gl::glBindFramebuffer(gl::GL_FRAMEBUFFER, 0);
    return px;
}

}  // namespace sg::render
