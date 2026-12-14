// Stategine - GL resources: programs, meshes, textures, render targets.
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <string>
#include <unordered_map>
#include <memory>
#include <vector>

#include "sg/gl/GL.hpp"
#include "sg/gl/Math.hpp"
#include "sg/render/Geometry.hpp"
#include "sg/render/Pack.hpp"

namespace sg::gl {

GLuint compile(GLenum type, const char* src, const char* tag);

// The unit a vertex stage reads a skin's joints from (`uJoints`, a buffer:
// Mesh::pose) - given every program that has it as it is made, so it is
// never read from unit 0 beside a picture.
constexpr int kJointsUnit = 8;

class Program {
public:
    Program() = default;
    Program(const char* vs, const char* fs, const char* tag = "program");

    // Compile and link a batch of programs concurrently (using KHR_parallel_shader_compile
    // on WebGL and multi-threaded driver compilers on desktop) before querying status.
    struct Spec {
        const char* vs = nullptr;
        const char* fs = nullptr;
        const char* tag = "program";
    };
    struct Built {
        std::unique_ptr<Program> program;
        std::string error;
    };
    static std::vector<Built> build_batch(const std::vector<Spec>& specs);

    void use() const { glUseProgram(id_); }

    // Locations are asked of the driver once per name and remembered: a frame
    // sets a few hundred uniforms, and the driver lookup is the slow part.
    // Names are nearly always string literals: found first by where their
    // characters are (checked against the name, so a reused buffer cannot be
    // taken for another), and only then by the characters themselves.
    GLint uniform(const char* name) const;

    // Whether the linked program has this uniform. One that is declared but
    // unused has been optimised away, and does not count.
    bool has(const char* name) const { return uniform(name) >= 0; }

    void set(const char* n, const Mat4& m) const { put(uniform(n), 16, m.m); }
    void set(const char* n, const Vec3& v) const { const float f[3]{v.x, v.y, v.z}; put(uniform(n), 3, f); }
    void set(const char* n, float f) const { put(uniform(n), 1, &f); }
    void set(const char* n, float a, float b) const { const float f[2]{a, b}; put(uniform(n), 2, f); }
    void set(const char* n, float a, float b, float c, float d) const { const float f[4]{a, b, c, d}; put(uniform(n), 4, f); }
    void set(const char* n, int i) const;
    // A value at a location (1, 2, 3, 4 floats, or a 4x4 matrix): sent to
    // the driver only if the program does not hold it already - the many
    // views of one world set the same lights and look again and again.
    void put(GLint at, int n, const float* v) const;

    GLuint id() const { return id_; }

private:
    GLuint id_ = 0;
    mutable std::unordered_map<std::string, GLint> locations_;
    mutable std::unordered_map<const char*, std::pair<const char*, GLint>> by_address_;
    // The names met most recently, each in a slot by its address: one look
    // and one comparison of the characters, before either map.
    struct Recent {
        const char* at = nullptr;
        const char* name = nullptr;
        GLint location = -1;
    };
    mutable std::array<Recent, 512> recent_{};
    // What each location holds (as floats; an int as its bits), by location.
    mutable std::vector<std::array<float, 16>> held_;
    mutable std::vector<signed char> held_n_;
};

// An RGBA texture the CPU refills - how a 2D state's raster becomes a surface
// inside the 3D world. Uploads only when the content actually changed.
// What the card holds of what this layer made, by kind, in bytes: as made,
// less what was let go (pictures and shapes are never let go; targets and
// layered pictures are). For finding what fills a card - not a law; the
// driver's own memory and what it keeps beside each is not here.
struct CardHeld {
    long long textures = 0, packed = 0, meshes = 0, targets = 0, layers = 0, pictures = 0, cubes = 0;
};
CardHeld card_held();
// (SG_SAY_TEXTURES: each plain picture made said as it is made - its size and
// what it is for, as whoever makes it says in `Texture::making`.)

class Texture {
public:
    // With mipmaps, a detailed texture seen small or at a grazing angle - print
    // on a sheet across the room - averages out instead of shimmering.
    // `pixel`: pixel art - each texel a hard square, nearest, repeating.
    void create(int w, int h, bool mipmaps = false, bool srgb = false, bool pixel = false);
    inline static const char* making = "a picture";  // what the next made is for (SG_SAY_TEXTURES)

