#include "sg/gl/Renderer.hpp"

#include "sg/core/Cache.hpp"

#include <atomic>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <string>
#include <utility>

namespace sg::gl {

namespace {

// A compile log's first "0:LINE:" (or "LINE:" / "(LINE)"), and that line of the source, quoted.
std::string quote_line(const char* src, const char* log) {
    const char* p = std::strstr(log, "0:");
    int line = p ? std::atoi(p + 2) : 0;
    if (line <= 0) return {};
    const char* at = src;
    for (int i = 1; i < line && at; ++i) {
        at = std::strchr(at, '\n');
        if (at) ++at;
    }
    if (!at) return {};
    const char* end = std::strchr(at, '\n');
    std::string text(at, end ? static_cast<std::size_t>(end - at) : std::strlen(at));
    while (!text.empty() && (text.front() == ' ' || text.front() == '\t')) text.erase(0, 1);
    return "\n    line " + std::to_string(line) + ": " + text;
}

// A card of fewer than 24 texture units a stage (16: most a browser's)
// cannot hold every picture the scene reads: its fragment stages are made
// without the open world's (SG_FEW_UNITS in Shaders.cpp). SG_FEW_UNITS=1
// makes them so on any card, to see it.
bool few_units() {
    static const bool few = [] {
        if (const char* e = std::getenv("SG_FEW_UNITS")) return std::string(e) == "1";
        GLint n = 0;
        glGetIntegerv(GL_MAX_TEXTURE_IMAGE_UNITS, &n);
        return n > 0 && n < 24;
    }();
    return few;
}

GLuint compile_stage(GLenum type, const char* given, const char* tag) {
    std::string made;
    const char* src = given;
    if (type == GL_FRAGMENT_SHADER && few_units()) {
        made = given;
        const std::size_t line = made.find('\n');
        made.insert(line == std::string::npos ? 0 : line + 1, "#define SG_FEW_UNITS\n");
        src = made.c_str();
    }
    GLuint id = glCreateShader(type);
    glShaderSource(id, 1, &src, nullptr);
    glCompileShader(id);
    GLint ok = 0;
    glGetShaderiv(id, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[2048] = {};
        glGetShaderInfoLog(id, sizeof(log), nullptr, log);
        glDeleteShader(id);
        // The shader, its stage, the line refused and what it says.
        throw std::runtime_error(std::string("shader ") + tag + (type == GL_FRAGMENT_SHADER ? " (fragment)" : type == GL_VERTEX_SHADER ? " (vertex)" : "") +
                                 ": " + log + quote_line(src, log));
    }
    return id;
}

}  // namespace

GLuint compile(GLenum type, const char* src, const char* tag) { return compile_stage(type, src, tag); }

// A program's own bytes as the driver linked it, kept by what it was made
// from - both stages' text, and the card and driver that built it (another's
// bytes mean nothing to it) - and given back the next time: a scene's
// programs are seconds of a driver's compiler, every start, and nothing of
// them changes until the text or the driver does.
namespace {

Digest program_key(const char* vs, const char* fs) {
    Hasher h;
    h.text("program 1").text(vs).text(fs).integer(few_units() ? 1 : 0);
    for (GLenum name : {GL_VENDOR, GL_RENDERER, GL_VERSION}) {
        const auto* s = glGetString(name);
        h.text(s ? reinterpret_cast<const char*>(s) : "");
    }
    return h.digest();
}

bool keeps_programs() {
    static const bool can = [] {
        if (!glGetProgramBinary || !glProgramBinary || !glProgramParameteri || cache::folder().empty()) return false;
        GLint formats = 0;
        glGetIntegerv(GL_NUM_PROGRAM_BINARY_FORMATS, &formats);
        return formats > 0;
    }();
    return can;
}

GLuint kept_program(const Digest& key) {
    std::string bytes;
    if (!cache::load("programs", key, bytes) || bytes.size() <= sizeof(GLenum)) return 0;
    GLenum format = 0;
    std::memcpy(&format, bytes.data(), sizeof format);
    const GLuint id = glCreateProgram();
    glProgramBinary(id, format, bytes.data() + sizeof format, static_cast<GLsizei>(bytes.size() - sizeof format));
    GLint ok = 0;
    glGetProgramiv(id, GL_LINK_STATUS, &ok);
    if (ok) return id;
    glDeleteProgram(id);  // (a driver that no longer takes them: built again, kept again)
    return 0;
}

void keep_program(const Digest& key, GLuint id) {
    GLint n = 0;
    glGetProgramiv(id, GL_PROGRAM_BINARY_LENGTH, &n);
    if (n <= 0) return;
    std::string bytes(sizeof(GLenum) + static_cast<std::size_t>(n), '\0');
    GLenum format = 0;
    GLsizei got = 0;
    glGetProgramBinary(id, n, &got, &format, bytes.data() + sizeof format);
    if (got <= 0) return;
    std::memcpy(bytes.data(), &format, sizeof format);
    bytes.resize(sizeof format + static_cast<std::size_t>(got));
    cache::store("programs", key, bytes);
}

}  // namespace

Program::Program(const char* vs, const char* fs, const char* tag) {
    const bool keeps = keeps_programs();
    const Digest key = keeps ? program_key(vs, fs) : Digest{};
    if (keeps) id_ = kept_program(key);
    if (!id_) {
        const GLuint v = compile_stage(GL_VERTEX_SHADER, vs, tag);
        GLuint f = 0;
        try {
            f = compile_stage(GL_FRAGMENT_SHADER, fs, tag);
        } catch (...) {
            glDeleteShader(v);
            throw;
        }
        id_ = glCreateProgram();
        glAttachShader(id_, v);
        glAttachShader(id_, f);
        if (keeps) glProgramParameteri(id_, GL_PROGRAM_BINARY_RETRIEVABLE_HINT, 1);
        glLinkProgram(id_);
        GLint ok = 0;
        glGetProgramiv(id_, GL_LINK_STATUS, &ok);
        if (!ok) {
            char log[2048] = {};
            glGetProgramInfoLog(id_, sizeof(log), nullptr, log);
            glDeleteShader(v);
            glDeleteShader(f);
            glDeleteProgram(id_);
            id_ = 0;
            throw std::runtime_error(std::string("link ") + tag + ": " + log);
        }
        glDeleteShader(v);
        glDeleteShader(f);
        if (keeps) keep_program(key, id_);
    }
    // A vertex stage that poses skins reads their joints at a unit of its
    // own, set now and never again (a sampler left on unit 0 beside a
    // picture of another kind stops a strict driver drawing at all).
    if (const GLint at = glGetUniformLocation(id_, "uJoints"); at >= 0) {
        GLint was = 0;
        glGetIntegerv(GL_CURRENT_PROGRAM, &was);
        glUseProgram(id_);
        glUniform1i(at, kJointsUnit);
        glUseProgram(static_cast<GLuint>(was));
    }
}

std::vector<Program::Built> Program::build_batch(const std::vector<Spec>& specs) {
    std::vector<Built> out(specs.size());
    if (specs.empty()) return out;
    const bool keeps = keeps_programs();
    struct Pending {
        std::size_t idx = 0;
        GLuint v = 0, f = 0, id = 0;
        Digest key{};
        std::string vs_src, fs_src;
    };
    std::vector<Pending> pending;
    pending.reserve(specs.size());
#if defined(SG_WEBGL)
    webgl_batch_links(true);
#endif
    for (std::size_t i = 0; i < specs.size(); ++i) {
        const Spec& sp = specs[i];
        const Digest key = keeps ? program_key(sp.vs, sp.fs) : Digest{};
        GLuint cached = keeps ? kept_program(key) : 0;
        if (cached) {
            auto p = std::make_unique<Program>();
            p->id_ = cached;
            out[i].program = std::move(p);
            continue;
        }
        Pending item;
        item.idx = i;
        item.key = key;
        item.vs_src = sp.vs;
        item.fs_src = sp.fs;
        if (few_units()) {
            const std::size_t line = item.fs_src.find('\n');
            item.fs_src.insert(line == std::string::npos ? 0 : line + 1, "#define SG_FEW_UNITS\n");
        }
        const char* vsrc = item.vs_src.c_str();
        const char* fsrc = item.fs_src.c_str();
        item.v = glCreateShader(GL_VERTEX_SHADER);
        glShaderSource(item.v, 1, &vsrc, nullptr);
        glCompileShader(item.v);
        item.f = glCreateShader(GL_FRAGMENT_SHADER);
        glShaderSource(item.f, 1, &fsrc, nullptr);
        glCompileShader(item.f);
        item.id = glCreateProgram();
        glAttachShader(item.id, item.v);
        glAttachShader(item.id, item.f);
        if (keeps) glProgramParameteri(item.id, GL_PROGRAM_BINARY_RETRIEVABLE_HINT, 1);
        glLinkProgram(item.id);
        pending.push_back(std::move(item));
    }
#if defined(SG_WEBGL)
    webgl_batch_links(false);
#endif
    GLint was = 0;
    bool saved_prog = false;
    for (Pending& item : pending) {
        const char* tag = specs[item.idx].tag;
        GLint vok = 0, fok = 0, lok = 0;
        glGetShaderiv(item.v, GL_COMPILE_STATUS, &vok);
        glGetShaderiv(item.f, GL_COMPILE_STATUS, &fok);
        glGetProgramiv(item.id, GL_LINK_STATUS, &lok);
        if (!vok || !fok || !lok) {
            char log[2048] = {};
            if (!vok) {
                glGetShaderInfoLog(item.v, sizeof(log), nullptr, log);
                out[item.idx].error = std::string("shader ") + tag + " (vertex): " + log + quote_line(item.vs_src.c_str(), log);
            } else if (!fok) {
                glGetShaderInfoLog(item.f, sizeof(log), nullptr, log);
                out[item.idx].error = std::string("shader ") + tag + " (fragment): " + log + quote_line(item.fs_src.c_str(), log);
            } else {
                glGetProgramInfoLog(item.id, sizeof(log), nullptr, log);
                out[item.idx].error = std::string("link ") + tag + ": " + log;
            }
            glDeleteShader(item.v);
            glDeleteShader(item.f);
            glDeleteProgram(item.id);
            continue;
        }
        glDeleteShader(item.v);
        glDeleteShader(item.f);
        if (keeps) keep_program(item.key, item.id);
        auto p = std::make_unique<Program>();
        p->id_ = item.id;
        out[item.idx].program = std::move(p);
    }
    for (Built& b : out) {
        if (!b.program) continue;
        if (const GLint at = glGetUniformLocation(b.program->id_, "uJoints"); at >= 0) {
            if (!saved_prog) {
                glGetIntegerv(GL_CURRENT_PROGRAM, &was);
                saved_prog = true;
            }
            glUseProgram(b.program->id_);
            glUniform1i(at, kJointsUnit);
        }
    }
    if (saved_prog) glUseProgram(static_cast<GLuint>(was));
    return out;
}

GLint Program::uniform(const char* name) const {
    if (!id_) return -1;  // (no program: one that did not build)
    const uint64_t h = static_cast<uint64_t>(reinterpret_cast<std::uintptr_t>(name)) * 0x9E3779B97F4A7C15ULL;
    Recent& recent = recent_[static_cast<std::size_t>(h >> 55)];
    if (recent.at == name && std::strcmp(recent.name, name) == 0) return recent.location;
    auto hit = by_address_.find(name);
    if (hit != by_address_.end() && std::strcmp(hit->second.first, name) == 0) {
        recent = {name, hit->second.first, hit->second.second};
        return hit->second.second;
    }
    auto it = locations_.find(name);
    GLint loc;
    if (it != locations_.end()) {
        loc = it->second;
    } else {
        loc = glGetUniformLocation(id_, name);
        it = locations_.emplace(name, loc).first;
    }
    by_address_[name] = {it->first.c_str(), loc};
    recent = {name, it->first.c_str(), loc};
    return loc;
}

void Program::put(GLint at, int n, const float* v) const {
    if (at < 0) return;
    const auto i = static_cast<std::size_t>(at);
    if (i >= held_.size()) held_.resize(i + 1), held_n_.resize(i + 1, 0);
    if (held_n_[i] == n && std::memcmp(held_[i].data(), v, sizeof(float) * static_cast<std::size_t>(n)) == 0) return;
    std::memcpy(held_[i].data(), v, sizeof(float) * static_cast<std::size_t>(n));
    held_n_[i] = static_cast<signed char>(n);
    switch (n) {
        case 1: glUniform1f(at, v[0]); break;
        case 2: glUniform2f(at, v[0], v[1]); break;
        case 3: glUniform3f(at, v[0], v[1], v[2]); break;
        case 4: glUniform4f(at, v[0], v[1], v[2], v[3]); break;
        default: glUniformMatrix4fv(at, 1, 0, v);
    }
}

void Program::set(const char* n, int i) const {
    const GLint at = uniform(n);
    if (at < 0) return;
    const auto k = static_cast<std::size_t>(at);
    if (k >= held_.size()) held_.resize(k + 1), held_n_.resize(k + 1, 0);
    float bits;
    std::memcpy(&bits, &i, sizeof bits);
    if (held_n_[k] == -1 && std::memcmp(&held_[k][0], &bits, sizeof bits) == 0) return;
    held_[k][0] = bits, held_n_[k] = -1;
    glUniform1i(at, i);
}

namespace {
std::atomic<long long> held_textures{0}, held_packed{0}, held_meshes{0}, held_targets{0}, held_layers{0}, held_pictures{0}, held_cubes{0};
// Bytes a pixel of a target's format holds (a guess where it is not one of these).
long long pixel_bytes(GLenum f) {
    switch (f) {
        case GL_RGBA32F: return 16;
        case GL_RGBA16F: return 8;
        case GL_RGBA8: case GL_SRGB8_ALPHA8: case GL_RG16F: case GL_R32F: return 4;
        default: return 8;
    }
}
}  // namespace

CardHeld card_held() {
    return CardHeld{held_textures.load(), held_packed.load(), held_meshes.load(), held_targets.load(), held_layers.load(), held_pictures.load(), held_cubes.load()};
}

void Texture::create(int w, int h, bool mipmaps, bool srgb, bool pixel) {
    if (id_) glDeleteTextures(1, &id_);  // made again, at a new size
    (packed_ ? held_packed : held_textures) -= held_;
    held_ = static_cast<long long>(w) * h * 4 * (mipmaps ? 4 : 3) / 3;
    held_textures += held_;
    if (std::getenv("SG_SAY_TEXTURES")) std::fprintf(stderr, "texture %dx%d%s for %s (%.1f MB; %.0f MB in all)\n", w, h, mipmaps ? " mipmapped" : "", making, held_ / 1048576.0, held_textures.load() / 1048576.0);
    making = "a picture";
    w_ = w;
    h_ = h;
    mipmaps_ = mipmaps;
    packed_ = false;
    glGenTextures(1, &id_);
    glBindTexture(GL_TEXTURE_2D, id_);
    glTexImage2D(GL_TEXTURE_2D, 0, static_cast<GLint>(srgb ? GL_SRGB8_ALPHA8 : GL_RGBA8), w, h, 0,
                 GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    // Every level it will have, made now: the mipmaps made from the picture
    // later are then written where they are, not the texture made over again
    // at each upload to hold them.
    if (mipmaps)
        for (int level = 1, lw = w, lh = h; lw > 1 || lh > 1; ++level) {
            lw = std::max(1, lw / 2), lh = std::max(1, lh / 2);
            glTexImage2D(GL_TEXTURE_2D, level, static_cast<GLint>(srgb ? GL_SRGB8_ALPHA8 : GL_RGBA8), lw, lh, 0, GL_RGBA, GL_UNSIGNED_BYTE,
                         nullptr);
        }
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER,
                    mipmaps ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    if (pixel) {
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, mipmaps ? GL_NEAREST_MIPMAP_NEAREST : GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    }
    if (mipmaps && !pixel) {
        glTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY, 8.0f);
        glGetError();  // anisotropy is core only from 4.6; without it, plain trilinear
    }
}

void Texture::upload(const std::vector<unsigned char>& rgba) {
    glBindTexture(GL_TEXTURE_2D, id_);
    const auto bytes = static_cast<GLsizeiptr>(std::size_t(w_) * std::size_t(h_) * 4);
    if (!mipmaps_ || static_cast<GLsizeiptr>(rgba.size()) < bytes) {
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, w_, h_, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
        if (mipmaps_) glGenerateMipmap(GL_TEXTURE_2D);
        return;
    }
    // (Its buffer taken anew - the old one the card may still be reading -
    // written, and read by the card as it copies; then its levels made.
    // Without mipmaps a plain upload is the quicker: measured.)
    if (!unpack_) glGenBuffers(1, &unpack_);
    glBindBuffer(GL_PIXEL_UNPACK_BUFFER, unpack_);
    glBufferData(GL_PIXEL_UNPACK_BUFFER, bytes, nullptr, GL_STREAM_DRAW);
    if (void* to = glMapBufferRange(GL_PIXEL_UNPACK_BUFFER, 0, bytes, GL_MAP_WRITE_BIT | GL_MAP_INVALIDATE_BUFFER_BIT)) {
        std::memcpy(to, rgba.data(), static_cast<std::size_t>(bytes));
        glUnmapBuffer(GL_PIXEL_UNPACK_BUFFER);
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, w_, h_, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    } else {
        glBindBuffer(GL_PIXEL_UNPACK_BUFFER, 0);
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, w_, h_, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
    }
    glBindBuffer(GL_PIXEL_UNPACK_BUFFER, 0);
    glGenerateMipmap(GL_TEXTURE_2D);
}

void Texture::create_packed(const render::Packed& p, bool streamed, int most) {
    if (id_) glDeleteTextures(1, &id_);
    (packed_ ? held_packed : held_textures) -= held_;
    w_ = p.w;
    h_ = p.h;
    mipmaps_ = true;
    packed_ = true;
    glGenTextures(1, &id_);
    glBindTexture(GL_TEXTURE_2D, id_);
    const GLenum format = p.srgb ? GL_COMPRESSED_SRGB_ALPHA_BPTC_UNORM : GL_COMPRESSED_RGBA_BPTC_UNORM;
    // (Streamed: from the first level of 256 pixels or less; the finer kept to send.)
    std::size_t from = 0;
    // (Never finer than `most`: those levels are not the card's to hold.)
    if (most > 0)
        while (from + 1 < p.levels.size() && std::max(p.levels[from].w, p.levels[from].h) > most) ++from;
    const std::size_t finest = from;
    if (streamed)
        while (from + 1 < p.levels.size() && std::max(p.levels[from].w, p.levels[from].h) > 256) ++from;
    sent_from_ = static_cast<int>(from);
    finest_ = static_cast<int>(finest);
    pending_ = from > finest ? std::make_shared<render::Packed>(p) : nullptr;
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_BASE_LEVEL, static_cast<GLint>(from));
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, static_cast<GLint>(p.levels.size()) - 1);
    held_ = 0;
    for (std::size_t level = from; level < p.levels.size(); ++level) held_ += static_cast<long long>(p.levels[level].size);
    held_packed += held_;
    for (std::size_t level = from; level < p.levels.size(); ++level) {
        const render::Packed::Level& l = p.levels[level];
        glCompressedTexImage2D(GL_TEXTURE_2D, static_cast<GLint>(level), format, l.w, l.h, 0, static_cast<GLsizei>(l.size),
                               p.bytes.data() + l.at);
    }
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY, 8.0f);
    glGetError();  // as create's: without anisotropy, plain trilinear
}

