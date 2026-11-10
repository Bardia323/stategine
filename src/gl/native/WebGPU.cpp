// Stategine - the renderer's GL calls answered by WebGPU (Device.hpp): in a
// browser the browser's own (Emscripten's webgpu.h), on a desktop Dawn's -
// the same code, so what a browser will draw is drawn and looked at here
// first. Its programs come as WGSL made when the game was built (Glsl.hpp:
// kept_wgsl); nothing is translated where it runs.
//
// What WebGPU asks that GL does not, done here:
// - a draw is made inside a pass on its target: a pass is begun when a draw
//   needs one and ended when anything else is asked;
// - a picture's kind of reading is its layout's: each program has a layout
//   for each way its pictures have been bound (filtered, a depth read as it
//   is, compared), and its samplers are shared - sixteen a stage, however
//   many pictures - one for every picture read the same way;
// - what a vertex stage reads is laid out buffer by buffer: inputs that
//   come from one buffer with one stride share a slot (eight slots).
#include "Device.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <map>
#include <set>
#include <unordered_map>
#include <vector>

#include <webgpu/webgpu.h>

#include "sg/core/Cache.hpp"

#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>
#if defined(__EMSCRIPTEN__)
#include <emscripten.h>
#endif

namespace sg::gl::native {

struct Texture {
    TextureInfo info;
    WGPUTexture tex = nullptr;
    WGPUTextureFormat format = WGPUTextureFormat_Undefined;
    std::uint64_t id = 0;
    std::uint64_t used = 0;  // the encoder it was last read or drawn into by
    std::unordered_map<std::uint64_t, WGPUTextureView> views;
};

struct Buffer {
    std::size_t size = 0;
    Memory memory = Memory::card;
    WGPUBuffer buf = nullptr;
    std::vector<std::uint8_t> host;  // an upload or readback buffer's bytes
    std::uint64_t used = 0;
};

namespace {

WGPUStringView sv(const char* s) { return {s, s ? std::strlen(s) : 0}; }
WGPUStringView sv(const std::string& s) { return {s.data(), s.size()}; }

std::uint64_t mix(std::uint64_t h, std::uint64_t v) {
    h ^= v + 0x9E3779B97F4A7C15ull + (h << 6) + (h >> 2);
    return h * 0xff51afd7ed558ccdull;
}

WGPUTextureFormat wgpu_format(Format f) {
    switch (f) {
        case Format::rgba8: return WGPUTextureFormat_RGBA8Unorm;
        case Format::srgba8: return WGPUTextureFormat_RGBA8UnormSrgb;
        case Format::bgra8: return WGPUTextureFormat_BGRA8Unorm;
        case Format::rgba16f: return WGPUTextureFormat_RGBA16Float;
        case Format::rgba32f: return WGPUTextureFormat_RGBA32Float;
        case Format::rg16f: return WGPUTextureFormat_RG16Float;
        case Format::rg32f: return WGPUTextureFormat_RG32Float;
        case Format::r32f: return WGPUTextureFormat_R32Float;
        case Format::r32ui: return WGPUTextureFormat_R32Uint;
        case Format::rg32ui: return WGPUTextureFormat_RG32Uint;
        case Format::rgba8ui: return WGPUTextureFormat_RGBA8Uint;
        case Format::bc7: return WGPUTextureFormat_BC7RGBAUnorm;
        case Format::bc7_srgb: return WGPUTextureFormat_BC7RGBAUnormSrgb;
        // (Both depths the one a picture can be read back from.)
        case Format::d24: case Format::d32f: return WGPUTextureFormat_Depth32Float;
        default: return WGPUTextureFormat_Undefined;
    }
}

bool is_uint(Format f) { return f == Format::r32ui || f == Format::rg32ui || f == Format::rgba8ui; }
bool is_float32(Format f) { return f == Format::rgba32f || f == Format::rg32f || f == Format::r32f; }

WGPUCompareFunction compare_of(std::uint8_t op) {
    static const WGPUCompareFunction ops[8] = {WGPUCompareFunction_Never,   WGPUCompareFunction_Less,     WGPUCompareFunction_Equal,
                                               WGPUCompareFunction_LessEqual, WGPUCompareFunction_Greater, WGPUCompareFunction_NotEqual,
                                               WGPUCompareFunction_GreaterEqual, WGPUCompareFunction_Always};
    return ops[op & 7];
}

WGPUBlendFactor factor_of(Factor f) {
    switch (f) {
        case Factor::zero: return WGPUBlendFactor_Zero;
        case Factor::one: return WGPUBlendFactor_One;
        case Factor::src_alpha: return WGPUBlendFactor_SrcAlpha;
        case Factor::one_minus_src_alpha: return WGPUBlendFactor_OneMinusSrcAlpha;
        case Factor::constant_alpha: return WGPUBlendFactor_Constant;
        default: return WGPUBlendFactor_OneMinusConstant;
    }
}

// How a picture is read where a program's slot reads it.
enum Class : std::uint8_t { filtered, unfiltered, compared, whole };

// One way a program's pictures were bound: how each slot's picture is read,
// and which of the layout's samplers it is read through (a layout of its own
// each way: WebGPU's layouts say both).
struct VariantDesc {
    std::uint8_t cls[48];          // each slot's Class
    std::uint8_t group[48];        // each slot's sampler (255: the stages declare none)
    std::uint8_t group_class[48];  // each sampler's kind: 0 filtering, 1 not, 2 comparing
    std::uint8_t groups;
};

// Everything else a pipeline is made with: how it draws, into what, and how
// its vertex stage's inputs lie in their buffers. Plain bytes, so a pipeline
// is known by them - and so the desktop's twin can keep the list of those a
// game draws with, for a browser to make ready before the game asks.
struct PipeDesc {
    std::uint8_t blend, src_rgb, dst_rgb, src_a, dst_a, color_mask, depth_clamp, depth_test, depth_write, depth_op, cull, cull_front, bias, front_cw;
    std::uint8_t has_depth, slots, constants;
    std::uint8_t const_loc[16];
    std::uint8_t color_blends[8];  // whether what is drawn into there can be blended into
    float bias_factor, bias_units;
    std::uint32_t color[8];  // what is drawn into: its WGPUTextureFormat, or 0
    struct Slot {
        std::uint32_t stride;
        std::uint8_t per_instance, count;
        std::uint8_t loc[16], components[16];
        std::uint32_t offset[16];
    } slot[8];
};

struct Pipe {
    WGPURenderPipeline made = nullptr;
    WGPUFuture future = {0};
    bool pending = false;  // being made (asked for ahead: warm)
    bool tried = false;
};

struct Variant {
    WGPUBindGroupLayout pictures = nullptr, samplers = nullptr;
    WGPUPipelineLayout layout = nullptr;
    WGPUShaderModule module[2] = {nullptr, nullptr};
    int groups = 0;
    std::array<std::uint8_t, 48> group{};  // each slot's sampler
    std::unordered_map<std::uint64_t, Pipe> pipelines;
    std::uint64_t id = 0;
};

// A program's text and everything made from it, kept as long as the device:
// programs of the same text share it, and one made ready ahead (warm) is
// found by the program that asks later.
struct Shader {
    Translated t;
    std::unordered_map<std::uint64_t, Variant> variants;
    // Its two stages as modules, for each way its samplers are shared out
    // (the text says only which sampler each picture reads through): where
    // every picture has a sampler of its own, one pair for every layout.
    std::unordered_map<std::uint64_t, std::array<WGPUShaderModule, 2>> modules;
    std::set<std::string> records;  // each pipeline it has been drawn with: a VariantDesc and a PipeDesc
    bool fresh = false;             // some of them not yet kept
    std::uint64_t id = 0;
};

}  // namespace

struct Program {
    Shader* sh = nullptr;
    // Its uniforms as last sent: which making, in which submit, where.
    std::uint64_t sent_made = 0, sent_serial = 0;
    std::uint32_t sent_at = 0;
    int sent_ring = -1;
    std::uint64_t id = 0;
};

namespace {

constexpr std::uint32_t kWindow = 65536;  // the most a program's loose uniforms may take
constexpr std::size_t kRing = std::size_t{2} << 20;

class WebGPUDevice final : public Device {
public:
    ~WebGPUDevice() override;
    bool start(GLFWwindow* window, std::string& why);

    const char* name() const override { return name_.c_str(); }
    float y_flip() const override { return -1.0f; }
    int frames_in_flight() const override { return 1; }
    bool computes() const override { return false; }
    int units() const override { return few_ ? 16 : 48; }

    Buffer* create_buffer(std::size_t bytes, Memory) override;
    void destroy(Buffer*) override;
    void* map(Buffer* b) override { return b->host.data(); }
    void wrote(Buffer*, std::size_t at, std::size_t bytes) override;
    void upload(Buffer*, std::size_t at, const void* data, std::size_t bytes) override;
    void download(Buffer*, std::size_t at, void* out, std::size_t bytes) override;

    Texture* create_texture(const TextureInfo&) override;
    void destroy(Texture*) override;
    const TextureInfo& info(const Texture* t) const override { return t->info; }
    void write(Texture*, int level, int x, int y, int z, int w, int h, int d, const void* data) override;
    void read(Texture*, int level, int layer, int x, int y, int w, int h, void* out) override;
    void read_into(Texture*, int level, int layer, int x, int y, int w, int h, Buffer*, std::size_t at) override;
    void copy(Texture* from, int from_level, int from_layer, int fx, int fy, Texture* to, int to_level, int to_layer, int tx, int ty, int w,
              int h) override;

    Program* create_program(const Translated&, std::string& log) override;
    void destroy(Program*) override;

    void target(const Target& t) override {
        if (t == target_) return;
        flush_clear();
        target_ = t;
    }
    void clear(const int rect[4], std::uint8_t colors, const float color[4], bool depth, float depth_value) override;
    void draw(const Draw& d) override {
        // (Its pipeline not made yet, once the game is shown: what stands in for it, if anything.)
        if (!draw_now(d) && d.instead) draw_now(*d.instead);
    }
    bool draw_now(const Draw&);
    void dispatch(const Dispatch&) override {}

    // (Nothing is asked of the card yet: every door is taken as seen, and no time told.)
    void begin_query(int) override {}
    void end_query(int) override {}
    void stamp(int) override {}
    bool answer(int, bool, std::uint64_t& out) override {
        out = 1;
        return true;
    }
    void only_if(int) override {}

    void warm() override;
    void unlisted(const Translated& t) override {
        if (!t.key[0] && !t.key[1]) return;
        Shader& sh = shader(t);
        if (!sh.records.empty()) sh.records.clear(), sh.fresh = true;
    }
    int warming() const override { return warming_; }

    Texture* window_color() override { return window_color_; }
    Texture* window_depth() override { return window_depth_; }
    void present(bool vsync) override;
    void finish() override;

private:
    struct Ring {
        WGPUBuffer buf = nullptr;
        WGPUBindGroup blocks = nullptr;
        std::size_t used = 0;
    };
    struct Pending {  // pixels on their way back into a readback buffer
        WGPUBuffer staging = nullptr;
        Buffer* into = nullptr;
        std::size_t at = 0;
        int w = 0, h = 0, texel = 0;
        std::uint32_t row = 0;
    };