    // Its picture given again (w x h RGBA). One with mipmaps goes through a
    // buffer of its own (GL_PIXEL_UNPACK_BUFFER, taken anew each time), so
    // the card copies it and makes its levels without the processor waiting
    // on either: a screen's picture painted again, half the time it took.
    void upload(const std::vector<unsigned char>& rgba);

    // Made from a picture packed for the card (sg/render/Pack.hpp): BC7
    // blocks, every level of its mipmaps as packed, filtered as `create`'s
    // with mipmaps. Read as any texture; changed only by being made again.
    // `streamed`: only its levels of 256 pixels or less sent now, sampled from
    // the finest of them; each finer one sent as it is drawn with (`bind`),
    // while the frame may still send that many bytes (`stream_budget`, set
    // each frame by whoever draws) - so a picture first seen far off costs
    // what it shows, and gains its detail over the next frames it is seen.
    // `most`: no level finer than that many pixels each way is ever sent
    // (Quality::texture_most; 0: all).
    void create_packed(const render::Packed& p, bool streamed = false, int most = 0);
    // The finest level sent yet (0: all of it), and what a frame may send.
    int finest() const { return sent_from_; }
    int finest_held() const { return finest_; }  // the finest it will ever hold (texture_most)
    inline static std::size_t stream_budget = 0;
    // Whether this card takes packed pictures (BPTC). Asked of the current
    // context, once.
    static bool packs();

    void bind(int unit = 0) const;
    // Its picture laid again past its edges (a uv beyond 0..1 wraps round),
    // as a model's own uv may ask; made, it stops at them.
    void repeat();

    int width() const { return w_; }
    int height() const { return h_; }
    bool valid() const { return id_ != 0; }
    bool packed() const { return packed_; }
    GLuint id() const { return id_; }

private:
    GLuint id_ = 0;
    int w_ = 0;
    int h_ = 0;
    bool mipmaps_ = false;
    bool packed_ = false;
    GLuint unpack_ = 0;  // the buffer its picture is given through (mipmapped)
    // Its finer levels still to send (streamed), and the finest sent.
    mutable std::shared_ptr<const render::Packed> pending_;
    mutable int sent_from_ = 0;
    int finest_ = 0;
    mutable long long held_ = 0;
    void send_finer() const;
};

// Interleaved position(3), normal(3), uv(2).
class Mesh {
public:
    void create(const std::vector<float>& verts);

    // New vertices for a mesh that changes - ground rebuilt around a walker.
    void update(const std::vector<float>& verts);

    // inline: every mesh drawn, every pass, every frame is this.
    void draw() const {
        glBindVertexArray(vao_);
        if (joints_tex_) {
            glActiveTexture(GL_TEXTURE0 + kJointsUnit);
            glBindTexture(GL_JOINTS_TEXTURE, joints_tex_);
            glActiveTexture(GL_TEXTURE0);
        }
        glDrawArrays(GL_TRIANGLES, 0, count_);
    }

    // A skin's corners as they were bound (Spatial3D::kSkinFloats each: a
    // model's 8, then the four joints that move it at attribute 11 and how
    // much each does at 12) - or bound again - posed by the vertex stage
    // from where its joints are now (`pose`: Spatial3D::kJointFloats each,
    // then one for a corner no joint moves, then how normals are sized
    // back), read at kJointsUnit as it is drawn. `posed`: which making of
    // its joints it holds, kept by whoever poses it.
    void create_bound(const std::vector<float>& verts);
    // Things merged into one mesh (GLWorldView's proxies): each corner a
    // model's 8 floats, then its thing's instance record (kInstanceFloats:
    // its matrix and its make, at attributes 3-9, as draw_instanced gives
    // them) - drawn with the scene's instanced path, every thing as it would
    // be, in one call.
    void create_merged(const std::vector<float>& verts);
    // Its corners drawn by the draws the card wrote for itself into
    // `commands` (`count` of them, each four numbers: corners, instances,
    // first corner, first instance) - culled on the card (GL 4.3).
    void draw_commands(GLuint commands, GLsizei count) const;
    void pose(const std::vector<float>& joints) const;
    // Its own joints made the ones its skin reads (the joints texture unit):
    // before each draw - two skins posed in turn left the unit with the
    // last one's, and the other drawn by them (a second mesh on a skeleton
    // - hair cards - put by the body's joints at a foot).
    void bind_joints() const;
    mutable uint64_t posed = 0;