bool reversed_depth() {
    static const bool yes = [] {
        if (const char* e = std::getenv("SG_REVERSED_Z"); e && std::string(e) == "0") return false;
        if (!glClipControl) return false;
        GLint n = 0;
        glGetIntegerv(GL_NUM_EXTENSIONS, &n);
        for (GLint i = 0; i < n; ++i)
            if (const unsigned char* e = glGetStringi(GL_EXTENSIONS, static_cast<GLuint>(i)))
                if (std::strcmp(reinterpret_cast<const char*>(e), "GL_ARB_clip_control") == 0) return true;
        return false;
    }();
    return yes;
}

bool Texture::packs() {
    static const bool yes = [] {
        GLint n = 0;
        glGetIntegerv(GL_NUM_EXTENSIONS, &n);
        for (GLint i = 0; i < n; ++i)
            if (const unsigned char* e = glGetStringi(GL_EXTENSIONS, static_cast<GLuint>(i)))
                if (std::strcmp(reinterpret_cast<const char*>(e), "GL_ARB_texture_compression_bptc") == 0 ||
                    std::strcmp(reinterpret_cast<const char*>(e), "GL_EXT_texture_compression_bptc") == 0)  // (a browser's name for it)
                    return true;
        return false;
    }();
    return yes;
}