    WGPUCommandEncoder enc();
    void end_pass();
    void submit();
    void wait(WGPUFuture);
    void begin_pass();
    void flush_clear();
    void touch(Texture* t) { t->used = serial_; }
    void before_write(std::uint64_t used) {
        if (used == serial_ && (enc_ || pass_)) submit();
    }
    std::pair<int, std::uint32_t> ring(std::size_t bytes);
    WGPUTextureView sampled(Texture*, Sampled kind, int base, int levels);
    WGPUTextureView attached(const Attachment&);
    WGPUTextureFormat drawn_format(const Attachment& a) const {
        if (a.tex->info.format == Format::srgba8 && !a.encode) return WGPUTextureFormat_RGBA8Unorm;
        return a.tex->format;
    }
    Texture* empty(Sampled kind, Class c);
    WGPUSampler sampler(std::uint64_t key);
    Shader& shader(const Translated&);
    Variant& variant(Shader&, const VariantDesc&);
    void make_pipeline(Shader&, Variant&, const PipeDesc&, Pipe&, bool ahead);
    void keep_pipelines();
    WGPURenderPipeline clear_pipeline(std::uint8_t colors, bool depth);
    void staged(Texture*, int level, int layer, int x, int y, int w, int h, Pending&);
    void land(Pending&);
    bool blendable(Format f) const { return !is_uint(f) && !is_depth(f) && (!is_float32(f) || float_blend_); }

    WGPUInstance instance_ = nullptr;
    WGPUAdapter adapter_ = nullptr;
    WGPUDevice device_ = nullptr;
    WGPUQueue queue_ = nullptr;
    WGPUSurface surface_ = nullptr;
    WGPUTextureFormat surface_format_ = WGPUTextureFormat_BGRA8Unorm;
    int surface_w_ = 0, surface_h_ = 0;
    GLFWwindow* window_ = nullptr;
    std::string name_ = "WebGPU";
    bool few_ = false, float_filter_ = false, float_blend_ = false, bc_ = false, depth_clip_ = false;
    std::uint32_t max_buffers_ = 8, max_samplers_ = 16, max_pictures_ = 16;

    WGPUCommandEncoder enc_ = nullptr;
    WGPURenderPassEncoder pass_ = nullptr;
    std::uint64_t serial_ = 1;
    Target target_{}, pass_target_{};
    // A whole target's clearing asked before anything is drawn into it: its pass begins with it.
    struct {
        bool on = false;
        std::uint8_t colors = 0;
        float color[4] = {0, 0, 0, 0};
        bool depth = false;
        float depth_value = 1.0f;
    } clear_;
    // What the pass has set, so the same is not set again.
    struct {
        WGPURenderPipeline pipeline = nullptr;
        WGPUBindGroup blocks = nullptr, pictures = nullptr, samplers = nullptr;
        std::uint32_t block_at = ~0u;
        float viewport[6] = {-1, -1, -1, -1, -1, -1};
        int scissor[4] = {-1, -1, -1, -1};
        float blend[4] = {-1, -1, -1, -1};
    } set_;

    std::vector<Ring> rings_;
    WGPUBindGroupLayout blocks_layout_ = nullptr;
    std::unordered_map<std::uint64_t, WGPUSampler> samplers_;
    std::unordered_map<std::uint64_t, WGPUBindGroup> picture_groups_, sampler_groups_;
    bool groups_stale_ = false;
    std::unordered_map<std::uint64_t, WGPURenderPipeline> clears_;
    WGPUShaderModule clear_module_(std::uint8_t colors, bool depth, const Target& t);
    Texture* empties_[8][4] = {};
    std::vector<Pending> pending_;
    Texture* window_color_ = nullptr;
    Texture* window_depth_ = nullptr;
    WGPURenderPipeline show_ = nullptr;
    WGPUBindGroupLayout show_layout_ = nullptr;
    std::uint64_t ids_ = 1;
    std::map<std::pair<std::uint64_t, std::uint64_t>, std::unique_ptr<Shader>> shaders_;
    std::vector<std::unique_ptr<Shader>> unkept_;  // (of no key: never shared, never listed)
    // Whether a draw waits for a pipeline still being made once the game is
    // shown (SG_WEBGPU_WAIT: 1 it does, 0 it does not): a desktop's twin
    // does - every picture it takes is whole - a browser never.
    static constexpr int kComingUp = 4;
#if defined(__EMSCRIPTEN__)
    bool waits_ = std::getenv("SG_WEBGPU_WAIT") && std::atoi(std::getenv("SG_WEBGPU_WAIT")) != 0;
#else
    bool waits_ = !std::getenv("SG_WEBGPU_WAIT") || std::atoi(std::getenv("SG_WEBGPU_WAIT")) != 0;
#endif
    int warming_ = 0;   // pipelines asked for ahead and not yet made
    int presents_ = 0;
    int errors_ = 0;
    int warned_ = 0;
    bool say_ = std::getenv("SG_WEBGPU_SAY") != nullptr;

