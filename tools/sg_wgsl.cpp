// sg_wgsl <vertex.glsl> <fragment.glsl> [out-prefix]
// A program's two stages, GLSL as the renderer writes it, made WGSL as the
// WebGPU backend makes it (src/gl/native/Glsl.hpp) - written to
// <out-prefix>.vert.wgsl / .frag.wgsl, or why it could not be.
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>

#include "Glsl.hpp"

namespace {
std::string read(const char* path) {
    std::ifstream f(path, std::ios::binary);
    std::stringstream b;
    b << f.rdbuf();
    return b.str();
}
}  // namespace

int main(int argc, char** argv) {
    if (argc < 3) return std::fprintf(stderr, "sg_wgsl <vertex.glsl> <fragment.glsl> [out-prefix]\n"), 2;
    const std::string vs = read(argv[1]), fs = read(argv[2]);
    const auto t = sg::gl::native::translate(vs.c_str(), fs.c_str(), sg::gl::native::Language::wgsl);
    if (!t.ok()) return std::fprintf(stderr, "%s\n", t.log.c_str()), 1;
    if (argc > 3) {
        std::ofstream(std::string(argv[3]) + ".vert.wgsl") << t.wgsl[0];
        std::ofstream(std::string(argv[3]) + ".frag.wgsl") << t.wgsl[1];
    }
    std::printf("ok: %zu + %zu bytes of WGSL, %zu pictures, uniforms %u + %u bytes\n", t.wgsl[0].size(), t.wgsl[1].size(), t.samplers.size(),
                t.block_size[0], t.block_size[1]);
    return 0;
}