void Texture::send_finer() const {
    // Each finer level while the frame may send it: sampled from it at once.
    const GLenum format = pending_->srgb ? GL_COMPRESSED_SRGB_ALPHA_BPTC_UNORM : GL_COMPRESSED_RGBA_BPTC_UNORM;
    while (sent_from_ > finest_) {
        const render::Packed::Level& l = pending_->levels[static_cast<std::size_t>(sent_from_ - 1)];
        if (l.size > stream_budget) return;
        stream_budget -= l.size;
        held_packed += static_cast<long long>(l.size), held_ += static_cast<long long>(l.size);
        --sent_from_;
        glCompressedTexImage2D(GL_TEXTURE_2D, sent_from_, format, l.w, l.h, 0, static_cast<GLsizei>(l.size), pending_->bytes.data() + l.at);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_BASE_LEVEL, sent_from_);
    }
    pending_.reset();
}

void Texture::bind(int unit) const {
    glActiveTexture(GL_TEXTURE0 + static_cast<GLenum>(unit));
    glBindTexture(GL_TEXTURE_2D, id_);
    if (pending_) send_finer();
}

void Texture::repeat() {
    glBindTexture(GL_TEXTURE_2D, id_);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
}

void Mesh::create(const std::vector<float>& verts) {
    count_ = static_cast<GLsizei>(verts.size() / 8);
    glGenVertexArrays(1, &vao_);
    glGenBuffers(1, &vbo_);
    glBindVertexArray(vao_);
    glBindBuffer(GL_ARRAY_BUFFER, vbo_);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(verts.size() * sizeof(float)),
                 verts.data(), GL_STATIC_DRAW);
    held_meshes += static_cast<long long>(verts.size() * sizeof(float));
    const GLsizei stride = 8 * sizeof(float);
    glVertexAttribPointer(0, 3, GL_FLOAT, 0, stride, reinterpret_cast<void*>(0));
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(1, 3, GL_FLOAT, 0, stride,
                          reinterpret_cast<void*>(3 * sizeof(float)));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(2, 2, GL_FLOAT, 0, stride,
                          reinterpret_cast<void*>(6 * sizeof(float)));
    glEnableVertexAttribArray(2);
    glBindVertexArray(0);
}