    static void on_error(WGPUDevice const*, WGPUErrorType, WGPUStringView message, void* self, void*) {
        auto* d = static_cast<WebGPUDevice*>(self);
        if (d->errors_++ < 24) std::fprintf(stderr, "stategine webgpu: %.*s\n", static_cast<int>(std::min<std::size_t>(message.length, 1800)), message.data);
    }
};

WebGPUDevice::~WebGPUDevice() {
    if (device_) submit(), keep_pipelines();
}

void WebGPUDevice::wait(WGPUFuture f) {
    WGPUFutureWaitInfo w{f, false};
    wgpuInstanceWaitAny(instance_, 1, &w, UINT64_MAX);
}

bool WebGPUDevice::start(GLFWwindow* window, std::string& why) {
    window_ = window;
    WGPUInstanceDescriptor id = {};
    const WGPUInstanceFeatureName wants[] = {WGPUInstanceFeatureName_TimedWaitAny};
    id.requiredFeatureCount = 1, id.requiredFeatures = wants;
    instance_ = wgpuCreateInstance(&id);
    if (!instance_) return why = "no WebGPU here", false;

    WGPURequestAdapterOptions ao = {};
    ao.powerPreference = WGPUPowerPreference_HighPerformance;
    WGPURequestAdapterCallbackInfo acb = {};
    acb.mode = WGPUCallbackMode_WaitAnyOnly;
    acb.callback = [](WGPURequestAdapterStatus, WGPUAdapter a, WGPUStringView, void* u, void*) { *static_cast<WGPUAdapter*>(u) = a; };
    acb.userdata1 = &adapter_;
    wait(wgpuInstanceRequestAdapter(instance_, &ao, acb));
    if (!adapter_) return why = "no WebGPU adapter", false;

    WGPUAdapterInfo info = {};
    wgpuAdapterGetInfo(adapter_, &info);
    const auto said = [](WGPUStringView v) { return std::string(v.data ? v.data : "", v.data ? v.length : 0); };
    name_ = said(info.device);
    if (name_.empty()) name_ = said(info.description);
    // (A browser says only whose card it is, and its family.)
    if (name_.empty()) name_ = said(info.vendor) + (info.architecture.length ? " " + said(info.architecture) : std::string());
    if (name_.empty() || name_ == " ") name_ = "WebGPU";
    wgpuAdapterInfoFreeMembers(info);

    WGPULimits limits = {};
    wgpuAdapterGetLimits(adapter_, &limits);
    std::vector<WGPUFeatureName> features;
    const auto take = [&](WGPUFeatureName f) {
        const bool has = wgpuAdapterHasFeature(adapter_, f) != 0;
        if (has) features.push_back(f);
        return has;
    };
    bc_ = take(WGPUFeatureName_TextureCompressionBC);
    float_filter_ = take(WGPUFeatureName_Float32Filterable);
    float_blend_ = take(WGPUFeatureName_Float32Blendable);
    depth_clip_ = take(WGPUFeatureName_DepthClipControl);
    take(WGPUFeatureName_ClipDistances);
    max_buffers_ = limits.maxVertexBuffers, max_samplers_ = limits.maxSamplersPerShaderStage, max_pictures_ = limits.maxSampledTexturesPerShaderStage;
    if (const char* e = std::getenv("SG_WEBGPU_PICTURES")) max_pictures_ = static_cast<std::uint32_t>(std::atoi(e));  // (to see a lesser card's way)
    few_ = max_pictures_ < 28;
    if (say_)
        std::fprintf(stderr, "webgpu: %s; a stage reads %u pictures through %u samplers, a draw %u buffers; BC7 %d, floats filtered %d blended %d\n", name_.c_str(),
                     max_pictures_, max_samplers_, max_buffers_, bc_, float_filter_, float_blend_);

    WGPUDeviceDescriptor dd = {};
    dd.requiredFeatureCount = features.size(), dd.requiredFeatures = features.data();
    dd.requiredLimits = &limits;
    dd.uncapturedErrorCallbackInfo.callback = &WebGPUDevice::on_error;
    dd.uncapturedErrorCallbackInfo.userdata1 = this;
    WGPURequestDeviceCallbackInfo dcb = {};
    dcb.mode = WGPUCallbackMode_WaitAnyOnly;
    dcb.callback = [](WGPURequestDeviceStatus, WGPUDevice d, WGPUStringView msg, void* u, void*) {
        *static_cast<WGPUDevice*>(u) = d;
        if (!d) std::fprintf(stderr, "stategine webgpu: %.*s\n", static_cast<int>(msg.length), msg.data);
    };
    dcb.userdata1 = &device_;
    wait(wgpuAdapterRequestDevice(adapter_, &dd, dcb));
    if (!device_) return why = "no WebGPU device", false;
    queue_ = wgpuDeviceGetQueue(device_);

    // Each stage's loose uniforms: one window into whichever ring holds them.
    WGPUBindGroupLayoutEntry be[2] = {};
    for (int s = 0; s < 2; ++s) {
        be[s].binding = static_cast<std::uint32_t>(kBlockBinding[s]);
        be[s].visibility = s == 0 ? WGPUShaderStage_Vertex : WGPUShaderStage_Fragment;
        be[s].buffer.type = WGPUBufferBindingType_Uniform;
        be[s].buffer.hasDynamicOffset = true;
    }
    WGPUBindGroupLayoutDescriptor bl = {};
    bl.entryCount = 2, bl.entries = be;
    blocks_layout_ = wgpuDeviceCreateBindGroupLayout(device_, &bl);

    int w = 0, h = 0;
    glfwGetFramebufferSize(window, &w, &h);
    w = std::max(w, 1), h = std::max(h, 1);
#if defined(__EMSCRIPTEN__)
    WGPUEmscriptenSurfaceSourceCanvasHTMLSelector canvas = {};
    canvas.chain.sType = WGPUSType_EmscriptenSurfaceSourceCanvasHTMLSelector;
    canvas.selector = sv("#canvas");
    WGPUSurfaceDescriptor sd = {};
    sd.nextInChain = &canvas.chain;
    surface_ = wgpuInstanceCreateSurface(instance_, &sd);
    if (!surface_) return why = "no canvas to draw on (#canvas)", false;
    WGPUSurfaceCapabilities caps = {};
    wgpuSurfaceGetCapabilities(surface_, adapter_, &caps);
    if (caps.formatCount) surface_format_ = caps.formats[0];
    wgpuSurfaceCapabilitiesFreeMembers(caps);
#endif
    TextureInfo c;
    c.format = Format::rgba8, c.w = w, c.h = h;
    window_color_ = create_texture(c);
    c.format = Format::d32f;
    window_depth_ = create_texture(c);
    return true;
}

// --- the frame's commands ----------------------------------------------------------

WGPUCommandEncoder WebGPUDevice::enc() {
    if (!enc_) enc_ = wgpuDeviceCreateCommandEncoder(device_, nullptr);
    return enc_;
}

void WebGPUDevice::end_pass() {
    if (!pass_) return;
    wgpuRenderPassEncoderEnd(pass_);
    wgpuRenderPassEncoderRelease(pass_);
    pass_ = nullptr;
}

void WebGPUDevice::submit() {
    flush_clear();
    end_pass();
    if (enc_) {
        WGPUCommandBuffer cb = wgpuCommandEncoderFinish(enc_, nullptr);
        wgpuCommandEncoderRelease(enc_);
        enc_ = nullptr;
        wgpuQueueSubmit(queue_, 1, &cb);
        wgpuCommandBufferRelease(cb);
    }
    ++serial_;
    for (Ring& r : rings_) r.used = 0;
    if (groups_stale_ || picture_groups_.size() > 4096) {
        for (auto& [k, g] : picture_groups_) wgpuBindGroupRelease(g);
        picture_groups_.clear();
        groups_stale_ = false;
    }
}

void WebGPUDevice::finish() {
    submit();
    WGPUQueueWorkDoneCallbackInfo cb = {};
    cb.mode = WGPUCallbackMode_WaitAnyOnly;
    cb.callback = [](WGPUQueueWorkDoneStatus, WGPUStringView, void*, void*) {};
    wait(wgpuQueueOnSubmittedWorkDone(queue_, cb));
}

std::pair<int, std::uint32_t> WebGPUDevice::ring(std::size_t bytes) {
    bytes = (bytes + 255) & ~std::size_t{255};
    for (std::size_t i = 0; i < rings_.size(); ++i)
        if (rings_[i].used + bytes <= kRing) {
            const auto at = static_cast<std::uint32_t>(rings_[i].used);
            rings_[i].used += bytes;
            return {static_cast<int>(i), at};
        }
    Ring r;
    WGPUBufferDescriptor bd = {};
    bd.size = kRing + kWindow;  // (a window's length past the last place one may begin)
    bd.usage = WGPUBufferUsage_Uniform | WGPUBufferUsage_Vertex | WGPUBufferUsage_CopyDst;
    r.buf = wgpuDeviceCreateBuffer(device_, &bd);
    WGPUBindGroupEntry e[2] = {};
    for (int s = 0; s < 2; ++s) e[s].binding = static_cast<std::uint32_t>(kBlockBinding[s]), e[s].buffer = r.buf, e[s].size = kWindow;
    WGPUBindGroupDescriptor gd = {};
    gd.layout = blocks_layout_, gd.entryCount = 2, gd.entries = e;
    r.blocks = wgpuDeviceCreateBindGroup(device_, &gd);
    r.used = bytes;
    rings_.push_back(r);
    return {static_cast<int>(rings_.size() - 1), 0u};
}

// --- buffers ----------------------------------------------------------------------

Buffer* WebGPUDevice::create_buffer(std::size_t bytes, Memory memory) {
    auto* b = new Buffer;
    b->size = bytes, b->memory = memory;
    if (memory != Memory::card) b->host.assign(bytes, 0);
    if (memory != Memory::readback) {
        WGPUBufferDescriptor bd = {};
        bd.size = (bytes + 3) & ~std::size_t{3};
        bd.usage = WGPUBufferUsage_Vertex | WGPUBufferUsage_CopyDst | WGPUBufferUsage_CopySrc;
        b->buf = wgpuDeviceCreateBuffer(device_, &bd);
    }
    return b;
}

void WebGPUDevice::destroy(Buffer* b) {
    if (!b) return;
    for (Pending& p : pending_)
        if (p.into == b) p.into = nullptr;
    // (Whatever was drawn from it is drawn before it goes.)
    if (b->used == serial_) submit();
    if (b->buf) wgpuBufferRelease(b->buf);
    delete b;
}

// (A frame's slice of an upload buffer written: sent now. Its place is not
// written again until the frames drawn from it are done - Front.cpp, slice.)
void WebGPUDevice::wrote(Buffer* b, std::size_t at, std::size_t bytes) {
    if (!b->buf || !bytes) return;
    const std::size_t from = at & ~std::size_t{3}, to = std::min(b->host.size(), (at + bytes + 3) & ~std::size_t{3});
    wgpuQueueWriteBuffer(queue_, b->buf, from, b->host.data() + from, to - from);
}

void WebGPUDevice::upload(Buffer* b, std::size_t at, const void* data, std::size_t bytes) {
    if (!bytes) return;
    if (b->memory != Memory::card) {
        std::memcpy(b->host.data() + at, data, bytes);
        return wrote(b, at, bytes);
    }
    before_write(b->used);
    if ((at & 3) == 0 && (bytes & 3) == 0) return wgpuQueueWriteBuffer(queue_, b->buf, at, data, bytes);
    std::vector<std::uint8_t> padded((bytes + 3) & ~std::size_t{3}, 0);
    std::memcpy(padded.data(), data, bytes);
    wgpuQueueWriteBuffer(queue_, b->buf, at, padded.data(), padded.size());
}

void WebGPUDevice::land(Pending& p) {
    struct Done {
        bool ok = false;
    } done;
    WGPUBufferMapCallbackInfo cb = {};
    cb.mode = WGPUCallbackMode_WaitAnyOnly;
    cb.callback = [](WGPUMapAsyncStatus s, WGPUStringView, void* u, void*) { static_cast<Done*>(u)->ok = s == WGPUMapAsyncStatus_Success; };
    cb.userdata1 = &done;
    const std::size_t bytes = static_cast<std::size_t>(p.row) * static_cast<std::size_t>(p.h);
    wait(wgpuBufferMapAsync(p.staging, WGPUMapMode_Read, 0, bytes, cb));
    if (done.ok && p.into) {
        const auto* from = static_cast<const std::uint8_t*>(wgpuBufferGetConstMappedRange(p.staging, 0, bytes));
        const std::size_t tight = static_cast<std::size_t>(p.w) * static_cast<std::size_t>(p.texel);
        for (int y = 0; y < p.h && from; ++y) {
            const std::size_t to = p.at + static_cast<std::size_t>(y) * tight;
            if (to + tight <= p.into->host.size()) std::memcpy(p.into->host.data() + to, from + static_cast<std::size_t>(y) * p.row, tight);
        }
    }
    if (done.ok) wgpuBufferUnmap(p.staging);
    wgpuBufferRelease(p.staging);
    p.staging = nullptr;
}

void WebGPUDevice::download(Buffer* b, std::size_t at, void* out, std::size_t bytes) {
    bool any = false;
    for (const Pending& p : pending_) any = any || p.into == b;
    if (any) {
        submit();
        for (Pending& p : pending_)
            if (p.into == b) land(p);
        pending_.erase(std::remove_if(pending_.begin(), pending_.end(), [](const Pending& p) { return !p.staging; }), pending_.end());
    }
    if (b->host.size() >= at + bytes) std::memcpy(out, b->host.data() + at, bytes);
    else std::memset(out, 0, bytes);
}

// --- pictures ----------------------------------------------------------------------

Texture* WebGPUDevice::create_texture(const TextureInfo& given) {
    auto* t = new Texture;
    t->info = given;
    t->info.samples = 1;  // (smoothed over frames here, never by samples)
    t->id = ids_++;
    t->format = wgpu_format(given.format);
    const bool packed = is_packed(given.format);
    if (packed && !bc_) std::fprintf(stderr, "stategine webgpu: this card reads no BC7 pictures\n");
    WGPUTextureDescriptor d = {};
    d.usage = WGPUTextureUsage_TextureBinding | WGPUTextureUsage_CopySrc | WGPUTextureUsage_CopyDst;
    if (!packed) d.usage |= WGPUTextureUsage_RenderAttachment;
    d.dimension = given.kind == TexKind::tex3d ? WGPUTextureDimension_3D : WGPUTextureDimension_2D;
    // (A packed picture's sides are whole blocks.)
    const auto whole = [&](int v) { return static_cast<std::uint32_t>(packed ? (std::max(v, 1) + 3) & ~3 : std::max(v, 1)); };
    d.size = {whole(given.w), whole(given.h), static_cast<std::uint32_t>(std::max(given.depth, 1))};
    d.format = t->format;
    d.mipLevelCount = static_cast<std::uint32_t>(std::max(given.levels, 1));
    d.sampleCount = 1;
    const WGPUTextureFormat plain = WGPUTextureFormat_RGBA8Unorm;
    if (given.format == Format::srgba8) d.viewFormatCount = 1, d.viewFormats = &plain;  // (drawn into as it is: Attachment::encode)
    t->tex = wgpuDeviceCreateTexture(device_, &d);
    return t;
}

void WebGPUDevice::destroy(Texture* t) {
    if (!t) return;
    if (t->used == serial_) submit();
    for (int i = 0; i < Target::kColors; ++i)
        if (target_.color[i].tex == t) target_.color[i] = {};
    if (target_.depth.tex == t) target_.depth = {};
    for (auto& [k, v] : t->views) wgpuTextureViewRelease(v);
    wgpuTextureRelease(t->tex);
    groups_stale_ = true;
    delete t;
}

WGPUTextureView WebGPUDevice::sampled(Texture* t, Sampled kind, int base, int levels) {
    const std::uint64_t key = std::uint64_t(kind) | std::uint64_t(base) << 8 | std::uint64_t(levels) << 16;
    auto it = t->views.find(key);
    if (it != t->views.end()) return it->second;
    WGPUTextureViewDescriptor d = {};
    d.format = t->format;
    d.baseMipLevel = static_cast<std::uint32_t>(base), d.mipLevelCount = static_cast<std::uint32_t>(levels);
    d.baseArrayLayer = 0, d.arrayLayerCount = 1;
    d.aspect = is_depth(t->info.format) ? WGPUTextureAspect_DepthOnly : WGPUTextureAspect_All;
    switch (kind) {
        case Sampled::tex2d_array:
            d.dimension = WGPUTextureViewDimension_2DArray;
            d.arrayLayerCount = static_cast<std::uint32_t>(std::max(t->info.depth, 1));
            break;
        case Sampled::tex3d: d.dimension = WGPUTextureViewDimension_3D; break;
        case Sampled::cube: d.dimension = WGPUTextureViewDimension_Cube, d.arrayLayerCount = 6; break;
        default: d.dimension = WGPUTextureViewDimension_2D;
    }
    WGPUTextureView v = wgpuTextureCreateView(t->tex, &d);
    t->views.emplace(key, v);
    return v;
}

WGPUTextureView WebGPUDevice::attached(const Attachment& a) {
    Texture* t = a.tex;
    const bool volume = t->info.kind == TexKind::tex3d;
    const std::uint64_t key = std::uint64_t{1} << 40 | std::uint64_t(a.level) << 8 | std::uint64_t(volume ? 0 : a.layer) << 16 | std::uint64_t(a.encode) << 39;
    auto it = t->views.find(key);
    if (it != t->views.end()) return it->second;
    WGPUTextureViewDescriptor d = {};
    d.format = drawn_format(a);
    d.dimension = volume ? WGPUTextureViewDimension_3D : WGPUTextureViewDimension_2D;
    d.baseMipLevel = static_cast<std::uint32_t>(a.level), d.mipLevelCount = 1;
    d.baseArrayLayer = volume ? 0 : static_cast<std::uint32_t>(a.layer), d.arrayLayerCount = 1;
    d.aspect = WGPUTextureAspect_All;
    WGPUTextureView v = wgpuTextureCreateView(t->tex, &d);
    t->views.emplace(key, v);
    return v;
}

void WebGPUDevice::write(Texture* t, int level, int x, int y, int z, int w, int h, int d, const void* data) {
    if (!data || w <= 0 || h <= 0 || d <= 0 || is_depth(t->info.format)) return;
    before_write(t->used);
    WGPUTexelCopyTextureInfo dst = {};
    dst.texture = t->tex, dst.mipLevel = static_cast<std::uint32_t>(level);
    dst.origin = {static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y), static_cast<std::uint32_t>(z)};
    dst.aspect = WGPUTextureAspect_All;
    WGPUTexelCopyBufferLayout lay = {};
    WGPUExtent3D size = {static_cast<std::uint32_t>(w), static_cast<std::uint32_t>(h), static_cast<std::uint32_t>(d)};
    std::size_t bytes = 0;
    if (is_packed(t->info.format)) {
        const std::uint32_t bw = static_cast<std::uint32_t>((w + 3) / 4), bh = static_cast<std::uint32_t>((h + 3) / 4);
        lay.bytesPerRow = bw * 16, lay.rowsPerImage = bh;
        size.width = bw * 4, size.height = bh * 4;
        bytes = static_cast<std::size_t>(bw) * 16 * bh * static_cast<std::size_t>(d);
    } else {
        const auto texel = static_cast<std::uint32_t>(texel_bytes(t->info.format));
        lay.bytesPerRow = static_cast<std::uint32_t>(w) * texel, lay.rowsPerImage = static_cast<std::uint32_t>(h);
        bytes = static_cast<std::size_t>(lay.bytesPerRow) * static_cast<std::size_t>(h) * static_cast<std::size_t>(d);
    }
    wgpuQueueWriteTexture(queue_, &dst, data, bytes, &lay, &size);
}

void WebGPUDevice::staged(Texture* t, int level, int layer, int x, int y, int w, int h, Pending& p) {
    flush_clear();
    end_pass();
    p.w = w, p.h = h, p.texel = texel_bytes(t->info.format);
    p.row = (static_cast<std::uint32_t>(w * p.texel) + 255u) & ~255u;
    WGPUBufferDescriptor bd = {};
    bd.size = static_cast<std::uint64_t>(p.row) * static_cast<std::uint64_t>(h);
    bd.usage = WGPUBufferUsage_MapRead | WGPUBufferUsage_CopyDst;
    p.staging = wgpuDeviceCreateBuffer(device_, &bd);
    WGPUTexelCopyTextureInfo src = {};
    src.texture = t->tex, src.mipLevel = static_cast<std::uint32_t>(level);
    src.origin = {static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y), static_cast<std::uint32_t>(layer)};
    src.aspect = is_depth(t->info.format) ? WGPUTextureAspect_DepthOnly : WGPUTextureAspect_All;
    WGPUTexelCopyBufferInfo dst = {};
    dst.buffer = p.staging, dst.layout.bytesPerRow = p.row, dst.layout.rowsPerImage = static_cast<std::uint32_t>(h);
    const WGPUExtent3D size = {static_cast<std::uint32_t>(w), static_cast<std::uint32_t>(h), 1};
    wgpuCommandEncoderCopyTextureToBuffer(enc(), &src, &dst, &size);
    touch(t);
}

