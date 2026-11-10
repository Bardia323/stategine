// Stategine - a program's WGSL kept by the text it was made from
// (Glsl.hpp: kept_wgsl). Made where glslang and Tint are - a desktop's build -
// and only read where they are not: a browser is shipped what the desktop
// kept, and translates nothing.
#include "Glsl.hpp"

#include <cstdlib>
#include <cstring>
#include <fstream>

#include "sg/core/Cache.hpp"

namespace sg::gl::native {
namespace {

constexpr std::uint32_t kMagic = 0x4C534757;  // "WGSL"
constexpr std::uint32_t kVersion = 6;

struct Out {
    std::string bytes;
    void u32(std::uint32_t v) { bytes.append(reinterpret_cast<const char*>(&v), 4); }
    void i32(int v) { u32(static_cast<std::uint32_t>(v)); }
    void text(const std::string& s) {
        u32(static_cast<std::uint32_t>(s.size()));
        bytes += s;
    }
};

struct In {
    const std::string& bytes;
    std::size_t at = 0;
    bool ok = true;
    std::uint32_t u32() {
        std::uint32_t v = 0;
        if (at + 4 > bytes.size()) return ok = false, 0u;
        std::memcpy(&v, bytes.data() + at, 4);
        at += 4;
        return v;
    }
    int i32() { return static_cast<int>(u32()); }
    std::string text() {
        const std::uint32_t n = u32();
        if (!ok || at + n > bytes.size()) return ok = false, std::string();
        std::string s = bytes.substr(at, n);
        at += n;
        return s;
    }
};

}  // namespace

std::string pack(const Translated& t) {
    Out o;
    o.u32(kMagic), o.u32(kVersion);
    o.text(t.wgsl[0]), o.text(t.wgsl[1]);
    o.u32(static_cast<std::uint32_t>(t.uniforms.size()));
    for (const UniformSlot& u : t.uniforms) o.text(u.name), o.i32(u.kind), o.i32(u.offset[0]), o.i32(u.offset[1]), o.i32(u.sampler);
    o.u32(static_cast<std::uint32_t>(t.samplers.size()));
    for (const SamplerSlot& s : t.samplers) o.text(s.name), o.i32(static_cast<int>(s.kind)), o.i32(s.shadow), o.i32(s.binding), o.i32(s.stages);
    o.u32(static_cast<std::uint32_t>(t.storage.size()));
    for (const StorageSlot& s : t.storage) o.i32(s.binding);
    o.u32(t.block_size[0]), o.u32(t.block_size[1]), o.u32(t.inputs), o.u32(t.outputs);
    for (int v : t.local_size) o.i32(v);
    o.i32(t.compute);
    o.u32(static_cast<std::uint32_t>(t.frozen.size()));
    for (const std::string& n : t.frozen) o.text(n);
    return std::move(o.bytes);
}

bool unpack(const std::string& bytes, Translated& t) {
    In in{bytes};
    if (in.u32() != kMagic || in.u32() != kVersion) return false;
    t = Translated{};
    t.wgsl[0] = in.text(), t.wgsl[1] = in.text();
    t.uniforms.resize(in.u32() & 0xFFFFF);
    for (UniformSlot& u : t.uniforms) {
        u.name = in.text();
        u.kind = static_cast<UniformSlot::Kind>(in.i32());
        u.offset[0] = in.i32(), u.offset[1] = in.i32(), u.sampler = in.i32();
        if (!in.ok) return false;
    }
    t.samplers.resize(in.u32() & 0xFFFF);
    for (SamplerSlot& s : t.samplers) {
        s.name = in.text();
        s.kind = static_cast<Sampled>(in.i32());
        s.shadow = in.i32() != 0, s.binding = in.i32(), s.stages = static_cast<std::uint8_t>(in.i32());
        if (!in.ok) return false;
    }
    t.storage.resize(in.u32() & 0xFFFF);
    for (StorageSlot& s : t.storage) s.binding = in.i32();
    t.block_size[0] = in.u32(), t.block_size[1] = in.u32(), t.inputs = in.u32(), t.outputs = in.u32();
    for (int& v : t.local_size) v = in.i32();
    t.compute = in.i32() != 0;
    t.frozen.resize(in.u32() & 0xFFFF);
    for (std::string& n : t.frozen) n = in.text();
    return in.ok;
}

Translated kept_wgsl(const char* vs, const char* fs, const char* cs, const std::vector<std::string>* frozen) {
    Hasher h;
    h.text("wgsl").integer(kVersion).text(vs ? vs : "").text(fs ? fs : "").text(cs ? cs : "");
    if (frozen) {
        h.integer(static_cast<std::int64_t>(frozen->size()));
        for (const std::string& n : *frozen) h.text(n);
    }
    const Digest key = h.digest();
    Translated t;
    std::string bytes;
    if (cache::load("wgsl", key, bytes) && unpack(bytes, t)) {
        t.key[0] = key.hi, t.key[1] = key.lo;
        return t;
    }
#if defined(__EMSCRIPTEN__)
    // (Nothing here makes one: it was not among what the desktop kept.)
    t = Translated{};
    t.log = "this program's WGSL was not shipped (wgsl/" + key.hex() + "): the desktop's build must draw with it once, so it is kept";
    return t;
#else
    t = cs ? translate_compute(cs, Language::wgsl) : translate(vs, fs, Language::wgsl, frozen);
    // (SG_WGSL_DUMP=<folder>: each program's stages written there as GLSL, by
    // its key - what tools/sg_wgsl reads to find why one will not translate.)
    if (const char* dir = std::getenv("SG_WGSL_DUMP")) {
        const std::string base = std::string(dir) + "/" + key.hex() + (t.ok() ? "" : ".failed");
        if (vs) std::ofstream(base + ".vert.glsl", std::ios::binary) << vs;
        if (fs) std::ofstream(base + ".frag.glsl", std::ios::binary) << fs;
        if (cs) std::ofstream(base + ".comp.glsl", std::ios::binary) << cs;
        if (t.ok()) std::ofstream(base + ".vert.wgsl", std::ios::binary) << t.wgsl[0], std::ofstream(base + ".frag.wgsl", std::ios::binary) << t.wgsl[1];
    }
    if (t.ok()) {
        // (Kept without its SPIR-V: nothing reads it again.)
        t.spirv[0].clear(), t.spirv[1].clear();
        cache::store("wgsl", key, pack(t));
    }
    t.key[0] = key.hi, t.key[1] = key.lo;
    return t;
#endif
}

bool kept_frozen(const Translated& whole, std::vector<std::string>& names) {
    names.clear();
    std::string bytes;
    if (!cache::load("frozen", Digest{whole.key[0], whole.key[1]}, bytes)) return false;
    std::size_t at = 0;
    while (at < bytes.size()) {
        std::size_t end = bytes.find('\n', at);
        if (end == std::string::npos) end = bytes.size();
        if (end > at) names.push_back(bytes.substr(at, end - at));
        at = end + 1;
    }
    return true;
}

void keep_frozen(const Translated& whole, const std::vector<std::string>& names) {
    std::string bytes;
    for (const std::string& n : names) bytes += n + "\n";
    cache::store("frozen", Digest{whole.key[0], whole.key[1]}, bytes);
}

}  // namespace sg::gl::native