void Mesh::create_bound(const std::vector<float>& verts) {
    constexpr int k = 16;  // (Spatial3D::kSkinFloats)
    count_ = static_cast<GLsizei>(verts.size() / k);
    if (!vao_) glGenVertexArrays(1, &vao_), glGenBuffers(1, &vbo_);
    ++made_;
    glBindVertexArray(vao_);
    glBindBuffer(GL_ARRAY_BUFFER, vbo_);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(verts.size() * sizeof(float)), verts.data(), GL_STATIC_DRAW);
    held_meshes += static_cast<long long>(verts.size() * sizeof(float));  // (made again: the last making not taken off - a guess high)
    const GLsizei stride = k * sizeof(float);
    const struct {
        GLuint at;
        GLint n;
        std::size_t from;
    } parts[] = {{0, 3, 0}, {1, 3, 3}, {2, 2, 6}, {11, 4, 8}, {12, 4, 12}};
    for (const auto& p : parts) {
        glVertexAttribPointer(p.at, p.n, GL_FLOAT, 0, stride, reinterpret_cast<void*>(p.from * sizeof(float)));
        glEnableVertexAttribArray(p.at);
    }
    glBindVertexArray(0);
    if (!joints_tex_) {
        glGenBuffers(1, &joints_buf_);
        glGenTextures(1, &joints_tex_);
    }
}