void WebGPUDevice::read(Texture* t, int level, int layer, int x, int y, int w, int h, void* out) {
    if (w <= 0 || h <= 0) return;
    Buffer into;
    into.host.assign(static_cast<std::size_t>(w) * static_cast<std::size_t>(h) * static_cast<std::size_t>(texel_bytes(t->info.format)), 0);
    Pending p;
    staged(t, level, layer, x, y, w, h, p);
    p.into = &into;
    submit();
    land(p);
    std::memcpy(out, into.host.data(), into.host.size());
}

void WebGPUDevice::read_into(Texture* t, int level, int layer, int x, int y, int w, int h, Buffer* b, std::size_t at) {
    if (w <= 0 || h <= 0) return;
    Pending p;
    staged(t, level, layer, x, y, w, h, p);
    p.into = b, p.at = at;
    pending_.push_back(p);
}

void WebGPUDevice::copy(Texture* from, int from_level, int from_layer, int fx, int fy, Texture* to, int to_level, int to_layer, int tx, int ty,
                        int w, int h) {
    if (w <= 0 || h <= 0) return;
    flush_clear();
    end_pass();
    WGPUTexelCopyTextureInfo s = {}, d = {};
    s.texture = from->tex, s.mipLevel = static_cast<std::uint32_t>(from_level);
    s.origin = {static_cast<std::uint32_t>(fx), static_cast<std::uint32_t>(fy), static_cast<std::uint32_t>(from_layer)};
    d.texture = to->tex, d.mipLevel = static_cast<std::uint32_t>(to_level);
    d.origin = {static_cast<std::uint32_t>(tx), static_cast<std::uint32_t>(ty), static_cast<std::uint32_t>(to_layer)};
    const WGPUExtent3D size = {static_cast<std::uint32_t>(w), static_cast<std::uint32_t>(h), 1};
    wgpuCommandEncoderCopyTextureToTexture(enc(), &s, &d, &size);
    touch(from), touch(to);
}

Texture* WebGPUDevice::empty(Sampled kind, Class c) {
    Texture*& e = empties_[static_cast<std::size_t>(kind)][c];
    if (e) return e;
    TextureInfo info;
    info.format = c == compared || c == unfiltered ? Format::d32f : c == whole ? Format::rg32ui : Format::rgba8;
    info.kind = kind == Sampled::tex2d_array ? TexKind::tex2d_array : kind == Sampled::tex3d ? TexKind::tex3d : kind == Sampled::cube ? TexKind::cube : TexKind::tex2d;
    if (info.kind == TexKind::tex3d && info.format == Format::d32f) info.format = Format::rgba8;
    info.depth = kind == Sampled::cube ? 6 : 1;
    return e = create_texture(info);
}

WGPUSampler WebGPUDevice::sampler(std::uint64_t key) {
    auto it = samplers_.find(key);
    if (it != samplers_.end()) return it->second;
    const SamplerInfo s = SamplerInfo::from_key(key);
    WGPUSamplerDescriptor d = {};
    // (No border here: its edge held instead.)
    const auto wrap = [](SamplerInfo::Wrap w) { return w == SamplerInfo::repeat ? WGPUAddressMode_Repeat : WGPUAddressMode_ClampToEdge; };
    d.addressModeU = wrap(s.wrap[0]), d.addressModeV = wrap(s.wrap[1]), d.addressModeW = wrap(s.wrap[2]);
    d.magFilter = s.mag == SamplerInfo::linear ? WGPUFilterMode_Linear : WGPUFilterMode_Nearest;
    d.minFilter = s.min == SamplerInfo::linear ? WGPUFilterMode_Linear : WGPUFilterMode_Nearest;
    d.mipmapFilter = s.mip == SamplerInfo::mip_linear ? WGPUMipmapFilterMode_Linear : WGPUMipmapFilterMode_Nearest;
    d.lodMinClamp = 0.0f, d.lodMaxClamp = s.mip == SamplerInfo::none ? 0.0f : 32.0f;
    d.compare = s.compare ? compare_of(s.compare_op) : WGPUCompareFunction_Undefined;
    const bool all_linear = s.mag == SamplerInfo::linear && s.min == SamplerInfo::linear && s.mip == SamplerInfo::mip_linear;
    d.maxAnisotropy = all_linear ? std::max<std::uint16_t>(1, s.anisotropy) : 1;
    WGPUSampler made = wgpuDeviceCreateSampler(device_, &d);
    samplers_.emplace(key, made);
    return made;
}

// --- programs -----------------------------------------------------------------------

std::uint64_t hash_bytes(const void* data, std::size_t n) {
    std::uint64_t h = 1469598103934665603ull;
    const auto* b = static_cast<const std::uint8_t*>(data);
    std::size_t i = 0;
    for (; i + 8 <= n; i += 8) {
        std::uint64_t v;
        std::memcpy(&v, b + i, 8);
        h = mix(h, v);
    }
    std::uint64_t tail = 0;
    if (i < n) std::memcpy(&tail, b + i, n - i), h = mix(h, tail);
    return mix(h, n);
}

Shader& WebGPUDevice::shader(const Translated& t) {
    if (!t.key[0] && !t.key[1]) {
        unkept_.push_back(std::make_unique<Shader>());
        unkept_.back()->t = t, unkept_.back()->id = ids_++;
        return *unkept_.back();
    }
    auto& held = shaders_[{t.key[0], t.key[1]}];
    if (!held) held = std::make_unique<Shader>(), held->t = t, held->id = ids_++;
    return *held;
}

Program* WebGPUDevice::create_program(const Translated& t, std::string& log) {
    if (t.compute) return log = "no work on the card's own here (compute)", nullptr;
    if (t.wgsl[0].empty() || t.wgsl[1].empty()) return log = "it has no WGSL", nullptr;
    if (std::max(t.block_size[0], t.block_size[1]) > kWindow) return log = "its loose uniforms are more than 64 KB", nullptr;
    for (const SamplerSlot& s : t.samplers)
        if (s.kind == Sampled::buffer || s.kind == Sampled::tex2d_ms) return log = "it reads a buffer or a multisampled picture (" + s.name + ")", nullptr;
    auto* p = new Program;
    p->sh = &shader(t);
    p->id = ids_++;
    return p;
}

void WebGPUDevice::destroy(Program* p) {
    if (!p) return;
    submit();
    delete p;  // (what was made from its text stays: Shader)
}