    // Drawn `instances` times in one call, each as `buffer` says: per
    // instance kInstanceFloats floats - a model matrix (column by column, at
    // attributes 3-6), two vec4s of material (7, 8) and one whose x is its
    // depth layer (9).
    static constexpr int kInstanceFloats = 28;
    void draw_instanced(GLuint buffer, GLsizei instances) const { draw_instanced(buffer, instances, 0); }
    // The same, from the `first` instance in the buffer on: many batches
    // sent in one upload, each drawn from where its own begin.
    void draw_instanced(GLuint buffer, GLsizei instances, std::size_t first) const;

    bool valid() const { return vao_ != 0; }

    // Which way each corner's u and v run on its surface (4 floats a corner,
    // render::tangents), at attribute 10: what a normal map read through the
    // corners' own uv is laid along. Derived from the corners, so made for
    // the mesh as it is (`made` since it was last changed) by whoever has
    // them, once; a mesh changed since has none until given them again (the
    // scene then takes its ways from the screen). Without them attribute 10
    // reads as none (0, 0, 0, 1).
    // (Given ways of another count - none - it has none, and is not asked again
    // until it is changed: tangents_made says it was given them, whatever they were.)
    void set_tangents(const std::vector<float>& tangents) const;
    bool tangents_made() const { return tangents_for_ == made_; }
    // What its own shape asks of its wear (4 floats a corner, render::wear:
    // convex, concave, shut, 0), at attribute 13 - made as its ways are, once,
    // for a mesh whose thing wears what reads it. Without it attribute 13
    // reads (0, 0, 0, 1): none.
    void set_wear(const std::vector<float>& wear) const;
    bool wear_made() const { return wear_for_ == made_; }

private:
    GLuint vao_ = 0;
    GLuint vbo_ = 0;
    GLsizei count_ = 0;
    // Which making of its corners it holds (each update another), and the
    // ways' buffer and which making they were made for: derived data on the
    // card, kept beside the corners as the divisors below are.
    uint64_t made_ = 0;
    mutable GLuint tangents_ = 0;
    mutable uint64_t tangents_for_ = ~uint64_t{0};
    mutable GLuint wear_ = 0;
    mutable uint64_t wear_for_ = ~uint64_t{0};
    // The vertex array whose instance attributes step once an instance
    // (their divisors are its own state, set once, kept while it stands).
    mutable GLuint divided_ = 0;
    mutable GLuint joints_buf_ = 0, joints_tex_ = 0;  // where its joints are (a skin's)
};

using render::cube_vertices;
using render::rounded_box_vertices;
using render::grid_cube_vertices;
using render::quad_columns_vertices;
using render::cylinder_vertices;
using render::sphere_vertices;
using render::quad_vertices;

// A single oversized triangle covering the screen: no VBO, no attributes.
class FullscreenTriangle {
public:
    void create() {
        glGenVertexArrays(1, &vao_);
    }
    void draw() const {
        glBindVertexArray(vao_);
        glDrawArrays(GL_TRIANGLES, 0, 3);
    }

private:
    GLuint vao_ = 0;
};

// --- render targets -----------------------------------------------------------
// HDR colour with an optional multisampled twin, so the scene can be drawn with
// MSAA and then resolved into a texture the post chain can sample.
// A cube of six square pictures - what is seen every way from one point -
// sampled by a direction: what a polished thing there reflects.
class CubeMap {
public:
    void create(int size);
    bool valid() const { return tex_ != 0; }
    int size() const { return size_; }
    // Face `face` (+x, -x, +y, -y, +z, -z) from what `from` drew.
    void take(int face, GLuint from, int w, int h);
    void bind(int unit) const;

private:
    GLuint tex_ = 0, fbo_ = 0;
    int size_ = 0;
};

// Whether the scene's depth is reversed: near 1, far 0, in floating point
// (GL_ARB_clip_control, depth taken 0 to 1). Kept so, a float's precision is
// spent alike near and far - two surfaces a hair apart stay apart forty
// metres off and edge on, where an integer depth from a near plane of a few
// centimetres has steps of centimetres. Where the driver lacks it (or
// SG_REVERSED_Z=0 says), depth is as GL keeps it by default.
bool reversed_depth();

class RenderTarget {
public:
    // `depth_texture`: a single-sampled target keeps its depth as a texture a
    // later pass can read (bind_depth), not a renderbuffer only it can use.
    void create(int w, int h, GLenum internal_format = GL_RGBA16F, int samples = 0,
                bool with_depth = true, bool depth_texture = false);