void Mesh::create_merged(const std::vector<float>& verts) {
    constexpr std::size_t k = 8 + kInstanceFloats;
    count_ = static_cast<GLsizei>(verts.size() / k);
    if (!vao_) glGenVertexArrays(1, &vao_), glGenBuffers(1, &vbo_);
    ++made_;
    glBindVertexArray(vao_);
    glBindBuffer(GL_ARRAY_BUFFER, vbo_);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(verts.size() * sizeof(float)), verts.data(), GL_STATIC_DRAW);
    held_meshes += static_cast<long long>(verts.size() * sizeof(float));  // (made again: the last making not taken off - a guess high)
    const GLsizei stride = static_cast<GLsizei>(k * sizeof(float));
    const struct {
        GLuint at;
        GLint n;
        std::size_t from;
    } parts[] = {{0, 3, 0}, {1, 3, 3}, {2, 2, 6}};
    for (const auto& p : parts) {
        glVertexAttribPointer(p.at, p.n, GL_FLOAT, 0, stride, reinterpret_cast<void*>(p.from * sizeof(float)));
        glEnableVertexAttribArray(p.at);
    }
    for (GLuint i = 0; i < 7; ++i) {
        glVertexAttribPointer(3 + i, 4, GL_FLOAT, 0, stride, reinterpret_cast<void*>((8 + i * 4) * sizeof(float)));
        glEnableVertexAttribArray(3 + i);
    }
    glBindVertexArray(0);
}

void Mesh::draw_commands(GLuint commands, GLsizei count) const {
    if (!glMultiDrawArraysIndirect) return;
    glBindVertexArray(vao_);
    glBindBuffer(GL_DRAW_INDIRECT_BUFFER, commands);
    glMultiDrawArraysIndirect(GL_TRIANGLES, nullptr, count, 0);
    glBindBuffer(GL_DRAW_INDIRECT_BUFFER, 0);
}

void Mesh::pose(const std::vector<float>& joints) const {
    if (!joints_tex_) return;
#if defined(SG_WEBGL) || defined(SG_WEBGPU)
    glActiveTexture(GL_TEXTURE0 + kJointsUnit);
    glBindTexture(GL_TEXTURE_2D, joints_tex_);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA32F, static_cast<GLsizei>(joints.size() / 4), 1, 0, GL_RGBA, GL_FLOAT, joints.data());
    glActiveTexture(GL_TEXTURE0);
#else
    glBindBuffer(GL_TEXTURE_BUFFER, joints_buf_);
    glBufferData(GL_TEXTURE_BUFFER, static_cast<GLsizeiptr>(joints.size() * sizeof(float)), joints.data(), GL_STREAM_DRAW);
    glActiveTexture(GL_TEXTURE0 + kJointsUnit);
    glBindTexture(GL_TEXTURE_BUFFER, joints_tex_);
    glTexBuffer(GL_TEXTURE_BUFFER, GL_RGBA32F, joints_buf_);
    glActiveTexture(GL_TEXTURE0);
    glBindBuffer(GL_TEXTURE_BUFFER, 0);
#endif
}

void Mesh::bind_joints() const {
    if (!joints_tex_) return;
    glActiveTexture(GL_TEXTURE0 + kJointsUnit);
    glBindTexture(GL_JOINTS_TEXTURE, joints_tex_);
    glActiveTexture(GL_TEXTURE0);
}

void Mesh::update(const std::vector<float>& verts) {
    if (!valid()) {
        create(verts);
        return;
    }
    count_ = static_cast<GLsizei>(verts.size() / 8);
    ++made_;
    glBindBuffer(GL_ARRAY_BUFFER, vbo_);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(verts.size() * sizeof(float)),
                 verts.data(), GL_DYNAMIC_DRAW);
    // (Its ways and its wear were the old corners': none until given again.)
    if (tangents_ || wear_) {
        glBindVertexArray(vao_);
        if (tangents_) glDisableVertexAttribArray(10);
        if (wear_) glDisableVertexAttribArray(13);
        glBindVertexArray(0);
    }
}

void Mesh::set_tangents(const std::vector<float>& tangents) const {
    if (!valid()) return;
    tangents_for_ = made_;
    if (tangents.size() != static_cast<std::size_t>(count_) * 4) return;
    if (!tangents_) glGenBuffers(1, &tangents_);
    glBindVertexArray(vao_);
    glBindBuffer(GL_ARRAY_BUFFER, tangents_);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(tangents.size() * sizeof(float)), tangents.data(), GL_STATIC_DRAW);
    glVertexAttribPointer(10, 4, GL_FLOAT, 0, 4 * sizeof(float), reinterpret_cast<void*>(0));
    glEnableVertexAttribArray(10);
    glBindVertexArray(0);
}

void Mesh::set_wear(const std::vector<float>& wear) const {
    if (!valid()) return;
    wear_for_ = made_;
    if (wear.size() != static_cast<std::size_t>(count_) * 4) return;
    if (!wear_) glGenBuffers(1, &wear_);
    glBindVertexArray(vao_);
    glBindBuffer(GL_ARRAY_BUFFER, wear_);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(wear.size() * sizeof(float)), wear.data(), GL_STATIC_DRAW);
    glVertexAttribPointer(13, 4, GL_FLOAT, 0, 4 * sizeof(float), reinterpret_cast<void*>(0));
    glEnableVertexAttribArray(13);
    glBindVertexArray(0);
}

void Mesh::draw_instanced(GLuint buffer, GLsizei instances, std::size_t first) const {
    glBindVertexArray(vao_);
    glBindBuffer(GL_ARRAY_BUFFER, buffer);
    const GLsizei stride = kInstanceFloats * sizeof(float);
    const std::size_t base = first * static_cast<std::size_t>(stride);
    if (divided_ != vao_) {
        for (GLuint i = 0; i < 7; ++i) glVertexAttribDivisor(3 + i, 1);
        divided_ = vao_;
    }
    for (GLuint i = 0; i < 7; ++i) {
        glVertexAttribPointer(3 + i, 4, GL_FLOAT, 0, stride, reinterpret_cast<void*>(base + i * 4 * sizeof(float)));
        glEnableVertexAttribArray(3 + i);
    }
    glDrawArraysInstanced(GL_TRIANGLES, 0, count_, instances);
    for (GLuint i = 0; i < 7; ++i) glDisableVertexAttribArray(3 + i);
}

void RenderTarget::mipmap() {
    if (!color_tex_) return;
    glBindTexture(GL_TEXTURE_2D, color_tex_);
    if (!mipmapped_) {
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
        mipmapped_ = true;
    }
    glGenerateMipmap(GL_TEXTURE_2D);
}