Variant& WebGPUDevice::variant(Shader& sh, const VariantDesc& vd) {
    const Translated& t = sh.t;
    const std::size_t n = std::min<std::size_t>(t.samplers.size(), 48);
    const std::uint64_t vk = hash_bytes(&vd, sizeof vd);
    auto it = sh.variants.find(vk);
    if (it != sh.variants.end()) return it->second;
    Variant& v = sh.variants[vk];
    v.id = ids_++;
    const int groups = vd.groups;
    std::array<std::uint8_t, 48> group{}, group_class{}, group_stages{};
    const std::uint8_t* cls = vd.cls;
    for (std::size_t i = 0; i < 48; ++i) group[i] = vd.group[i], group_class[i] = vd.group_class[i];
    for (std::size_t i = 0; i < n; ++i)
        if (t.samplers[i].stages && group[i] != 255) group_stages[group[i]] = static_cast<std::uint8_t>(group_stages[group[i]] | t.samplers[i].stages);
    v.group = group, v.groups = groups;
    Shader* p = &sh;  // (below, as it was written for a program)

    std::vector<WGPUBindGroupLayoutEntry> pictures, samplers;
    for (std::size_t i = 0; i < n; ++i) {
        const SamplerSlot& slot = p->t.samplers[i];
        if (!slot.stages) continue;
        WGPUBindGroupLayoutEntry e = {};
        e.binding = static_cast<std::uint32_t>(i);
        e.visibility = (slot.stages & 1 ? WGPUShaderStage_Vertex : WGPUShaderStage_None) | (slot.stages & 2 ? WGPUShaderStage_Fragment : WGPUShaderStage_None);
        e.texture.sampleType = cls[i] == compared ? WGPUTextureSampleType_Depth
                               : cls[i] == whole  ? WGPUTextureSampleType_Uint
                               : cls[i] == unfiltered ? WGPUTextureSampleType_UnfilterableFloat
                                                      : WGPUTextureSampleType_Float;
        e.texture.viewDimension = slot.kind == Sampled::tex2d_array ? WGPUTextureViewDimension_2DArray
                                  : slot.kind == Sampled::tex3d     ? WGPUTextureViewDimension_3D
                                  : slot.kind == Sampled::cube      ? WGPUTextureViewDimension_Cube
                                                                    : WGPUTextureViewDimension_2D;
        pictures.push_back(e);
    }
    int per_stage[2] = {0, 0};
    for (int g = 0; g < groups; ++g) {
        WGPUBindGroupLayoutEntry e = {};
        e.binding = static_cast<std::uint32_t>(g);
        const std::uint8_t st = group_stages[static_cast<std::size_t>(g)];
        e.visibility = (st & 1 ? WGPUShaderStage_Vertex : WGPUShaderStage_None) | (st & 2 ? WGPUShaderStage_Fragment : WGPUShaderStage_None);
        per_stage[0] += st & 1, per_stage[1] += (st >> 1) & 1;
        const std::uint8_t kind = group_class[static_cast<std::size_t>(g)];
        e.sampler.type = kind == 2 ? WGPUSamplerBindingType_Comparison : kind == 0 ? WGPUSamplerBindingType_Filtering : WGPUSamplerBindingType_NonFiltering;
        samplers.push_back(e);
    }
    if (static_cast<std::uint32_t>(std::max(per_stage[0], per_stage[1])) > max_samplers_ && warned_++ < 8)
        std::fprintf(stderr, "stategine webgpu: a program reads its pictures %d ways at once: more samplers than a stage has (%u)\n",
                     std::max(per_stage[0], per_stage[1]), max_samplers_);
    WGPUBindGroupLayoutDescriptor bl = {};
    bl.entryCount = pictures.size(), bl.entries = pictures.data();
    v.pictures = wgpuDeviceCreateBindGroupLayout(device_, &bl);
    bl.entryCount = samplers.size(), bl.entries = samplers.data();
    v.samplers = wgpuDeviceCreateBindGroupLayout(device_, &bl);
    const WGPUBindGroupLayout all[3] = {blocks_layout_, v.pictures, v.samplers};
    WGPUPipelineLayoutDescriptor pl = {};
    pl.bindGroupLayoutCount = 3, pl.bindGroupLayouts = all;
    v.layout = wgpuDeviceCreatePipelineLayout(device_, &pl);

    // Its modules: made once for this way of sharing samplers out, whatever else the layout says.
    std::uint8_t shared[97];
    std::memcpy(shared, group.data(), 48);
    for (int g = 0; g < 48; ++g) shared[48 + g] = g < groups && group_class[static_cast<std::size_t>(g)] == 2;
    shared[96] = static_cast<std::uint8_t>(groups);
    const std::uint64_t mk = hash_bytes(shared, sizeof shared);
    if (auto made = sh.modules.find(mk); made != sh.modules.end()) {
        v.module[0] = made->second[0], v.module[1] = made->second[1];
        return v;
    }
    // Each stage's text with the layout's samplers declared, and each
    // picture's sampler's name (`<picture>_sampler`) made the one it reads through.
    std::unordered_map<std::string, std::string> names;
    for (std::size_t i = 0; i < n; ++i)
        if (group[i] != 255) names[p->t.samplers[i].name + kWgslSampler] = "sg_sampler_" + std::to_string(group[i]);
    for (int s = 0; s < 2; ++s) {
        const std::string& src = p->t.wgsl[s];
        std::string text;
        text.reserve(src.size() + 1024);
        // (After its directives - `diagnostic(...)`, `enable ...` - which come first.)
        std::size_t head = 0;
        for (;;) {
            const std::size_t end = src.find('\n', head);
            if (end == std::string::npos) break;
            const std::string line = src.substr(head, end - head);
            if (line.empty() || line.rfind("diagnostic", 0) == 0 || line.rfind("enable", 0) == 0 || line.rfind("requires", 0) == 0) head = end + 1;
            else break;
        }
        text.append(src, 0, head);
        for (int g = 0; g < groups; ++g)
            if (group_stages[static_cast<std::size_t>(g)] & (1u << s))
                text += "@group(" + std::to_string(kWgslSamplers) + ") @binding(" + std::to_string(g) + ") var sg_sampler_" + std::to_string(g) +
                        (group_class[static_cast<std::size_t>(g)] == 2 ? " : sampler_comparison;\n" : " : sampler;\n");
        std::size_t at = head;
        const auto word = [](char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_'; };
        while (at < src.size()) {
            if (!word(src[at])) {
                text += src[at++];
                continue;
            }
            std::size_t end = at;
            while (end < src.size() && word(src[end])) ++end;
            const std::string id = src.substr(at, end - at);
            auto found = names.find(id);
            text += found == names.end() ? id : found->second;
            at = end;
        }
        WGPUShaderSourceWGSL code = {};
        code.chain.sType = WGPUSType_ShaderSourceWGSL;
        code.code = sv(text);
        WGPUShaderModuleDescriptor md = {};
        md.nextInChain = &code.chain;
        v.module[s] = wgpuDeviceCreateShaderModule(device_, &md);
    }
    sh.modules[mk] = {v.module[0], v.module[1]};
    return v;
}

// A pipeline made from its description: now (a draw waits for it), or ahead
// (asked of the card and gone on from: made on its own threads while the
// program does something else, and found made - or waited for - when a draw
// first wants it).
void WebGPUDevice::make_pipeline(Shader& sh, Variant& v, const PipeDesc& pd, Pipe& pipe, bool ahead) {
    pipe.tried = true;
    std::array<WGPUVertexBufferLayout, 9> layouts{};
    std::array<std::array<WGPUVertexAttribute, 16>, 9> attrs{};
    static const WGPUVertexFormat floats[5] = {WGPUVertexFormat_Float32, WGPUVertexFormat_Float32, WGPUVertexFormat_Float32x2, WGPUVertexFormat_Float32x3,
                                               WGPUVertexFormat_Float32x4};
    const int used = std::min<int>(pd.slots, 8);
    for (int k = 0; k < used; ++k) {
        const PipeDesc::Slot& from = pd.slot[k];
        auto& l = layouts[static_cast<std::size_t>(k)];
        l.stepMode = from.per_instance ? WGPUVertexStepMode_Instance : WGPUVertexStepMode_Vertex;
        l.arrayStride = from.stride;
        l.attributeCount = from.count;
        l.attributes = attrs[static_cast<std::size_t>(k)].data();
        for (int a = 0; a < from.count && a < 16; ++a)
            attrs[static_cast<std::size_t>(k)][static_cast<std::size_t>(a)] = {nullptr, floats[std::clamp<int>(from.components[a], 1, 4)], from.offset[a], from.loc[a]};
    }
    if (pd.constants) {
        auto& l = layouts[static_cast<std::size_t>(used)];
        l.stepMode = WGPUVertexStepMode_Instance, l.arrayStride = 0;
        l.attributeCount = pd.constants;
        l.attributes = attrs[static_cast<std::size_t>(used)].data();
        for (int c = 0; c < pd.constants && c < 16; ++c)
            attrs[static_cast<std::size_t>(used)][static_cast<std::size_t>(c)] = {nullptr, WGPUVertexFormat_Float32x4, static_cast<std::uint64_t>(c) * 16, pd.const_loc[c]};
    }
    WGPUColorTargetState targets[Target::kColors] = {};
    WGPUBlendState blends[Target::kColors] = {};
    std::size_t count = 0;
    for (int i = 0; i < Target::kColors; ++i) {
        if (!pd.color[i]) continue;
        count = static_cast<std::size_t>(i) + 1;
        targets[i].format = static_cast<WGPUTextureFormat>(pd.color[i]);
        // (What the stage does not write is left as it is.)
        targets[i].writeMask = (sh.t.outputs & (1u << i)) ? static_cast<WGPUColorWriteMask>(pd.color_mask & 0xF) : WGPUColorWriteMask_None;
        if (pd.blend && pd.color_blends[i]) {
            blends[i].color = {WGPUBlendOperation_Add, factor_of(static_cast<Factor>(pd.src_rgb)), factor_of(static_cast<Factor>(pd.dst_rgb))};
            blends[i].alpha = {WGPUBlendOperation_Add, factor_of(static_cast<Factor>(pd.src_a)), factor_of(static_cast<Factor>(pd.dst_a))};
            targets[i].blend = &blends[i];
        }
    }
    WGPUFragmentState fs = {};
    fs.module = v.module[1], fs.entryPoint = sv("main"), fs.targetCount = count, fs.targets = targets;
    WGPUDepthStencilState ds = {};
    ds.format = WGPUTextureFormat_Depth32Float;
    ds.depthWriteEnabled = pd.depth_test && pd.depth_write ? WGPUOptionalBool_True : WGPUOptionalBool_False;
    ds.depthCompare = pd.depth_test ? compare_of(pd.depth_op) : WGPUCompareFunction_Always;
    if (pd.bias) ds.depthBias = static_cast<std::int32_t>(pd.bias_units), ds.depthBiasSlopeScale = pd.bias_factor;
    WGPURenderPipelineDescriptor d = {};
    d.layout = v.layout;
    d.vertex.module = v.module[0], d.vertex.entryPoint = sv("main");
    d.vertex.bufferCount = static_cast<std::size_t>(used + (pd.constants ? 1 : 0)), d.vertex.buffers = layouts.data();
    d.primitive.topology = WGPUPrimitiveTopology_TriangleList;
    // (Clip space's y is turned in the vertex stage - sg_Fix - so what faced the eye one way round faces it the other.)
    d.primitive.frontFace = pd.front_cw ? WGPUFrontFace_CCW : WGPUFrontFace_CW;
    d.primitive.cullMode = !pd.cull ? WGPUCullMode_None : pd.cull_front ? WGPUCullMode_Front : WGPUCullMode_Back;
    d.primitive.unclippedDepth = pd.depth_clamp && depth_clip_;
    d.depthStencil = pd.has_depth ? &ds : nullptr;
    d.multisample.count = 1, d.multisample.mask = 0xFFFFFFFFu;
    d.fragment = &fs;
    if (!ahead) {
        pipe.made = wgpuDeviceCreateRenderPipeline(device_, &d);
        return;
    }
    pipe.pending = true;
    ++warming_;
    WGPUCreateRenderPipelineAsyncCallbackInfo cb = {};
    cb.mode = WGPUCallbackMode_AllowSpontaneous;
    cb.callback = [](WGPUCreatePipelineAsyncStatus, WGPURenderPipeline made, WGPUStringView, void* to, void* self) {
        auto* p = static_cast<Pipe*>(to);
        p->made = made, p->pending = false;
        --static_cast<WebGPUDevice*>(self)->warming_;
    };
    cb.userdata1 = &pipe, cb.userdata2 = this;
    pipe.future = wgpuDeviceCreateRenderPipelineAsync(device_, &d, cb);
}

// The pipelines each program has been drawn with, kept (sg::cache,
// "pipelines", by the program's own key): what `warm` makes ready ahead.
// Each list says the kinds of card it was drawn on - one that reads many
// pictures a stage (1), few (2), or both - since a scene program's text is
// made for one or the other, and a browser warms only its own kind's.
constexpr std::uint32_t kListMagic = 0x32504950;  // "PIP2"

void WebGPUDevice::keep_pipelines() {
    const std::size_t each = sizeof(VariantDesc) + sizeof(PipeDesc);
    for (auto& [key, sh] : shaders_) {
        if (!sh->fresh) continue;
        sh->fresh = false;
        // (With what is kept already: another run's, or another kind of card's - a
        // program whose text is the same on both is one list, drawn on both.)
        std::uint32_t kinds = few_ ? 2u : 1u;
        std::set<std::string> records = sh->records;
        std::string before;
        if (cache::load("pipelines", Digest{key.first, key.second}, before) && before.size() >= 16) {
            std::uint32_t head[4];
            std::memcpy(head, before.data(), sizeof head);
            if (head[0] == kListMagic && head[1] == sizeof(VariantDesc) && head[2] == sizeof(PipeDesc)) {
                kinds |= head[3];
                if (!sh->records.empty())  // (emptied on purpose - unlisted - stays empty)
                    for (std::size_t at = sizeof head; at + each <= before.size(); at += each) records.insert(before.substr(at, each));
            }
        }
        std::string bytes;
        const std::uint32_t head[4] = {kListMagic, static_cast<std::uint32_t>(sizeof(VariantDesc)), static_cast<std::uint32_t>(sizeof(PipeDesc)), kinds};
        bytes.append(reinterpret_cast<const char*>(head), sizeof head);
        for (const std::string& r : records) bytes += r;
        cache::store("pipelines", Digest{key.first, key.second}, bytes);
    }
}

void WebGPUDevice::warm() {
    namespace fs = std::filesystem;
    const std::string folder = cache::folder();
    if (folder.empty() || std::getenv("SG_NO_WARM")) return;
    std::error_code ec;
    int lists = 0;
    const auto began = std::chrono::steady_clock::now();
    for (const auto& entry : fs::directory_iterator(fs::path(folder) / "pipelines", ec)) {
        const std::string name = entry.path().stem().string();
        if (name.size() != 32) continue;
        Digest key;
        try {
            key.hi = std::stoull(name.substr(0, 16), nullptr, 16), key.lo = std::stoull(name.substr(16), nullptr, 16);
        } catch (...) {
            continue;
        }
        std::string list, kept;
        if (!cache::load("pipelines", key, list) || list.size() < 16) continue;
        std::uint32_t head[4];
        std::memcpy(head, list.data(), sizeof head);
        const std::size_t each = sizeof(VariantDesc) + sizeof(PipeDesc);
        if (head[0] != kListMagic || head[1] != sizeof(VariantDesc) || head[2] != sizeof(PipeDesc) || !(head[3] & (few_ ? 2u : 1u))) continue;
        Translated t;
        if (!cache::load("wgsl", key, kept) || !unpack(kept, t)) continue;
        t.key[0] = key.hi, t.key[1] = key.lo;
        Shader& sh = shader(t);
        ++lists;
        for (std::size_t at = sizeof head; at + each <= list.size(); at += each) {
            sh.records.insert(list.substr(at, each));
            VariantDesc vd;
            PipeDesc pd;
            std::memcpy(&vd, list.data() + at, sizeof vd);
            std::memcpy(&pd, list.data() + at + sizeof vd, sizeof pd);
            Variant& v = variant(sh, vd);
            Pipe& pipe = v.pipelines[hash_bytes(&pd, sizeof pd)];
            if (!pipe.tried) make_pipeline(sh, v, pd, pipe, true);
        }
    }
    if (say_)
        std::fprintf(stderr, "webgpu: %d pipelines of %d programs asked for ahead (%.0f ms to ask)\n", warming_, lists,
                     std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began).count());
}