    void bind() const {
        glBindFramebuffer(GL_FRAMEBUFFER, fbo_);
        glViewport(0, 0, w_, h_);
    }

    // Resolve a multisampled target into a plain one.
    void blit_to(const RenderTarget& dst) const;
    // Its framebuffer, for what copies out of it (CubeMap::take).
    GLuint framebuffer() const { return fbo_; }

    // Resolve depth too: a multisampled target's depth into a plain one's.
    void blit_depth_to(const RenderTarget& dst) const;
    // Laid on the window's own picture, `w` x `h`, each pixel a square.
    void blit_to_screen(int w, int h) const;

    void bind_depth(int unit) const;

    void bind_color(int unit) const;

    // Its picture made again at every smaller size, and sampled between
    // them from then on: for a picture that is shown smaller than it was
    // drawn - a feed on a screen across the room - so its fine detail does
    // not shimmer as the screen is neared or left.
    void mipmap();

    void destroy();

    // A second picture drawn into beside the first (attachment 1), as many
    // samples as it - a scene's surfaces, for rays (src/gl/trace) - drawn
    // into only while `second(true)` says; made again with the target, gone
    // with it. `second_to` copies it (resolved) into another's first.
    void add_second(GLenum internal_format);
    bool has_second() const { return second_tex_ != 0 || second_rb_ != 0; }
    void second(bool drawn) const;
    void second_to(const RenderTarget& dst) const;
    // And a third (attachment 2), the same way: how each pixel moved since
    // the last frame (the scene's motion, for an upscaler of the card's).
    void add_third(GLenum internal_format);
    bool has_third() const { return third_tex_ != 0 || third_rb_ != 0; }
    void third(bool drawn) const;
    void third_to(const RenderTarget& dst) const;
    // And a fourth (attachment 3), the same way: each pixel's diffuse colour,
    // for the light bounced onto it from what is near (the cascades).
    void add_fourth(GLenum internal_format);
    bool has_fourth() const { return fourth_tex_ != 0 || fourth_rb_ != 0; }
    void fourth(bool drawn) const;
    void fourth_to(const RenderTarget& dst) const;
    // Its pictures' GL names (0 where it has none as a texture).
    GLuint color_texture() const { return color_tex_; }
    GLuint depth_texture() const { return depth_tex_; }

    int width() const { return w_; }
    int height() const { return h_; }
    bool valid() const { return fbo_ != 0; }

private:
    GLuint fbo_ = 0, color_tex_ = 0, color_rb_ = 0, depth_rb_ = 0, depth_tex_ = 0;
    GLuint second_tex_ = 0, second_rb_ = 0, third_tex_ = 0, third_rb_ = 0, fourth_tex_ = 0, fourth_rb_ = 0;
    mutable bool second_on_ = false, third_on_ = false, fourth_on_ = false;
    void draw_buffers() const;
    void add_beside(int at, GLenum internal_format, GLuint& tex, GLuint& rb);
    int w_ = 0, h_ = 0, samples_ = 0;
    bool mipmapped_ = false;
    long long held_ = 0;  // what it holds on the card (card_held)
};

// Depth-only target sampled with hardware comparison, for shadows.
class ShadowMap {
public:
    void create(int size);

    void bind() const {
        glBindFramebuffer(GL_FRAMEBUFFER, fbo_);
        glViewport(0, 0, size_, size_);
    }

    void bind_depth(int unit) const;