void RenderTarget::create(int w, int h, GLenum internal_format, int samples, bool with_depth, bool depth_texture) {
    destroy();
    held_ = static_cast<long long>(w) * h * std::max(samples, 1) * (pixel_bytes(internal_format) + (with_depth ? 4 : 0));
    held_targets += held_;
    mipmapped_ = false;
    w_ = w;
    h_ = h;
    samples_ = samples;
    glGenFramebuffers(1, &fbo_);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo_);
    if (samples > 0) {
        glGenRenderbuffers(1, &color_rb_);
        glBindRenderbuffer(GL_RENDERBUFFER, color_rb_);
        glRenderbufferStorageMultisample(GL_RENDERBUFFER, samples, internal_format, w, h);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER,
                                  color_rb_);
    } else {
        glGenTextures(1, &color_tex_);
        glBindTexture(GL_TEXTURE_2D, color_tex_);
        glTexImage2D(GL_TEXTURE_2D, 0, static_cast<GLint>(internal_format), w, h, 0, GL_RGBA,
                     GL_HALF_FLOAT, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D,
                               color_tex_, 0);
    }
    if (with_depth && depth_texture && samples == 0) {
        glGenTextures(1, &depth_tex_);
        glBindTexture(GL_TEXTURE_2D, depth_tex_);
        glTexImage2D(GL_TEXTURE_2D, 0, static_cast<GLint>(reversed_depth() ? GL_DEPTH_COMPONENT32F : GL_DEPTH_COMPONENT24), w, h, 0,
                     GL_DEPTH_COMPONENT, GL_FLOAT, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, depth_tex_, 0);
    } else if (with_depth) {
        glGenRenderbuffers(1, &depth_rb_);
        glBindRenderbuffer(GL_RENDERBUFFER, depth_rb_);
        if (samples > 0) {
            glRenderbufferStorageMultisample(GL_RENDERBUFFER, samples, reversed_depth() ? GL_DEPTH_COMPONENT32F : GL_DEPTH_COMPONENT24, w,
                                             h);
        } else {
            glRenderbufferStorage(GL_RENDERBUFFER, reversed_depth() ? GL_DEPTH_COMPONENT32F : GL_DEPTH_COMPONENT24, w, h);
        }
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER,
                                  depth_rb_);
    }
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
        throw std::runtime_error("incomplete framebuffer");
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

void CubeMap::create(int size) {
    if (tex_ && size == size_) return;
    if (!tex_) glGenTextures(1, &tex_), glGenFramebuffers(1, &fbo_);
    held_cubes += static_cast<long long>(size) * size * 6 * 8;
    size_ = size;
    glBindTexture(GL_TEXTURE_CUBE_MAP, tex_);
    for (int i = 0; i < 6; ++i)
        glTexImage2D(GL_TEXTURE_CUBE_MAP_POSITIVE_X + static_cast<GLenum>(i), 0, static_cast<GLint>(GL_RGBA16F), size, size, 0, GL_RGBA, GL_HALF_FLOAT, nullptr);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    for (GLenum w : {GL_TEXTURE_WRAP_S, GL_TEXTURE_WRAP_T, GL_TEXTURE_WRAP_R}) glTexParameteri(GL_TEXTURE_CUBE_MAP, w, GL_CLAMP_TO_EDGE);
    glEnable(GL_TEXTURE_CUBE_MAP_SEAMLESS);
}

void CubeMap::take(int face, GLuint from, int w, int h) {
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, fbo_);
    glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_CUBE_MAP_POSITIVE_X + static_cast<GLenum>(face), tex_, 0);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, from);
    glBlitFramebuffer(0, 0, w, h, 0, 0, size_, size_, GL_COLOR_BUFFER_BIT, GL_LINEAR);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

void CubeMap::bind(int unit) const {
    glActiveTexture(GL_TEXTURE0 + static_cast<GLenum>(unit));
    glBindTexture(GL_TEXTURE_CUBE_MAP, tex_);
    glActiveTexture(GL_TEXTURE0);
}

void RenderTarget::blit_to(const RenderTarget& dst) const {
    glBindFramebuffer(GL_READ_FRAMEBUFFER, fbo_);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, dst.fbo_);
    // (From a multisampled target a resolve, the same size: NEAREST - ES refuses LINEAR there.)
    glBlitFramebuffer(0, 0, w_, h_, 0, 0, dst.w_, dst.h_, GL_COLOR_BUFFER_BIT, samples_ > 0 ? GL_NEAREST : GL_LINEAR);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