// --- drawing ------------------------------------------------------------------------

void WebGPUDevice::begin_pass() {
    if (pass_ && pass_target_ == target_) return;
    end_pass();
    WGPURenderPassColorAttachment colors[Target::kColors] = {};
    std::size_t n = 0;
    const bool clearing = clear_.on;
    for (int i = 0; i < Target::kColors; ++i) {
        colors[i].depthSlice = WGPU_DEPTH_SLICE_UNDEFINED;
        colors[i].loadOp = WGPULoadOp_Load, colors[i].storeOp = WGPUStoreOp_Store;
        const Attachment& a = target_.color[i];
        if (!a.tex) continue;
        n = static_cast<std::size_t>(i) + 1;
        colors[i].view = attached(a);
        if (a.tex->info.kind == TexKind::tex3d) colors[i].depthSlice = static_cast<std::uint32_t>(a.layer);
        if (clearing && ((clear_.colors >> i) & 1u)) {
            colors[i].loadOp = WGPULoadOp_Clear;
            colors[i].clearValue = {clear_.color[0], clear_.color[1], clear_.color[2], clear_.color[3]};
        }
        touch(a.tex);
    }
    WGPURenderPassDepthStencilAttachment depth = {};
    if (target_.depth.tex) {
        depth.view = attached(target_.depth);
        depth.depthLoadOp = clearing && clear_.depth ? WGPULoadOp_Clear : WGPULoadOp_Load;
        depth.depthStoreOp = WGPUStoreOp_Store;
        depth.depthClearValue = clear_.depth_value;
        touch(target_.depth.tex);
    }
    clear_.on = false;
    WGPURenderPassDescriptor rp = {};
    rp.colorAttachmentCount = n, rp.colorAttachments = colors;
    rp.depthStencilAttachment = target_.depth.tex ? &depth : nullptr;
    pass_ = wgpuCommandEncoderBeginRenderPass(enc(), &rp);
    pass_target_ = target_;
    set_ = {};
}

// (A clearing no draw followed: done by a pass of its own.)
void WebGPUDevice::flush_clear() {
    if (!clear_.on) return;
    bool any = target_.depth.tex != nullptr;
    for (int i = 0; i < Target::kColors; ++i) any = any || target_.color[i].tex;
    if (!any) {
        clear_.on = false;
        return;
    }
    end_pass();
    begin_pass();
}

WGPUShaderModule WebGPUDevice::clear_module_(std::uint8_t colors, bool depth, const Target& t) {
    std::string src = "struct U { color : vec4<f32>, depth : vec4<f32> }\n@group(0) @binding(1) var<uniform> u : U;\n"
                      "@vertex fn vs(@builtin(vertex_index) i : u32) -> @builtin(position) vec4<f32> {\n"
                      "  return vec4<f32>(f32((i << 1u) & 2u) * 2.0 - 1.0, f32(i & 2u) * 2.0 - 1.0, 0.0, 1.0);\n}\nstruct O {\n";
    std::string body;
    for (int i = 0; i < Target::kColors; ++i) {
        if (!((colors >> i) & 1u) || !t.color[i].tex) continue;
        const bool whole_numbers = is_uint(t.color[i].tex->info.format);
        src += "  @location(" + std::to_string(i) + ") c" + std::to_string(i) + (whole_numbers ? " : vec4<u32>,\n" : " : vec4<f32>,\n");
        body += "  o.c" + std::to_string(i) + (whole_numbers ? " = vec4<u32>(u.color);\n" : " = u.color;\n");
    }
    if (depth) src += "  @builtin(frag_depth) d : f32,\n", body += "  o.d = u.depth.x;\n";
    src += "}\n@fragment fn fs() -> O {\n  var o : O;\n" + body + "  return o;\n}\n";
    WGPUShaderSourceWGSL code = {};
    code.chain.sType = WGPUSType_ShaderSourceWGSL;
    code.code = sv(src);
    WGPUShaderModuleDescriptor md = {};
    md.nextInChain = &code.chain;
    return wgpuDeviceCreateShaderModule(device_, &md);
}

// A part of the target cleared: a draw over it that writes what the clearing says.
WGPURenderPipeline WebGPUDevice::clear_pipeline(std::uint8_t colors, bool depth) {
    std::uint64_t key = mix(colors, depth);
    for (int i = 0; i < Target::kColors; ++i) key = mix(key, target_.color[i].tex ? std::uint64_t(drawn_format(target_.color[i])) + 1 : 0);
    key = mix(key, target_.depth.tex ? 1 : 0);
    auto it = clears_.find(key);
    if (it != clears_.end()) return it->second;
    WGPUShaderModule m = clear_module_(colors, depth, target_);
    WGPUColorTargetState targets[Target::kColors] = {};
    std::size_t n = 0;
    for (int i = 0; i < Target::kColors; ++i) {
        if (!target_.color[i].tex) continue;
        n = static_cast<std::size_t>(i) + 1;
        targets[i].format = drawn_format(target_.color[i]);
        targets[i].writeMask = ((colors >> i) & 1u) ? WGPUColorWriteMask_All : WGPUColorWriteMask_None;
    }
    WGPUFragmentState fs = {};
    fs.module = m, fs.entryPoint = sv("fs"), fs.targetCount = n, fs.targets = targets;
    WGPUDepthStencilState ds = {};
    ds.format = WGPUTextureFormat_Depth32Float;
    ds.depthWriteEnabled = depth ? WGPUOptionalBool_True : WGPUOptionalBool_False;
    ds.depthCompare = WGPUCompareFunction_Always;
    const WGPUBindGroupLayout only[1] = {blocks_layout_};
    WGPUPipelineLayoutDescriptor pl = {};
    pl.bindGroupLayoutCount = 1, pl.bindGroupLayouts = only;
    WGPUPipelineLayout layout = wgpuDeviceCreatePipelineLayout(device_, &pl);
    WGPURenderPipelineDescriptor d = {};
    d.layout = layout;
    d.vertex.module = m, d.vertex.entryPoint = sv("vs");
    d.primitive.topology = WGPUPrimitiveTopology_TriangleList;
    d.depthStencil = target_.depth.tex ? &ds : nullptr;
    d.multisample.count = 1, d.multisample.mask = 0xFFFFFFFFu;
    d.fragment = &fs;
    WGPURenderPipeline made = wgpuDeviceCreateRenderPipeline(device_, &d);
    wgpuPipelineLayoutRelease(layout);
    wgpuShaderModuleRelease(m);
    clears_.emplace(key, made);
    return made;
}

void WebGPUDevice::clear(const int rect[4], std::uint8_t colors, const float color[4], bool depth, float depth_value) {
    const int x0 = std::clamp(rect[0], 0, target_.w), y0 = std::clamp(rect[1], 0, target_.h);
    const int x1 = std::clamp(rect[0] + rect[2], 0, target_.w), y1 = std::clamp(rect[1] + rect[3], 0, target_.h);
    if (x1 <= x0 || y1 <= y0) return;
    std::uint8_t there = 0;
    for (int i = 0; i < Target::kColors; ++i)
        if (((colors >> i) & 1u) && target_.color[i].tex) there = static_cast<std::uint8_t>(there | (1u << i));
    depth = depth && target_.depth.tex;
    if (!there && !depth) return;
    const bool all = x0 == 0 && y0 == 0 && x1 == target_.w && y1 == target_.h;
    const bool open = pass_ && pass_target_ == target_;
    if (all && !open) {
        if (clear_.on && (std::memcmp(clear_.color, color, sizeof clear_.color) != 0 && (clear_.colors & there))) flush_clear();
        clear_.on = true;
        clear_.colors = static_cast<std::uint8_t>(clear_.colors | there);
        if (there) std::copy(color, color + 4, clear_.color);
        if (depth) clear_.depth = true, clear_.depth_value = depth_value;
        return;
    }
    begin_pass();
    WGPURenderPipeline pipe = clear_pipeline(there, depth);
    const auto [r, at] = ring(256);
    float u[8] = {color[0], color[1], color[2], color[3], depth_value, 0, 0, 0};
    wgpuQueueWriteBuffer(queue_, rings_[static_cast<std::size_t>(r)].buf, at, u, sizeof u);
    wgpuRenderPassEncoderSetPipeline(pass_, pipe);
    const std::uint32_t offsets[2] = {at, at};
    wgpuRenderPassEncoderSetBindGroup(pass_, 0, rings_[static_cast<std::size_t>(r)].blocks, 2, offsets);
    wgpuRenderPassEncoderSetViewport(pass_, 0, 0, static_cast<float>(target_.w), static_cast<float>(target_.h), 0, 1);
    wgpuRenderPassEncoderSetScissorRect(pass_, static_cast<std::uint32_t>(x0), static_cast<std::uint32_t>(y0), static_cast<std::uint32_t>(x1 - x0),
                                        static_cast<std::uint32_t>(y1 - y0));
    wgpuRenderPassEncoderDraw(pass_, 3, 1, 0, 0);
    set_ = {};
}