    int size() const { return size_; }
    bool valid() const { return fbo_ != 0; }

private:
    GLuint fbo_ = 0;
    GLuint depth_ = 0;
    int size_ = 0;
};

// Where each of a batch of instances is, and what it is made of: one buffer,
// filled anew for each batch drawn.
class InstanceBuffer {
public:
    InstanceBuffer() = default;
    InstanceBuffer(const InstanceBuffer&) = delete;
    InstanceBuffer& operator=(const InstanceBuffer&) = delete;
    ~InstanceBuffer() {
        if (vbo_) glDeleteBuffers(1, &vbo_);
    }
    GLuint upload(const std::vector<float>& data);

private:
    GLuint vbo_ = 0;
};

// Depth maps for many lights in one texture, a layer each, so a shader reads
// any of them through one sampler, by the light's number. It grows when more
// layers are wanted and never shrinks; grown, every layer starts empty.
class ShadowArray {
public:
    ShadowArray() = default;
    ShadowArray(const ShadowArray&) = delete;
    ShadowArray& operator=(const ShadowArray&) = delete;
    // Handed on whole (from a view's set to what is spare, and to another).
    ShadowArray(ShadowArray&& o) noexcept { swap(o); }
    ShadowArray& operator=(ShadowArray&& o) noexcept {
        if (this != &o) release(), swap(o);
        return *this;
    }
    ~ShadowArray() { release(); }
    void swap(ShadowArray& o) noexcept;

    // At least `layers` maps of `size` square. True if it was made anew.
    bool ensure(int size, int layers);

    bool valid() const { return depth_ != 0; }
    long long bytes() const { return static_cast<long long>(size_) * size_ * layers_ * 4; }
    // What every shadow array there is holds on the card, in bytes.
    static long long made_bytes();

    // Draw into one layer.
    void bind_layer(int layer) const;

    void bind_depth(int unit) const;

    int size() const { return size_; }
    int layers() const { return layers_; }

private:
    void release();
    GLuint fbo_ = 0;
    GLuint depth_ = 0;
    int size_ = 0, layers_ = 0;
};

// Colour pictures stacked in one texture, a layer each, drawn into eight at
// a time (a pass writing eight outputs) and read through one sampler: the
// slices of a view's air (air_fs). Stacked as a volume (`volume`), they are
// read between two layers by the sampler itself.
class LayerArray {
public:
    static constexpr int kGroup = 8;  // layers drawn into at once

    LayerArray() = default;
    LayerArray(const LayerArray&) = delete;
    LayerArray& operator=(const LayerArray&) = delete;
    ~LayerArray() { release(); }

    // `layers` pictures `w` x `h` (half floats), a multiple of kGroup. True
    // if it was made anew. `tiles`: read past an edge, it goes on from the
    // other (a pattern that repeats), not the edge again.
    bool ensure(int w, int h, int layers, bool volume = false, bool tiles = false);

    // Draw into layers kGroup * group .. kGroup * group + kGroup - 1.
    void bind_group(int group) const;

    void bind_color(int unit) const;

    int width() const { return w_; }
    int height() const { return h_; }
    int layers() const { return layers_; }

private:
    void release();
    std::vector<GLuint> fbos_;
    GLuint tex_ = 0;
    GLenum target_ = GL_TEXTURE_2D_ARRAY;
    int w_ = 0, h_ = 0, layers_ = 0;
    bool tiles_ = false;
};

// Pictures of one size stacked and read through one sampler, each a layer:
// a land's photographed beds (their colour and height, or their normal and
// roughness), repeating, mipmapped, filtered as a worn texture is.
class PictureArray {
public:
    PictureArray() = default;
    PictureArray(const PictureArray&) = delete;
    PictureArray& operator=(const PictureArray&) = delete;
    ~PictureArray() { release(); }

    // `layers` pictures `size` x `size`, RGBA8 one after another in `rgba`;
    // `srgb`: their colour is sRGB (alpha stays linear).
    void create(int size, int layers, const std::vector<unsigned char>& rgba, bool srgb);
    void bind(int unit) const;
    bool valid() const { return tex_ != 0; }

private:
    void release();
    GLuint tex_ = 0;
};

}  // namespace sg::gl