void RenderTarget::blit_to_screen(int w, int h) const {
    glBindFramebuffer(GL_READ_FRAMEBUFFER, fbo_);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
    glBlitFramebuffer(0, 0, w_, h_, 0, 0, w, h, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(0, 0, w, h);
}

void RenderTarget::blit_depth_to(const RenderTarget& dst) const {
    glBindFramebuffer(GL_READ_FRAMEBUFFER, fbo_);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, dst.fbo_);
    glBlitFramebuffer(0, 0, w_, h_, 0, 0, dst.w_, dst.h_, GL_DEPTH_BUFFER_BIT, GL_NEAREST);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

void RenderTarget::bind_depth(int unit) const {
    glActiveTexture(GL_TEXTURE0 + static_cast<GLenum>(unit));
    glBindTexture(GL_TEXTURE_2D, depth_tex_);
}

void RenderTarget::bind_color(int unit) const {
    glActiveTexture(GL_TEXTURE0 + static_cast<GLenum>(unit));
    glBindTexture(GL_TEXTURE_2D, color_tex_);
}

void RenderTarget::add_beside(int at, GLenum internal_format, GLuint& tex, GLuint& rb) {
    {
        const long long more = static_cast<long long>(w_) * h_ * std::max(samples_, 1) * pixel_bytes(internal_format);
        held_ += more, held_targets += more;
    }
    glBindFramebuffer(GL_FRAMEBUFFER, fbo_);
    const GLenum attachment = GL_COLOR_ATTACHMENT0 + static_cast<GLenum>(at);
    if (samples_ > 0) {
        glGenRenderbuffers(1, &rb);
        glBindRenderbuffer(GL_RENDERBUFFER, rb);
        glRenderbufferStorageMultisample(GL_RENDERBUFFER, samples_, internal_format, w_, h_);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, attachment, GL_RENDERBUFFER, rb);
    } else {
        glGenTextures(1, &tex);
        glBindTexture(GL_TEXTURE_2D, tex);
        glTexImage2D(GL_TEXTURE_2D, 0, static_cast<GLint>(internal_format), w_, h_, 0, GL_RGBA, GL_FLOAT, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glFramebufferTexture2D(GL_FRAMEBUFFER, attachment, GL_TEXTURE_2D, tex, 0);
    }
    // (Drawn into only when said: until then, as the target was.)
    draw_buffers();
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

void RenderTarget::add_second(GLenum internal_format) {
    if (!fbo_ || has_second()) return;
    add_beside(1, internal_format, second_tex_, second_rb_);
}

void RenderTarget::add_third(GLenum internal_format) {
    if (!fbo_ || has_third()) return;
    add_beside(2, internal_format, third_tex_, third_rb_);
}

void RenderTarget::add_fourth(GLenum internal_format) {
    if (!fbo_ || has_fourth()) return;
    add_beside(3, internal_format, fourth_tex_, fourth_rb_);
}

void RenderTarget::draw_buffers() const {
    const GLenum which[4] = {GL_COLOR_ATTACHMENT0, second_on_ && has_second() ? GL_COLOR_ATTACHMENT0 + 1 : GL_NONE,
                             third_on_ && has_third() ? GL_COLOR_ATTACHMENT0 + 2 : GL_NONE,
                             fourth_on_ && has_fourth() ? GL_COLOR_ATTACHMENT0 + 3 : GL_NONE};
    glDrawBuffers(which[3] != GL_NONE ? 4 : which[2] != GL_NONE ? 3 : which[1] != GL_NONE ? 2 : 1, which);
}

void RenderTarget::fourth(bool drawn) const {
    fourth_on_ = drawn;
    draw_buffers();
}

void RenderTarget::fourth_to(const RenderTarget& dst) const {
    if (!has_fourth()) return;
    glBindFramebuffer(GL_READ_FRAMEBUFFER, fbo_);
    glReadBuffer(GL_COLOR_ATTACHMENT0 + 3);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, dst.fbo_);
    glBlitFramebuffer(0, 0, w_, h_, 0, 0, dst.w_, dst.h_, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    glReadBuffer(GL_COLOR_ATTACHMENT0);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

void RenderTarget::second(bool drawn) const {
    second_on_ = drawn;
    draw_buffers();
}

void RenderTarget::third(bool drawn) const {
    third_on_ = drawn;
    draw_buffers();
}

void RenderTarget::second_to(const RenderTarget& dst) const {
    if (!has_second()) return;
    glBindFramebuffer(GL_READ_FRAMEBUFFER, fbo_);
    glReadBuffer(GL_COLOR_ATTACHMENT0 + 1);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, dst.fbo_);
    glBlitFramebuffer(0, 0, w_, h_, 0, 0, dst.w_, dst.h_, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    glReadBuffer(GL_COLOR_ATTACHMENT0);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

void RenderTarget::third_to(const RenderTarget& dst) const {
    if (!has_third()) return;
    glBindFramebuffer(GL_READ_FRAMEBUFFER, fbo_);
    glReadBuffer(GL_COLOR_ATTACHMENT0 + 2);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, dst.fbo_);
    glBlitFramebuffer(0, 0, w_, h_, 0, 0, dst.w_, dst.h_, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    glReadBuffer(GL_COLOR_ATTACHMENT0);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

void RenderTarget::destroy() {
    held_targets -= held_;
    held_ = 0;
    if (second_tex_) glDeleteTextures(1, &second_tex_);
    if (second_rb_) glDeleteRenderbuffers(1, &second_rb_);
    if (third_tex_) glDeleteTextures(1, &third_tex_);
    if (third_rb_) glDeleteRenderbuffers(1, &third_rb_);
    if (fourth_tex_) glDeleteTextures(1, &fourth_tex_);
    if (fourth_rb_) glDeleteRenderbuffers(1, &fourth_rb_);
    second_tex_ = second_rb_ = third_tex_ = third_rb_ = fourth_tex_ = fourth_rb_ = 0;
    second_on_ = third_on_ = fourth_on_ = false;
    if (fbo_) glDeleteFramebuffers(1, &fbo_);
    if (color_tex_) glDeleteTextures(1, &color_tex_);
    if (color_rb_) glDeleteRenderbuffers(1, &color_rb_);
    if (depth_rb_) glDeleteRenderbuffers(1, &depth_rb_);
    if (depth_tex_) glDeleteTextures(1, &depth_tex_);
    fbo_ = color_tex_ = color_rb_ = depth_rb_ = depth_tex_ = 0;
}

void ShadowMap::create(int size) {
    size_ = size;
    glGenFramebuffers(1, &fbo_);
    glGenTextures(1, &depth_);
    glBindTexture(GL_TEXTURE_2D, depth_);
    glTexImage2D(GL_TEXTURE_2D, 0, static_cast<GLint>(GL_DEPTH_COMPONENT24), size, size, 0,
                 GL_DEPTH_COMPONENT, GL_FLOAT, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_BORDER);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_BORDER);
    const GLfloat border[4] = {1, 1, 1, 1};
    glTexParameterfv(GL_TEXTURE_2D, GL_TEXTURE_BORDER_COLOR, border);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_MODE,
                    static_cast<GLint>(GL_COMPARE_REF_TO_TEXTURE));
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_FUNC, static_cast<GLint>(GL_LEQUAL));
    glBindFramebuffer(GL_FRAMEBUFFER, fbo_);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, depth_, 0);
    glDrawBuffer(GL_NONE);
    glReadBuffer(GL_NONE);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
        throw std::runtime_error("incomplete shadow framebuffer");
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

void ShadowMap::bind_depth(int unit) const {
    glActiveTexture(GL_TEXTURE0 + static_cast<GLenum>(unit));
    glBindTexture(GL_TEXTURE_2D, depth_);
}

GLuint InstanceBuffer::upload(const std::vector<float>& data) {
    if (!vbo_) glGenBuffers(1, &vbo_);
    glBindBuffer(GL_ARRAY_BUFFER, vbo_);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(data.size() * sizeof(float)), data.data(), GL_DYNAMIC_DRAW);
    return vbo_;
}

namespace {
std::atomic<long long> shadow_bytes{0};
}  // namespace

long long ShadowArray::made_bytes() { return shadow_bytes.load(std::memory_order_relaxed); }

void ShadowArray::swap(ShadowArray& o) noexcept {
    std::swap(fbo_, o.fbo_);
    std::swap(depth_, o.depth_);
    std::swap(size_, o.size_);
    std::swap(layers_, o.layers_);
}

bool ShadowArray::ensure(int size, int layers) {
    layers = std::max(layers, 1);
    if (depth_ != 0 && size == size_ && layers <= layers_) return false;
    release();
    size_ = size;
    layers_ = layers;
    shadow_bytes += bytes();
    glGenTextures(1, &depth_);
    glBindTexture(GL_TEXTURE_2D_ARRAY, depth_);
    glTexImage3D(GL_TEXTURE_2D_ARRAY, 0, static_cast<GLint>(GL_DEPTH_COMPONENT24), size, size, layers, 0,
                 GL_DEPTH_COMPONENT, GL_FLOAT, nullptr);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_BORDER);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_BORDER);
    const GLfloat border[4] = {1, 1, 1, 1};
    glTexParameterfv(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_BORDER_COLOR, border);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_COMPARE_MODE, static_cast<GLint>(GL_COMPARE_REF_TO_TEXTURE));
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_COMPARE_FUNC, static_cast<GLint>(GL_LEQUAL));
    glGenFramebuffers(1, &fbo_);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo_);
    glFramebufferTextureLayer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, depth_, 0, 0);
    glDrawBuffer(GL_NONE);
    glReadBuffer(GL_NONE);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
        throw std::runtime_error("incomplete shadow framebuffer");
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    return true;
}