// False: not drawn - its pipeline is still being made.
bool WebGPUDevice::draw_now(const Draw& d) {
    Program* p = d.program;
    if (!p || d.indirect) return true;
    Shader& sh = *p->sh;
    bool any = target_.depth.tex != nullptr;
    for (int i = 0; i < Target::kColors; ++i) any = any || target_.color[i].tex;
    if (!any || d.viewport[2] <= 0 || d.viewport[3] <= 0) return true;
    const int sx0 = std::clamp(d.scissor[0], 0, target_.w), sy0 = std::clamp(d.scissor[1], 0, target_.h);
    const int sx1 = std::clamp(d.scissor[0] + d.scissor[2], 0, target_.w), sy1 = std::clamp(d.scissor[1] + d.scissor[3], 0, target_.h);
    if (sx1 <= sx0 || sy1 <= sy0) return true;

    // What it reads: each slot's picture, how it is read, through which sampler.
    const std::size_t n = std::min<std::size_t>(sh.t.samplers.size(), 48);
    std::array<std::uint8_t, 48> cls{};
    std::array<std::uint64_t, 48> keys{};
    std::array<WGPUTextureView, 48> views{};
    std::array<Texture*, 48> read{};
    std::uint64_t seen = p->id;
    for (std::size_t i = 0; i < n; ++i) {
        const SamplerSlot& slot = sh.t.samplers[i];
        if (!slot.stages) continue;
        const Bound& b = d.bound[i];
        Texture* t = b.tex;
        if (t && slot.kind == Sampled::tex3d && t->info.kind != TexKind::tex3d) t = nullptr;
        if (t && slot.kind == Sampled::cube && t->info.kind != TexKind::cube) t = nullptr;
        if (t && (slot.kind == Sampled::tex2d_array || slot.kind == Sampled::tex2d || slot.kind == Sampled::utex2d) &&
            (t->info.kind == TexKind::tex3d || t->info.kind == TexKind::cube))
            t = nullptr;
        if (t && slot.kind == Sampled::tex2d && t->info.kind == TexKind::tex2d_array && false) t = nullptr;
        const bool numbers = slot.kind == Sampled::utex2d;
        if (t && numbers != is_uint(t->info.format)) t = nullptr;
        if (t && slot.shadow && !is_depth(t->info.format)) t = nullptr;
        int base = 0, top = 0;
        if (t) {
            const int levels = t->info.levels;
            base = std::clamp(b.base_level, 0, levels - 1), top = std::clamp(b.max_level, base, levels - 1);
            // (Never a picture read where it is drawn into.)
            const auto drawn = [&](const Attachment& a) { return a.tex == t && a.level >= base && a.level <= top; };
            bool into = drawn(target_.depth);
            for (int k = 0; k < Target::kColors; ++k) into = into || drawn(target_.color[k]);
            if (into) {
                // (A program names every picture it might read; one it does not read in this
                // draw - a mirror's own picture, while the mirror is drawn - is left empty. SG_WEBGPU_SAY says each.)
                if (say_ && warned_++ < 8) std::fprintf(stderr, "stategine webgpu: %s is read while it is drawn into: read as empty\n", slot.name.c_str());
                t = nullptr;
            }
        }
        Class c = slot.shadow ? compared : numbers ? whole : filtered;
        if (t && c == filtered && (is_depth(t->info.format) || (is_float32(t->info.format) && !float_filter_))) c = unfiltered;
        if (!t) t = empty(slot.kind, c), base = top = 0;
        SamplerInfo s = b.tex ? b.sampler : SamplerInfo{};
        s.compare = slot.shadow;
        if (!slot.shadow) s.compare_op = 0;
        if (c == unfiltered || c == whole) s.min = s.mag = SamplerInfo::nearest, s.mip = s.mip == SamplerInfo::none ? SamplerInfo::none : SamplerInfo::mip_nearest, s.anisotropy = 1;
        for (auto& w : s.wrap)
            if (w == SamplerInfo::clamp_border) w = SamplerInfo::clamp_edge;
        s.border_white = false;
        cls[i] = c, keys[i] = s.key(), read[i] = t;
        const Sampled view_kind = slot.kind == Sampled::utex2d ? Sampled::tex2d : slot.kind;
        views[i] = sampled(t, view_kind, base, top - base + 1);
        seen = mix(mix(seen, t->id), std::uint64_t(base) << 8 | std::uint64_t(top) << 16 | std::uint64_t(view_kind));
    }
    // Each slot's sampler: the first already taken that reads the same way.
    VariantDesc vd;
    std::memset(&vd, 0, sizeof vd);
    std::memset(vd.group, 255, sizeof vd.group);
    {
        // (Where a stage has a sampler for every picture - sixteen - each
        // picture has its own: the program's text is then the same however
        // its pictures are read, and a card builds it once. Only a program
        // of more pictures shares them out, by how each is read.)
        std::uint32_t declared = 0;
        for (std::size_t i = 0; i < n; ++i) declared += sh.t.samplers[i].stages != 0;
        const bool own = declared <= std::min<std::uint32_t>(max_samplers_, 16);
        std::array<std::uint64_t, 48> group_key{};
        for (std::size_t i = 0; i < n; ++i) {
            if (!sh.t.samplers[i].stages) continue;
            const std::uint8_t kind = cls[i] == compared ? 2 : cls[i] == filtered ? 0 : 1;
            int g = -1;
            for (int k = 0; k < vd.groups && g < 0 && !own; ++k)
                if (group_key[static_cast<std::size_t>(k)] == keys[i] && vd.group_class[k] == kind) g = k;
            if (g < 0) g = vd.groups++, group_key[static_cast<std::size_t>(g)] = keys[i], vd.group_class[g] = kind;
            vd.cls[i] = cls[i], vd.group[i] = static_cast<std::uint8_t>(g);
        }
    }
    Variant& v = variant(sh, vd);

    // What its vertex stage reads, buffer by buffer.
    struct Slot {
        Buffer* buffer = nullptr;
        std::uint32_t base = 0, stride = 0;
        bool per_instance = false;
        int attrs[16];
        int count = 0;
    };
    std::array<Slot, 17> slots{};
    int used = 0, constants = 0;
    int constant_of[16];
    for (int loc = 0; loc < 16; ++loc) {
        if (!(sh.t.inputs & (1u << loc))) continue;
        const VertexInput& in = d.inputs[loc];
        if (!in.buffer) {
            constant_of[constants++] = loc;
            continue;
        }
        const std::uint32_t bytes = 4u * in.components;
        int at = -1;
        for (int k = 0; k < used && at < 0; ++k) {
            Slot& s = slots[static_cast<std::size_t>(k)];
            if (s.buffer != in.buffer || s.stride != in.stride || s.per_instance != in.per_instance) continue;
            const std::uint32_t lo = std::min(s.base, in.offset);
            std::uint32_t hi = in.offset + bytes;
            for (int a = 0; a < s.count; ++a) hi = std::max(hi, d.inputs[s.attrs[a]].offset + 4u * d.inputs[s.attrs[a]].components);
            if (hi - lo <= std::max(s.stride, 1u) || s.stride == 0) at = k, s.base = lo;
        }
        if (at < 0) {
            at = used++;
            slots[static_cast<std::size_t>(at)] = {in.buffer, in.offset, in.stride, in.per_instance, {}, 0};
        }
        Slot& s = slots[static_cast<std::size_t>(at)];
        s.attrs[s.count++] = loc;
    }
    const int buffers = used + (constants ? 1 : 0);
    if (static_cast<std::uint32_t>(buffers) > max_buffers_) {
        if (warned_++ < 8) std::fprintf(stderr, "stategine webgpu: a draw reads %d vertex buffers (%u at most): not drawn\n", buffers, max_buffers_);
        return true;
    }

    // Its pipeline: the program's layout, what is drawn into, how, and the inputs' layout.
    const Raster& r = d.raster;
    PipeDesc pd;
    std::memset(&pd, 0, sizeof pd);
    pd.blend = r.blend, pd.src_rgb = static_cast<std::uint8_t>(r.src_rgb), pd.dst_rgb = static_cast<std::uint8_t>(r.dst_rgb);
    pd.src_a = static_cast<std::uint8_t>(r.src_a), pd.dst_a = static_cast<std::uint8_t>(r.dst_a), pd.color_mask = r.color_mask;
    pd.depth_clamp = r.depth_clamp, pd.depth_test = r.depth_test, pd.depth_write = r.depth_write, pd.depth_op = static_cast<std::uint8_t>(r.depth_op);
    pd.cull = r.cull, pd.cull_front = r.cull_front, pd.bias = r.bias, pd.front_cw = r.front_cw;
    if (r.bias) pd.bias_factor = r.bias_factor, pd.bias_units = r.bias_units;
    for (int i = 0; i < Target::kColors; ++i)
        if (target_.color[i].tex) pd.color[i] = static_cast<std::uint32_t>(drawn_format(target_.color[i])), pd.color_blends[i] = blendable(target_.color[i].tex->info.format);
    pd.has_depth = target_.depth.tex != nullptr;
    pd.slots = static_cast<std::uint8_t>(used), pd.constants = static_cast<std::uint8_t>(constants);
    for (int k = 0; k < used; ++k) {
        const Slot& from = slots[static_cast<std::size_t>(k)];
        PipeDesc::Slot& to = pd.slot[k];
        to.stride = from.stride, to.per_instance = from.per_instance, to.count = static_cast<std::uint8_t>(from.count);
        for (int a = 0; a < from.count; ++a) {
            const VertexInput& in = d.inputs[from.attrs[a]];
            to.loc[a] = static_cast<std::uint8_t>(from.attrs[a]), to.components[a] = in.components, to.offset[a] = in.offset - from.base;
        }
    }
    for (int c = 0; c < constants; ++c) pd.const_loc[c] = static_cast<std::uint8_t>(constant_of[c]);
    Pipe& pipe = v.pipelines[hash_bytes(&pd, sizeof pd)];
    // A pipeline not made yet is waited for while the game is still coming
    // up (its first frames: nothing is shown half made) - and never after:
    // once it plays, a frame is not held for a card's compiler. What needs
    // one is left out (or stood in for: Draw::instead) until it is made, on
    // the card's own threads, a few frames or a few seconds on.
    const bool waits = waits_ || presents_ < kComingUp;
    if (pipe.pending && waits) wait(pipe.future);
    if (!pipe.tried) {
        const auto began = std::chrono::steady_clock::now();
        make_pipeline(sh, v, pd, pipe, !waits);
        sh.records.insert(std::string(reinterpret_cast<const char*>(&vd), sizeof vd) + std::string(reinterpret_cast<const char*>(&pd), sizeof pd));
        sh.fresh = true;
        // (SG_WEBGPU_SAY=1: each pipeline made only as it is first drawn with - one the list did not have.)
        if (say_)
            std::fprintf(stderr, "webgpu pipeline: program %llu (%zu + %zu bytes of WGSL) variant %llu, its %zu%s, %.0f ms\n", static_cast<unsigned long long>(p->id),
                         sh.t.wgsl[0].size(), sh.t.wgsl[1].size(), static_cast<unsigned long long>(v.id), v.pipelines.size(), v.pipelines.size() == 1 ? "st" : "th",
                         std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began).count());
    }
    if (pipe.pending) return false;
    WGPURenderPipeline pipeline = pipe.made;
    if (!pipeline) return true;  // (it does not build: said when it was tried)

    begin_pass();
    for (std::size_t i = 0; i < n; ++i)
        if (read[i]) touch(read[i]);
    if (set_.pipeline != pipeline) wgpuRenderPassEncoderSetPipeline(pass_, pipeline), set_.pipeline = pipeline;

    // Its uniforms: the same making, sent in this submit already, where it was.
    const std::uint32_t block = std::max(sh.t.block_size[0], sh.t.block_size[1]);
    if (!d.uniforms_made || p->sent_made != d.uniforms_made || p->sent_serial != serial_ || p->sent_ring < 0) {
        const auto [ri, at] = ring(std::max<std::uint32_t>(block, 16));
        if (block && d.uniforms) wgpuQueueWriteBuffer(queue_, rings_[static_cast<std::size_t>(ri)].buf, at, d.uniforms, (block + 3u) & ~3u);
        p->sent_ring = ri, p->sent_at = at, p->sent_made = d.uniforms_made, p->sent_serial = serial_;
    }
    {
        const Ring& ring_ = rings_[static_cast<std::size_t>(p->sent_ring)];
        if (set_.blocks != ring_.blocks || set_.block_at != p->sent_at) {
            const std::uint32_t offsets[2] = {p->sent_at, p->sent_at};
            wgpuRenderPassEncoderSetBindGroup(pass_, 0, ring_.blocks, 2, offsets);
            set_.blocks = ring_.blocks, set_.block_at = p->sent_at;
        }
    }
    {
        const std::uint64_t pk = mix(seen, v.id);
        WGPUBindGroup group = nullptr;
        if (auto it = picture_groups_.find(pk); it != picture_groups_.end()) {
            group = it->second;
        } else {
            std::array<WGPUBindGroupEntry, 48> e{};
            std::size_t m = 0;
            for (std::size_t i = 0; i < n; ++i)
                if (views[i]) e[m].binding = static_cast<std::uint32_t>(i), e[m].textureView = views[i], ++m;
            WGPUBindGroupDescriptor gd = {};
            gd.layout = v.pictures, gd.entryCount = m, gd.entries = e.data();
            group = wgpuDeviceCreateBindGroup(device_, &gd);
            picture_groups_.emplace(pk, group);
        }
        if (set_.pictures != group) wgpuRenderPassEncoderSetBindGroup(pass_, 1, group, 0, nullptr), set_.pictures = group;

        std::array<std::uint64_t, 48> by_group{};
        std::uint64_t sk = v.id;
        for (std::size_t i = 0; i < n; ++i)
            if (v.group[i] != 255) by_group[v.group[i]] = keys[i];
        for (int g = 0; g < v.groups; ++g) sk = mix(sk, by_group[static_cast<std::size_t>(g)]);
        WGPUBindGroup sgroup = nullptr;
        if (auto it = sampler_groups_.find(sk); it != sampler_groups_.end()) {
            sgroup = it->second;
        } else {
            std::array<WGPUBindGroupEntry, 48> e{};
            for (int g = 0; g < v.groups; ++g)
                e[static_cast<std::size_t>(g)].binding = static_cast<std::uint32_t>(g), e[static_cast<std::size_t>(g)].sampler = sampler(by_group[static_cast<std::size_t>(g)]);
            WGPUBindGroupDescriptor gd = {};
            gd.layout = v.samplers, gd.entryCount = static_cast<std::size_t>(v.groups), gd.entries = e.data();
            sgroup = wgpuDeviceCreateBindGroup(device_, &gd);
            sampler_groups_.emplace(sk, sgroup);
        }
        if (set_.samplers != sgroup) wgpuRenderPassEncoderSetBindGroup(pass_, 2, sgroup, 0, nullptr), set_.samplers = sgroup;
    }

    for (int k = 0; k < used; ++k) {
        const Slot& s = slots[static_cast<std::size_t>(k)];
        s.buffer->used = serial_;
        wgpuRenderPassEncoderSetVertexBuffer(pass_, static_cast<std::uint32_t>(k), s.buffer->buf, s.base, WGPU_WHOLE_SIZE);
    }
    if (constants) {
        float values[16][4];
        for (int c = 0; c < constants; ++c) std::memcpy(values[c], d.inputs[constant_of[c]].value, 16);
        const auto [ri, at] = ring(256);
        wgpuQueueWriteBuffer(queue_, rings_[static_cast<std::size_t>(ri)].buf, at, values, static_cast<std::size_t>(constants) * 16);
        wgpuRenderPassEncoderSetVertexBuffer(pass_, static_cast<std::uint32_t>(used), rings_[static_cast<std::size_t>(ri)].buf, at, 256);
    }

    // (A view may not lie past its target here: held to it.)
    const float vx = static_cast<float>(std::clamp(d.viewport[0], 0, target_.w)), vy = static_cast<float>(std::clamp(d.viewport[1], 0, target_.h));
    const float vw = std::min(static_cast<float>(d.viewport[0] + d.viewport[2]), static_cast<float>(target_.w)) - vx;
    const float vh = std::min(static_cast<float>(d.viewport[1] + d.viewport[3]), static_cast<float>(target_.h)) - vy;
    if (vw <= 0 || vh <= 0) return true;
    const float vp[6] = {vx, vy, vw, vh, std::clamp(d.depth_range[0], 0.0f, 1.0f), std::clamp(d.depth_range[1], 0.0f, 1.0f)};
    if (std::memcmp(vp, set_.viewport, sizeof vp) != 0) {
        wgpuRenderPassEncoderSetViewport(pass_, vp[0], vp[1], vp[2], vp[3], std::min(vp[4], vp[5]), std::max(vp[4], vp[5]));
        std::memcpy(set_.viewport, vp, sizeof vp);
    }
    const int sc[4] = {sx0, sy0, sx1 - sx0, sy1 - sy0};
    if (std::memcmp(sc, set_.scissor, sizeof sc) != 0) {
        wgpuRenderPassEncoderSetScissorRect(pass_, static_cast<std::uint32_t>(sc[0]), static_cast<std::uint32_t>(sc[1]), static_cast<std::uint32_t>(sc[2]),
                                            static_cast<std::uint32_t>(sc[3]));
        std::memcpy(set_.scissor, sc, sizeof sc);
    }
    // (Blended by the constant's own channels: GL's constant-alpha factors have it in all four.)
    float constant[4] = {d.blend_constant[0], d.blend_constant[1], d.blend_constant[2], d.blend_constant[3]};
    const auto by_alpha = [](Factor f) { return f == Factor::constant_alpha || f == Factor::one_minus_constant_alpha; };
    if (r.blend && (by_alpha(r.src_rgb) || by_alpha(r.dst_rgb) || by_alpha(r.src_a) || by_alpha(r.dst_a))) constant[0] = constant[1] = constant[2] = constant[3];
    if (std::memcmp(constant, set_.blend, sizeof constant) != 0) {
        const WGPUColor c = {constant[0], constant[1], constant[2], constant[3]};
        wgpuRenderPassEncoderSetBlendConstant(pass_, &c);
        std::memcpy(set_.blend, constant, sizeof constant);
    }
    wgpuRenderPassEncoderDraw(pass_, static_cast<std::uint32_t>(d.count), static_cast<std::uint32_t>(d.instances), static_cast<std::uint32_t>(d.first), 0);
    return true;
}