void ShadowArray::bind_layer(int layer) const {
    glBindFramebuffer(GL_FRAMEBUFFER, fbo_);
    glFramebufferTextureLayer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, depth_, 0, layer);
    glViewport(0, 0, size_, size_);
}

void ShadowArray::bind_depth(int unit) const {
    glActiveTexture(GL_TEXTURE0 + static_cast<GLenum>(unit));
    glBindTexture(GL_TEXTURE_2D_ARRAY, depth_);
}

void ShadowArray::release() {
    if (depth_) shadow_bytes -= bytes();
    if (fbo_) glDeleteFramebuffers(1, &fbo_);
    if (depth_) glDeleteTextures(1, &depth_);
    fbo_ = depth_ = 0;
    layers_ = 0;
}

bool LayerArray::ensure(int w, int h, int layers, bool volume, bool tiles) {
    const GLenum target = volume ? GL_TEXTURE_3D : GL_TEXTURE_2D_ARRAY;
    if (tex_ != 0 && w == w_ && h == h_ && layers == layers_ && target == target_ && tiles == tiles_) return false;
    release();
    w_ = w, h_ = h, layers_ = layers, target_ = target, tiles_ = tiles;
    held_layers += static_cast<long long>(w) * h * layers * 8;
    glGenTextures(1, &tex_);
    glBindTexture(target, tex_);
    glTexImage3D(target, 0, static_cast<GLint>(GL_RGBA16F), w, h, layers, 0, GL_RGBA, GL_HALF_FLOAT, nullptr);
    glTexParameteri(target, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(target, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    for (GLenum wrap : {GL_TEXTURE_WRAP_S, GL_TEXTURE_WRAP_T, GL_TEXTURE_WRAP_R}) glTexParameteri(target, wrap, tiles ? GL_REPEAT : GL_CLAMP_TO_EDGE);
    // A framebuffer for each group of layers, each layer of it an output:
    // made once, so drawing into them changes no attachment.
    GLenum outputs[kGroup];
    for (int i = 0; i < kGroup; ++i) outputs[i] = GL_COLOR_ATTACHMENT0 + static_cast<GLenum>(i);
    fbos_.assign(static_cast<std::size_t>((layers + kGroup - 1) / kGroup), 0);
    for (std::size_t g = 0; g < fbos_.size(); ++g) {
        glGenFramebuffers(1, &fbos_[g]);
        glBindFramebuffer(GL_FRAMEBUFFER, fbos_[g]);
        for (int i = 0; i < kGroup; ++i)
            glFramebufferTextureLayer(GL_FRAMEBUFFER, outputs[i], tex_, 0, std::min(static_cast<int>(g) * kGroup + i, layers - 1));
        glDrawBuffers(kGroup, outputs);
        if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
            throw std::runtime_error("incomplete layered framebuffer");
    }
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    return true;
}

void LayerArray::bind_group(int group) const {
    glBindFramebuffer(GL_FRAMEBUFFER, fbos_[static_cast<std::size_t>(group)]);
    glViewport(0, 0, w_, h_);
}

void LayerArray::bind_color(int unit) const {
    glActiveTexture(GL_TEXTURE0 + static_cast<GLenum>(unit));
    glBindTexture(target_, tex_);
}

void PictureArray::create(int size, int layers, const std::vector<unsigned char>& rgba, bool srgb) {
    release();
    held_pictures += static_cast<long long>(size) * size * layers * 4 * 4 / 3;
    glGenTextures(1, &tex_);
    glBindTexture(GL_TEXTURE_2D_ARRAY, tex_);
    glTexImage3D(GL_TEXTURE_2D_ARRAY, 0, static_cast<GLint>(srgb ? GL_SRGB8_ALPHA8 : GL_RGBA8), size, size, layers, 0, GL_RGBA, GL_UNSIGNED_BYTE,
                 rgba.data());
    glGenerateMipmap(GL_TEXTURE_2D_ARRAY);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_T, GL_REPEAT);
    glTexParameterf(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAX_ANISOTROPY, 8.0f);
    glGetError();  // as a worn texture's: without anisotropy, plain trilinear
}

void PictureArray::bind(int unit) const {
    glActiveTexture(GL_TEXTURE0 + static_cast<GLenum>(unit));
    glBindTexture(GL_TEXTURE_2D_ARRAY, tex_);
}

void PictureArray::release() {
    if (tex_) glDeleteTextures(1, &tex_);
    tex_ = 0;
}

void LayerArray::release() {
    for (GLuint f : fbos_)
        if (f) glDeleteFramebuffers(1, &f);
    fbos_.clear();
    if (tex_) glDeleteTextures(1, &tex_), held_layers -= static_cast<long long>(w_) * h_ * layers_ * 8;
    tex_ = 0;
    w_ = h_ = layers_ = 0;
}

}  // namespace sg::gl