// --- shown --------------------------------------------------------------------------

void WebGPUDevice::present(bool) {
    // (The list of what was drawn with kept as it grows, not only at the end.)
    if (++presents_ % 600 == 0) keep_pipelines();
#if defined(__EMSCRIPTEN__)
    flush_clear();
    end_pass();
    int w = 0, h = 0;
    glfwGetFramebufferSize(window_, &w, &h);
    w = std::max(w, 1), h = std::max(h, 1);
    if (w != surface_w_ || h != surface_h_) {
        WGPUSurfaceConfiguration sc = {};
        sc.device = device_, sc.format = surface_format_, sc.usage = WGPUTextureUsage_RenderAttachment;
        sc.width = static_cast<std::uint32_t>(w), sc.height = static_cast<std::uint32_t>(h);
        sc.alphaMode = WGPUCompositeAlphaMode_Opaque, sc.presentMode = WGPUPresentMode_Fifo;
        wgpuSurfaceConfigure(surface_, &sc);
        surface_w_ = w, surface_h_ = h;
    }
    if (!show_) {
        // GL's first row is its lowest: turned over as it is shown.
        const char* src = "@group(0) @binding(0) var t : texture_2d<f32>;\n"
                          "@vertex fn vs(@builtin(vertex_index) i : u32) -> @builtin(position) vec4<f32> {\n"
                          "  return vec4<f32>(f32((i << 1u) & 2u) * 2.0 - 1.0, f32(i & 2u) * 2.0 - 1.0, 0.0, 1.0);\n}\n"
                          "@fragment fn fs(@builtin(position) p : vec4<f32>) -> @location(0) vec4<f32> {\n"
                          "  let size = vec2<i32>(textureDimensions(t));\n"
                          "  let c = textureLoad(t, vec2<i32>(i32(p.x), size.y - 1 - i32(p.y)), 0);\n  return vec4<f32>(c.rgb, 1.0);\n}\n";
        WGPUShaderSourceWGSL code = {};
        code.chain.sType = WGPUSType_ShaderSourceWGSL;
        code.code = sv(src);
        WGPUShaderModuleDescriptor md = {};
        md.nextInChain = &code.chain;
        WGPUShaderModule m = wgpuDeviceCreateShaderModule(device_, &md);
        WGPUBindGroupLayoutEntry e = {};
        e.binding = 0, e.visibility = WGPUShaderStage_Fragment;
        e.texture.sampleType = WGPUTextureSampleType_Float, e.texture.viewDimension = WGPUTextureViewDimension_2D;
        WGPUBindGroupLayoutDescriptor bl = {};
        bl.entryCount = 1, bl.entries = &e;
        show_layout_ = wgpuDeviceCreateBindGroupLayout(device_, &bl);
        WGPUPipelineLayoutDescriptor pl = {};
        pl.bindGroupLayoutCount = 1, pl.bindGroupLayouts = &show_layout_;
        WGPUPipelineLayout layout = wgpuDeviceCreatePipelineLayout(device_, &pl);
        WGPUColorTargetState target = {};
        target.format = surface_format_, target.writeMask = WGPUColorWriteMask_All;
        WGPUFragmentState fs = {};
        fs.module = m, fs.entryPoint = sv("fs"), fs.targetCount = 1, fs.targets = &target;
        WGPURenderPipelineDescriptor pd = {};
        pd.layout = layout;
        pd.vertex.module = m, pd.vertex.entryPoint = sv("vs");
        pd.primitive.topology = WGPUPrimitiveTopology_TriangleList;
        pd.multisample.count = 1, pd.multisample.mask = 0xFFFFFFFFu;
        pd.fragment = &fs;
        show_ = wgpuDeviceCreateRenderPipeline(device_, &pd);
    }
    WGPUSurfaceTexture st = {};
    wgpuSurfaceGetCurrentTexture(surface_, &st);
    if (st.texture) {
        WGPUTextureView to = wgpuTextureCreateView(st.texture, nullptr);
        WGPUBindGroupEntry e = {};
        e.binding = 0, e.textureView = sampled(window_color_, Sampled::tex2d, 0, 1);
        WGPUBindGroupDescriptor gd = {};
        gd.layout = show_layout_, gd.entryCount = 1, gd.entries = &e;
        WGPUBindGroup group = wgpuDeviceCreateBindGroup(device_, &gd);
        WGPURenderPassColorAttachment ca = {};
        ca.view = to, ca.depthSlice = WGPU_DEPTH_SLICE_UNDEFINED, ca.loadOp = WGPULoadOp_Clear, ca.storeOp = WGPUStoreOp_Store;
        WGPURenderPassDescriptor rp = {};
        rp.colorAttachmentCount = 1, rp.colorAttachments = &ca;
        WGPURenderPassEncoder pass = wgpuCommandEncoderBeginRenderPass(enc(), &rp);
        wgpuRenderPassEncoderSetPipeline(pass, show_);
        wgpuRenderPassEncoderSetBindGroup(pass, 0, group, 0, nullptr);
        wgpuRenderPassEncoderDraw(pass, 3, 1, 0, 0);
        wgpuRenderPassEncoderEnd(pass);
        wgpuRenderPassEncoderRelease(pass);
        wgpuBindGroupRelease(group);
        wgpuTextureViewRelease(to);
    }
    submit();
    if (st.texture) wgpuTextureRelease(st.texture);
    // (The window's own picture as large as the canvas is now.)
    if (window_color_->info.w != w || window_color_->info.h != h) {
        TextureInfo c;
        c.format = Format::rgba8, c.w = w, c.h = h;
        destroy(window_color_), destroy(window_depth_);
        window_color_ = create_texture(c);
        c.format = Format::d32f;
        window_depth_ = create_texture(c);
    }
#else
    // (A desktop's is the browser's twin: drawn, read back, never shown.)
    submit();
    wgpuInstanceProcessEvents(instance_);
#endif
}

}  // namespace

std::unique_ptr<Device> make_webgpu(GLFWwindow* window, std::string& why) {
    auto d = std::make_unique<WebGPUDevice>();
    if (!d->start(window, why)) return nullptr;
    return d;
}

}  // namespace sg::gl::native
