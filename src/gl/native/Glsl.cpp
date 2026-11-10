#include "Glsl.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <map>
#include <set>
#include <mutex>
#include <regex>

#include <glslang/Public/ResourceLimits.h>
#include <glslang/Public/ShaderLang.h>
#include <SPIRV/GlslangToSpv.h>
#include <spirv_hlsl.hpp>
#if defined(SG_SPIRV_OPT)
#include <spirv-tools/optimizer.hpp>
#endif

namespace sg::gl::native {
namespace {

constexpr const char* kBlockName = "sg_Uniforms";

void start_glslang() {
    static std::once_flag once;
    std::call_once(once, [] { glslang::InitializeProcess(); });
}

// The vertex stage's own main, called from one that then takes its clip
// space as the card wants it (kFixName): y the card's way up, depth 0..1,
// and a clip distance that GL has off kept from cutting anything.
std::string wrap_vertex(const std::string& src) {
    std::string out = std::regex_replace(src, std::regex(R"(\bvoid\s+main\s*\()"), "void sg_main(");
    out += "\nuniform vec4 sg_Fix;\nvoid main() {\n    sg_main();\n";
    if (src.find("gl_ClipDistance") != std::string::npos)
        out += "    for (int i = 0; i < gl_ClipDistance.length(); ++i)\n"
               "        if (((int(sg_Fix.z) >> i) & 1) == 0) gl_ClipDistance[i] = 1.0;\n";
    out += "    if (sg_Fix.y == 0.0) gl_Position.z = (gl_Position.z + gl_Position.w) * 0.5;\n"
           "    gl_Position.y *= sg_Fix.x;\n}\n";
    return out;
}

EShLanguage language(Stage s) {
    return s == Stage::vertex ? EShLangVertex : s == Stage::fragment ? EShLangFragment : EShLangCompute;
}

// Made for WebGPU (translate, Language::wgsl): SPIR-V as its tools read it.
bool for_wgsl_ = false;

std::unique_ptr<glslang::TShader> parse(Stage stage, const std::string& src, std::string& log) {
    auto sh = std::make_unique<glslang::TShader>(language(stage));
    const char* text = src.c_str();
    sh->setStrings(&text, 1);
    sh->setEnvInput(glslang::EShSourceGlsl, language(stage), glslang::EShClientVulkan, 100);
    // (Tint reads SPIR-V 1.3, Vulkan 1.1's.)
    sh->setEnvClient(glslang::EShClientVulkan, for_wgsl_ ? glslang::EShTargetVulkan_1_1 : glslang::EShTargetVulkan_1_2);
    sh->setEnvTarget(glslang::EShTargetSpv, for_wgsl_ ? glslang::EShTargetSpv_1_3 : glslang::EShTargetSpv_1_5);
    sh->setEnvInputVulkanRulesRelaxed();
    sh->setGlobalUniformBlockName(kBlockName);
    sh->setGlobalUniformSet(0);
    sh->setGlobalUniformBinding(0);
    sh->setAutoMapLocations(true);
    sh->setAutoMapBindings(true);
    const auto messages = static_cast<EShMessages>(EShMsgSpvRules | EShMsgVulkanRules);
    if (!sh->parse(GetDefaultResources(), 330, ECoreProfile, false, false, messages)) {
        log += std::string(stage == Stage::vertex ? "vertex: " : stage == Stage::fragment ? "fragment: " : "compute: ") +
               sh->getInfoLog();
        return nullptr;
    }
    return sh;
}

UniformSlot::Kind kind_of(const spirv_cross::SPIRType& t) {
    using B = spirv_cross::SPIRType::BaseType;
    if (t.basetype == B::Int || t.basetype == B::Boolean) return UniformSlot::i1;
    if (t.basetype == B::UInt) return UniformSlot::u1;
    if (t.columns == 4) return UniformSlot::m4;
    if (t.columns == 3) return UniformSlot::m3;
    switch (t.vecsize) {
        case 1: return UniformSlot::f1;
        case 2: return UniformSlot::f2;
        case 3: return UniformSlot::f3;
        default: return UniformSlot::f4;
    }
}

// Every leaf of the loose uniforms' block, as GL would name it.
struct Leaf {
    std::string name;
    UniformSlot::Kind kind;
    int offset;
};

void flatten(const spirv_cross::Compiler& c, const spirv_cross::SPIRType& block, const std::string& prefix, int base,
             std::vector<Leaf>& out) {
    for (std::uint32_t i = 0; i < block.member_types.size(); ++i) {
        const auto& t = c.get_type(block.member_types[i]);
        const std::string name = prefix + c.get_member_name(block.self, i);
        const int at = base + static_cast<int>(c.type_struct_member_offset(block, i));
        const int n = t.array.empty() ? 1 : static_cast<int>(t.array[0]);
        const int stride = t.array.empty() ? 0 : static_cast<int>(c.type_struct_member_array_stride(block, i));
        for (int e = 0; e < n; ++e) {
            const std::string el = t.array.empty() ? name : name + "[" + std::to_string(e) + "]";
            if (t.basetype == spirv_cross::SPIRType::Struct) {
                // (The element's own type: arrays of structs flatten by element.)
                const auto& inner = c.get_type(t.self);
                flatten(c, inner, el + ".", at + e * stride, out);
            } else {
                out.push_back({el, kind_of(t), at + e * stride});
            }
        }
    }
}

Sampled sampled_kind(const spirv_cross::SPIRType& t) {
    const auto& im = t.image;
    if (im.dim == spv::DimBuffer) return Sampled::buffer;
    if (im.dim == spv::Dim3D) return Sampled::tex3d;
    if (im.dim == spv::DimCube) return Sampled::cube;
    if (im.ms) return Sampled::tex2d_ms;
    if (im.arrayed) return Sampled::tex2d_array;
    return Sampled::tex2d;
}

void patch(std::vector<std::uint32_t>& words, const spirv_cross::Compiler& c, std::uint32_t id, int binding) {
    std::uint32_t at = 0;
    if (c.get_binary_offset_for_decoration(id, spv::DecorationBinding, at)) words[at] = static_cast<std::uint32_t>(binding);
    if (c.get_binary_offset_for_decoration(id, spv::DecorationDescriptorSet, at)) words[at] = 0;
}

std::string to_hlsl(const std::vector<std::uint32_t>& words, std::string& log) {
    try {
        spirv_cross::CompilerHLSL h(words);
        spirv_cross::CompilerHLSL::Options o;
        o.shader_model = 60;
        // (A matrix read per vertex: TEXCOORD3 to 6, a location a column, as the input layout says.)
        o.flatten_matrix_vertex_input_semantics = true;
        // (Every storage buffer a UAV, read-only or not: each bound as one.)
        o.force_storage_buffer_as_uav = true;
        h.set_hlsl_options(o);
        spirv_cross::CompilerGLSL::Options common;
        common.vertex.fixup_clipspace = false;
        common.vertex.flip_vert_y = false;
        h.set_common_options(common);
        return h.compile();
    } catch (const std::exception& e) {
        log += std::string("hlsl: ") + e.what();
        return {};
    }
}

// SPIR-V made WGSL by Tint (Dawn's own compiler, run as a tool: SG_TINT in
// the environment, or where the build found it), then laid out as the
// WebGPU device binds it: each picture at group 1 by its index, its sampler's
// declaration taken out (the device declares samplers, shared: Glsl.hpp).
std::string tint_path() {
    if (const char* e = std::getenv("SG_TINT")) return e;
#if defined(SG_TINT_PATH)
    return SG_TINT_PATH;
#else
    return "tint";
#endif
}

std::string to_wgsl(const std::vector<std::uint32_t>& words, int slot, Translated& t) {
    namespace fs = std::filesystem;
    static int n = 0;
    std::error_code ec;
    const fs::path dir = fs::temp_directory_path(ec);
    const std::string base = (dir / ("sg_wgsl_" + std::to_string(static_cast<long long>(std::hash<std::string>{}(tint_path()) % 100000)) + "_" +
                                     std::to_string(reinterpret_cast<std::uintptr_t>(&n) % 1000000) + "_" + std::to_string(n++))).string();
    const std::string in = base + ".spv", out = base + ".wgsl", err = base + ".log";
    {
        std::ofstream f(in, std::ios::binary);
        f.write(reinterpret_cast<const char*>(words.data()), static_cast<std::streamsize>(words.size() * 4));
    }
    const std::string cmd = "\"" + tint_path() + "\" --format wgsl --allow-non-uniform-derivatives true -o \"" + out + "\" \"" + in + "\" > \"" + err + "\" 2>&1";
    const int rc = std::system(cmd.c_str());
    std::string text, said;
    {
        std::ifstream f(out, std::ios::binary);
        std::stringstream b;
        b << f.rdbuf();
        text = b.str();
        std::ifstream e(err, std::ios::binary);
        std::stringstream eb;
        eb << e.rdbuf();
        said = eb.str();
    }
    fs::remove(in, ec), fs::remove(out, ec), fs::remove(err, ec);
    if (rc != 0 || text.empty()) {
        t.log += "wgsl (" + tint_path() + "): " + (said.empty() ? std::string("it did not run") : said.substr(0, 1500)) + "\n";
        return {};
    }
    // Its bindings, line by line: `@group(0u) @binding(Nu) var NAME : TYPE;`.
    std::string made;
    made.reserve(text.size());
    std::size_t at = 0;
    while (at < text.size()) {
        std::size_t end = text.find('\n', at);
        if (end == std::string::npos) end = text.size();
        const std::string line = text.substr(at, end - at);
        at = end + 1;
        const std::size_t var = line.find(") var ");
        if (line.rfind("@group(", 0) == 0 && var != std::string::npos && line.find("var<") == std::string::npos) {
            const std::size_t name_at = var + 6, colon = line.find(" : ", name_at);
            const std::string name = line.substr(name_at, colon - name_at), type = line.substr(colon + 3);
            bool taken = false;
            for (std::size_t i = 0; i < t.samplers.size() && !taken; ++i) {
                const std::string& own = t.samplers[i].name;
                if (name == own + "_image") {
                    made += "@group(" + std::to_string(kWgslPictures) + "u) @binding(" + std::to_string(i) + "u) var " + name + " : " + type + "\n";
                    t.samplers[i].stages = static_cast<std::uint8_t>(t.samplers[i].stages | (1u << slot));
                    taken = true;
                } else if (name == own + kWgslSampler) {
                    taken = true;  // (declared by the device)
                }
            }
            if (!taken) {
                t.log += "wgsl: a binding the layout does not know (" + line + ")\n";
                made += line + "\n";
            }
            continue;
        }
        made += line + "\n";
    }
    return made;
}

// --- GLSL made ready for Tint --------------------------------------------------
//
// Tint loses a picture handed to a function (a `sampler2D` parameter) in
// some programs and not others - by what else is in them, never by the
// function itself. So no function is handed one: each that takes a picture
// is written out once for every picture it is called with, reading that
// uniform itself (skin_texel(uTex) becomes skin_texel__uTex(), and so on
// down through what it calls). Done on the text as the preprocessor leaves
// it, so every `#if` is settled first.

struct Tok {
    std::string text;
    bool word = false;  // an identifier or keyword
};

std::vector<Tok> tokens_of(const std::string& src) {
    std::vector<Tok> out;
    const auto alpha = [](char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; };
    const auto digit = [](char c) { return c >= '0' && c <= '9'; };
    std::size_t i = 0;
    while (i < src.size()) {
        const char c = src[i];
        std::size_t j = i + 1;
        if (c == '#') {
            while (j < src.size() && src[j] != '\n') ++j;
            out.push_back({src.substr(i, j - i), false});
        } else if (alpha(c)) {
            while (j < src.size() && (alpha(src[j]) || digit(src[j]))) ++j;
            out.push_back({src.substr(i, j - i), true});
        } else if (digit(c) || (c == '.' && j < src.size() && digit(src[j]))) {
            while (j < src.size() && (alpha(src[j]) || digit(src[j]) || src[j] == '.' ||
                                      ((src[j] == '+' || src[j] == '-') && (src[j - 1] == 'e' || src[j - 1] == 'E'))))
                ++j;
            out.push_back({src.substr(i, j - i), false});
        } else {
            out.push_back({std::string(1, c), false});
        }
        i = j;
    }
    return out;
}

bool blank(const Tok& t) { return t.text.size() == 1 && (t.text[0] == ' ' || t.text[0] == '\n' || t.text[0] == '\t' || t.text[0] == '\r'); }
bool is_sampler_type(const std::string& w) { return w.find("sampler") == 0 || w.find("usampler") == 0 || w.find("isampler") == 0; }

struct Function {
    std::string name, returns;  // `returns`: everything before its name
    struct Param {
        std::string text, name;
        bool picture = false;
    };
    std::vector<Param> params;
    std::vector<Tok> body;  // from `{` to `}`
    bool takes_picture = false;
};

// One thing said at the top of a shader: a declaration, or a function.
struct Item {
    std::vector<Tok> toks;
    int function = -1;  // which of `functions`, if it is one
};

class Unhanded {
public:
    explicit Unhanded(const std::string& src) {
        const std::vector<Tok> all = tokens_of(src);
        std::size_t at = 0;
        while (at < all.size()) {
            Item item;
            int braces = 0, parens = 0;
            bool is_function = false;
            std::size_t open = 0, last_close = 0;
            std::size_t i = at;
            for (; i < all.size(); ++i) {
                const std::string& t = all[i].text;
                if (t[0] == '#' && braces == 0 && parens == 0 && i == at) {
                    ++i;
                    break;
                }
                if (t == "(") ++parens;
                else if (t == ")") --parens, last_close = i;
                else if (t == "{") {
                    if (braces == 0 && parens == 0) {
                        // (A function's body follows its parameters' `)`.)
                        std::size_t k = i;
                        while (k > at && blank(all[k - 1])) --k;
                        is_function = k > at && all[k - 1].text == ")" && k - 1 == last_close;
                        open = i;
                    }
                    ++braces;
                } else if (t == "}") {
                    --braces;
                    if (braces == 0 && is_function) {
                        ++i;
                        break;
                    }
                } else if (t == ";" && braces == 0 && parens == 0) {
                    ++i;
                    break;
                }
            }
            item.toks.assign(all.begin() + static_cast<std::ptrdiff_t>(at), all.begin() + static_cast<std::ptrdiff_t>(i));
            if (is_function) read_function(item, open - at);
            items_.push_back(std::move(item));
            at = i;
        }
    }

    std::string text() {
        std::string out;
        for (Item& item : items_) {
            if (item.function >= 0 && functions_[static_cast<std::size_t>(item.function)].takes_picture) continue;  // (only its copies are kept)
            std::string before;
            const std::string own = rewritten(item.toks, before);
            out += before;
            out += own;
        }
        return out;
    }

private:
    void read_function(Item& item, std::size_t open) {
        const std::vector<Tok>& t = item.toks;
        // Back from `{`: `)`, its `(`, the name before it.
        std::size_t close = open;
        while (close > 0 && t[close].text != ")") --close;
        std::size_t first = close;
        for (int depth = 0; first > 0; --first) {
            if (t[first].text == ")") ++depth;
            if (t[first].text == "(" && --depth == 0) break;
        }
        std::size_t name = first;
        while (name > 0 && !t[name].word) --name;
        if (!t[name].word || first == 0) return;
        Function f;
        f.name = t[name].text;
        for (std::size_t i = 0; i < name; ++i) f.returns += t[i].text;
        Function::Param p;
        const auto end_param = [&] {
            // (Nothing between the brackets, or `void`: no parameter.)
            if (!p.name.empty() && p.name != "void") f.params.push_back(p), f.takes_picture = f.takes_picture || p.picture;
            p = {};
        };
        int depth = 0;
        for (std::size_t i = first + 1; i < close; ++i) {
            if (t[i].text == "(" || t[i].text == "[") ++depth;
            if (t[i].text == ")" || t[i].text == "]") --depth;
            if (t[i].text == "," && depth == 0) {
                end_param();
                continue;
            }
            p.text += t[i].text;
            if (t[i].word) {
                if (is_sampler_type(t[i].text)) p.picture = true;
                if (depth == 0) p.name = t[i].text;
            }
        }
        end_param();
        f.body.assign(t.begin() + static_cast<std::ptrdiff_t>(open), t.end());
        item.function = static_cast<int>(functions_.size());
        by_name_[f.name] = item.function;
        functions_.push_back(std::move(f));
    }

    // `toks` with every call that hands a picture made a call of that
    // function's copy for that picture; copies not yet written, to `before`.
    std::string rewritten(const std::vector<Tok>& toks, std::string& before) {
        std::string out;
        for (std::size_t i = 0; i < toks.size(); ++i) {
            const auto found = toks[i].word ? by_name_.find(toks[i].text) : by_name_.end();
            if (found == by_name_.end() || !functions_[static_cast<std::size_t>(found->second)].takes_picture) {
                out += toks[i].text;
                continue;
            }
            std::size_t open = i + 1;
            while (open < toks.size() && blank(toks[open])) ++open;
            if (open >= toks.size() || toks[open].text != "(") {
                out += toks[i].text;
                continue;
            }
            // Its arguments, each as its tokens.
            std::vector<std::vector<Tok>> args(1);
            std::size_t close = open + 1;
            for (int depth = 0; close < toks.size(); ++close) {
                const std::string& t = toks[close].text;
                if (t == ")" && depth == 0) break;
                if (t == "(" || t == "[") ++depth;
                if (t == ")" || t == "]") --depth;
                if (t == "," && depth == 0) args.emplace_back();
                else args.back().push_back(toks[close]);
            }
            // (Copied by value: writing a copy may add functions, and move them.)
            const Function f = functions_[static_cast<std::size_t>(found->second)];
            if (args.size() != f.params.size()) {
                out += toks[i].text;
                continue;
            }
            std::string name = f.name, rest;
            std::vector<std::string> pictures;
            for (std::size_t a = 0; a < args.size(); ++a) {
                if (f.params[a].picture) {
                    std::string given;
                    for (const Tok& t : args[a])
                        if (!blank(t)) given += t.text;
                    pictures.push_back(given);
                    name += "__" + given;
                } else {
                    const std::string arg = rewritten(args[a], before);
                    rest += (rest.empty() ? "" : ",") + arg;
                }
            }
            if (!written_.count(name)) {
                written_.insert(name);
                std::vector<Tok> body = f.body;
                std::string params;
                std::size_t which = 0;
                for (const Function::Param& p : f.params) {
                    if (!p.picture) {
                        params += (params.empty() ? "" : ",") + p.text;
                        continue;
                    }
                    for (Tok& t : body)
                        if (t.word && t.text == p.name) t.text = pictures[which];
                    ++which;
                }
                // (What it calls first, then itself.)
                const std::string made = rewritten(body, before);
                before += f.returns + name + "(" + params + ") " + made + "\n";
            }
            out += name + "(" + rest + ")";
            i = close;
        }
        return out;
    }

    std::vector<Item> items_;
    std::vector<Function> functions_;
    std::map<std::string, int> by_name_;
    std::set<std::string> written_;
};

// The stage's text as the preprocessor leaves it: every `#if` settled, every
// macro written out.
bool preprocessed(Stage stage, const std::string& src, std::string& out, std::string& log) {
    glslang::TShader sh(language(stage));
    const char* text = src.c_str();
    sh.setStrings(&text, 1);
    sh.setEnvInput(glslang::EShSourceGlsl, language(stage), glslang::EShClientVulkan, 100);
    sh.setEnvClient(glslang::EShClientVulkan, glslang::EShTargetVulkan_1_1);
    sh.setEnvTarget(glslang::EShTargetSpv, glslang::EShTargetSpv_1_3);
    sh.setEnvInputVulkanRulesRelaxed();
    glslang::TShader::ForbidIncluder none;
    const auto messages = static_cast<EShMessages>(EShMsgSpvRules | EShMsgVulkanRules | EShMsgOnlyPreprocessor);
    if (!sh.preprocess(GetDefaultResources(), 330, ECoreProfile, false, false, messages, &out, none)) {
        log += std::string("preprocess: ") + sh.getInfoLog();
        return false;
    }
    return true;
}

// A stage's GLSL as Tint can take it: GL's hint that depth may be tested
// before the stage runs gone (WGSL has no word for it, and nothing drawn
// depends on it), and no function handed a picture (above).
std::string for_wgsl(Stage stage, std::string src, std::string& log) {
    const std::string hint = "layout(early_fragment_tests) in;";
    for (std::size_t at; (at = src.find(hint)) != std::string::npos;) src.erase(at, hint.size());
    std::string plain;
    if (!preprocessed(stage, src, plain, log)) return src;
    return Unhanded(plain).text();
}

// A stage's SPIR-V made for a game that never sets `names` (Glsl.hpp:
// frozen): wherever one of those uniforms is *compared* - `uCRT > 0.5`,
// `uSkin < 1.5` - it is compared as nothing, so the optimiser can decide
// the comparison and drop what hangs on it. Everywhere else it is still
// read (and is nothing, while the program is drawn with): nothing is
// written into the arithmetic as a constant - WGSL refuses a division by a
// constant zero, a smoothstep between two equal constants, where GLSL
// only ever ran them.
void freeze(std::vector<std::uint32_t>& w, const std::vector<std::string>& names, std::vector<std::string>& took) {
    if (w.size() < 6 || names.empty()) return;
    enum : std::uint32_t { MemberName = 6, TypeInt = 21, TypePointer = 32, Constant = 43, ConstantNull = 46, Function = 54, Variable = 59, Load = 61,
                           AccessChain = 65, InBoundsAccessChain = 66, ConvertSToF = 111, ConvertUToF = 112, VectorShuffle = 79, CompositeExtract = 81 };
    const auto text_at = [&](std::size_t at, std::size_t end) {
        std::string out;
        for (std::size_t i = at; i < end; ++i)
            for (int b = 0; b < 4; ++b) {
                const char c = static_cast<char>((w[i] >> (8 * b)) & 0xFF);
                if (!c) return out;
                out += c;
            }
        return out;
    };
    std::map<std::uint32_t, std::map<std::uint32_t, std::string>> members;  // a struct's, by index
    std::map<std::uint32_t, std::uint32_t> pointee, whole;                   // a pointer type's; an integer constant's value
    std::set<std::uint32_t> whole_types;
    std::uint32_t block = 0, block_type = 0;
    std::size_t first_function = 0;
    for (std::size_t at = 5; at < w.size();) {
        const std::uint32_t op = w[at] & 0xFFFF, n = w[at] >> 16;
        if (!n || at + n > w.size()) return;
        if (op == MemberName) members[w[at + 1]][w[at + 2]] = text_at(at + 3, at + n);
        else if (op == TypeInt) whole_types.insert(w[at + 1]);
        else if (op == TypePointer) pointee[w[at + 1]] = w[at + 3];
        else if (op == Constant && whole_types.count(w[at + 1])) whole[w[at + 2]] = w[at + 3];
        else if (op == Variable && w[at + 3] == 2 /* Uniform */ && members.count(pointee[w[at + 1]])) block = w[at + 2], block_type = pointee[w[at + 1]];
        else if (op == Function && !first_function) first_function = at;
        at += n;
    }
    if (!block || !first_function) return;
    std::set<std::uint32_t> nothing;  // the block's members that are frozen
    for (const auto& [index, name] : members[block_type])
        if (std::find(names.begin(), names.end(), name) != names.end()) {
            nothing.insert(index);
            if (std::find(took.begin(), took.end(), name) == took.end()) took.push_back(name);
        }
    if (nothing.empty()) return;
    std::set<std::uint32_t> pointers;                // to a frozen member (or a part of one)
    std::map<std::uint32_t, std::uint32_t> values;   // read from one: its type
    std::map<std::uint32_t, std::uint32_t> nulls;    // a type's nothing, made here
    std::uint32_t bound = w[3];
    for (std::size_t at = first_function; at < w.size();) {
        const std::uint32_t op = w[at] & 0xFFFF, n = w[at] >> 16;
        if (op == AccessChain || op == InBoundsAccessChain) {
            const auto index = n > 4 ? whole.find(w[at + 4]) : whole.end();
            if (w[at + 3] == block && index != whole.end() && nothing.count(index->second)) pointers.insert(w[at + 2]);
        } else if (op == Load) {
            if (pointers.count(w[at + 3])) values[w[at + 2]] = w[at + 1];
        } else if (op == CompositeExtract || op == ConvertSToF || op == ConvertUToF) {
            if (values.count(w[at + 3])) values[w[at + 2]] = w[at + 1];
        } else if (op == VectorShuffle) {
            if (values.count(w[at + 3]) && values.count(w[at + 4])) values[w[at + 2]] = w[at + 1];
        } else if (op >= 170 && op <= 191 && n == 5) {  // the comparisons, whole numbers' and floats'
            for (std::size_t operand = at + 3; operand <= at + 4; ++operand) {
                const auto v = values.find(w[operand]);
                if (v == values.end()) continue;
                auto made = nulls.find(v->second);
                if (made == nulls.end()) made = nulls.emplace(v->second, bound++).first;
                w[operand] = made->second;
            }
        }
        at += n;
    }
    if (nulls.empty()) return;
    std::vector<std::uint32_t> said;
    for (const auto& [type, id] : nulls) said.insert(said.end(), {(3u << 16) | ConstantNull, type, id});
    w.insert(w.begin() + static_cast<std::ptrdiff_t>(first_function), said.begin(), said.end());
    w[3] = bound;
}

// A stage's SPIR-V with everything that cannot run taken out of it: its
// functions written into their callers, what a constant decides decided,
// what nothing reads gone (SPIRV-Tools' optimiser) - so what Tint and then a
// card's compiler are given is only what the program does.
void optimise(std::vector<std::uint32_t>& words, std::string& log) {
#if defined(SG_SPIRV_OPT)
    spvtools::Optimizer opt(SPV_ENV_VULKAN_1_1);
    std::string said;
    opt.SetMessageConsumer([&](spv_message_level_t level, const char*, const spv_position_t&, const char* message) {
        if (level <= SPV_MSG_ERROR) said += std::string(message) + "\n";
    });
    // (Not the optimiser's own list: that writes every function into every
    // caller, and a scene program's shadows and lamps, called from many
    // places, come out three times the size. What a constant decides,
    // decided; what is then never reached or read, gone; functions kept.)
    opt.RegisterPass(spvtools::CreateEliminateDeadFunctionsPass())
        .RegisterPass(spvtools::CreateDeadBranchElimPass())
        .RegisterPass(spvtools::CreatePrivateToLocalPass())
        .RegisterPass(spvtools::CreateLocalSingleBlockLoadStoreElimPass())
        .RegisterPass(spvtools::CreateLocalSingleStoreElimPass())
        .RegisterPass(spvtools::CreateCCPPass())
        .RegisterPass(spvtools::CreateSimplificationPass())
        .RegisterPass(spvtools::CreateDeadBranchElimPass())
        .RegisterPass(spvtools::CreateBlockMergePass())
        .RegisterPass(spvtools::CreateAggressiveDCEPass())
        .RegisterPass(spvtools::CreateEliminateDeadFunctionsPass())
        .RegisterPass(spvtools::CreateDeadVariableEliminationPass());
    std::vector<std::uint32_t> out;
    spvtools::OptimizerOptions options;
    options.set_run_validator(false);
    if (opt.Run(words.data(), words.size(), &out, options) && !out.empty()) words = std::move(out);
    else log += "optimise: " + (said.empty() ? std::string("it did not run") : said);
#else
    (void)words, (void)log;
#endif
}

// Reads one stage's SPIR-V into `t` (slots merged by name across stages),
// and lays its bindings out as kBlockBinding etc. say.
void reflect(Translated& t, int slot, std::vector<std::uint32_t>& words, std::map<std::string, int>& by_name) {
    spirv_cross::Compiler c(words);
    const auto res = c.get_shader_resources();
    for (const auto& ub : res.uniform_buffers) {
        const auto& type = c.get_type(ub.base_type_id);
        if (c.get_name(ub.base_type_id) != kBlockName && ub.name != kBlockName) {
            t.log += "a named uniform block (" + ub.name + ") is not supported\n";
            continue;
        }
        t.block_size[slot] = static_cast<std::uint32_t>(c.get_declared_struct_size(type));
        patch(words, c, ub.id, kBlockBinding[slot]);
        std::vector<Leaf> leaves;
        flatten(c, type, "", 0, leaves);
        for (const Leaf& l : leaves) {
            auto it = by_name.find(l.name);
            if (it == by_name.end()) {
                it = by_name.emplace(l.name, static_cast<int>(t.uniforms.size())).first;
                UniformSlot u;
                u.name = l.name;
                u.kind = l.kind;
                t.uniforms.push_back(u);
            }
            t.uniforms[static_cast<std::size_t>(it->second)].offset[slot] = l.offset;
        }
    }
    for (const auto& si : res.sampled_images) {
        const auto& type = c.get_type(si.type_id);
        if (!type.array.empty()) {
            t.log += "an array of samplers (" + si.name + ") is not supported\n";
            continue;
        }
        auto found = std::find_if(t.samplers.begin(), t.samplers.end(), [&](const SamplerSlot& s) { return s.name == si.name; });
        if (found == t.samplers.end()) {
            SamplerSlot s;
            s.name = si.name;
            s.kind = sampled_kind(type);
            if (c.get_type(type.image.type).basetype == spirv_cross::SPIRType::UInt) s.kind = Sampled::utex2d;
            s.shadow = type.image.depth;
            s.binding = kFirstSampler + static_cast<int>(t.samplers.size());
            t.samplers.push_back(s);
            found = t.samplers.end() - 1;
        }
        patch(words, c, si.id, found->binding);
    }
    for (const auto& sb : res.storage_buffers) {
        const int b = static_cast<int>(c.get_decoration(sb.id, spv::DecorationBinding));
        if (std::none_of(t.storage.begin(), t.storage.end(), [&](const StorageSlot& s) { return s.binding == b; }))
            t.storage.push_back({b});
        patch(words, c, sb.id, kFirstStorage + b);
    }
    if (!res.separate_images.empty() || !res.separate_samplers.empty() || !res.storage_images.empty())
        t.log += "separate images, samplers or storage images are not supported\n";
    const auto model = c.get_execution_model();
    if (model == spv::ExecutionModelVertex)
        for (const auto& in : res.stage_inputs) {
            if (!c.has_decoration(in.id, spv::DecorationLocation)) continue;
            // (A matrix takes a location a column.)
            const auto& type = c.get_type(in.type_id);
            const std::uint32_t at = c.get_decoration(in.id, spv::DecorationLocation);
            for (std::uint32_t i = 0; i < std::max(type.columns, 1u); ++i) t.inputs |= 1u << (at + i);
        }
    if (model == spv::ExecutionModelFragment)
        for (const auto& out : res.stage_outputs) {
            const auto& type = c.get_type(out.type_id);
            const std::uint32_t at = c.get_decoration(out.id, spv::DecorationLocation);
            const std::uint32_t n = type.array.empty() ? 1 : type.array[0];
            for (std::uint32_t i = 0; i < n; ++i) t.outputs |= 1u << (at + i);
        }
    if (model == spv::ExecutionModelGLCompute)
        for (int i = 0; i < 3; ++i) t.local_size[i] = static_cast<int>(c.get_execution_mode_argument(spv::ExecutionModeLocalSize, static_cast<std::uint32_t>(i)));
}

// The fragment stage's inputs at the locations the vertex stage writes them
// to, matched by name, as GL links them (each stage was laid out alone).
void match_varyings(std::vector<std::uint32_t>& vs, std::vector<std::uint32_t>& fs, std::string& log) {
    spirv_cross::Compiler v(vs), f(fs);
    std::map<std::string, std::uint32_t> written;
    for (const auto& out : v.get_shader_resources().stage_outputs)
        if (v.has_decoration(out.id, spv::DecorationLocation)) written[out.name] = v.get_decoration(out.id, spv::DecorationLocation);
    for (const auto& in : f.get_shader_resources().stage_inputs) {
        auto it = written.find(in.name);
        if (it == written.end()) {
            log += "the fragment stage reads " + in.name + ", which the vertex stage does not write\n";
            continue;
        }
        std::uint32_t at = 0;
        if (f.get_binary_offset_for_decoration(in.id, spv::DecorationLocation, at)) fs[at] = it->second;
    }
}

std::vector<std::uint32_t> to_spirv(const glslang::TProgram& p, EShLanguage lang) {
    std::vector<std::uint32_t> words;
    glslang::SpvOptions o;
    o.disableOptimizer = true;
    glslang::GlslangToSpv(*p.getIntermediate(lang), words, &o);
    return words;
}

// Samplers bound in the order of their names, the same in every stage.
void name_samplers(Translated& t) {
    for (std::size_t i = 0; i < t.samplers.size(); ++i) {
        UniformSlot u;
        u.name = t.samplers[i].name;
        u.kind = UniformSlot::image;
        u.sampler = static_cast<int>(i);
        t.uniforms.push_back(u);
    }
}

// A struct's body (its lines between the braces) in generated HLSL, and where.
bool struct_body(const std::string& src, const std::string& name, std::size_t& from, std::size_t& to) {
    const std::size_t at = src.find("struct " + name + "\n{\n");
    if (at == std::string::npos) return false;
    from = at + name.size() + 10;
    to = src.find("};", from);
    return to != std::string::npos;
}

}  // namespace

// The pixel stage's inputs declared as the vertex stage's outputs are, one
// for one, in the same order: DXIL links the two by where each lies, not by
// name. (Its own system values - which face, which sample - after them.)
std::string match_signature(const std::string& vs, const std::string& ps) {
    std::size_t vf, vt, pf, pt;
    if (!struct_body(vs, "SPIRV_Cross_Output", vf, vt) || !struct_body(ps, "SPIRV_Cross_Input", pf, pt)) return ps;
    std::string body = vs.substr(vf, vt - vf);
    const std::string position = "gl_Position : SV_Position";
    if (const std::size_t at = body.find(position); at != std::string::npos) body.replace(at, position.size(), "gl_FragCoord : SV_Position");
    const std::string own = ps.substr(pf, pt - pf);
    std::size_t line = 0;
    while (line < own.size()) {
        const std::size_t end = own.find('\n', line);
        const std::string l = own.substr(line, end == std::string::npos ? std::string::npos : end - line + 1);
        if (l.find(": SV_") != std::string::npos && l.find("SV_Position") == std::string::npos && l.find("SV_ClipDistance") == std::string::npos)
            body += l;
        if (end == std::string::npos) break;
        line = end + 1;
    }
    return ps.substr(0, pf) + body + ps.substr(pt);
}

std::string check(Stage stage, const char* src) {
    start_glslang();
    std::string log;
    parse(stage, stage == Stage::vertex ? wrap_vertex(src) : std::string(src), log);
    return log;
}

Translated translate(const char* vs, const char* fs, Language to, const std::vector<std::string>* frozen) {
    start_glslang();
    Translated t;
    const bool hlsl = to == Language::hlsl, wgsl = to == Language::wgsl;
    for_wgsl_ = wgsl;
    const std::string vsrc = wgsl ? for_wgsl(Stage::vertex, wrap_vertex(vs), t.log) : wrap_vertex(vs);
    const std::string fsrc = wgsl ? for_wgsl(Stage::fragment, fs, t.log) : std::string(fs);
    auto v = parse(Stage::vertex, vsrc, t.log);
    auto f = parse(Stage::fragment, fsrc, t.log);
    if (!v || !f) return t;
    glslang::TProgram p;
    p.addShader(v.get());
    p.addShader(f.get());
    const auto messages = static_cast<EShMessages>(EShMsgSpvRules | EShMsgVulkanRules);
    if (!p.link(messages) || !p.mapIO()) {
        t.log = std::string("link: ") + p.getInfoLog();
        return t;
    }
    t.spirv[0] = to_spirv(p, EShLangVertex);
    t.spirv[1] = to_spirv(p, EShLangFragment);
    match_varyings(t.spirv[0], t.spirv[1], t.log);
    if (wgsl && frozen) freeze(t.spirv[0], *frozen, t.frozen), freeze(t.spirv[1], *frozen, t.frozen);
    if (wgsl) optimise(t.spirv[0], t.log), optimise(t.spirv[1], t.log);
    std::map<std::string, int> by_name;
    reflect(t, 0, t.spirv[0], by_name);
    reflect(t, 1, t.spirv[1], by_name);
    name_samplers(t);
    if (!t.ok()) return t;
    if (hlsl) {
        for (int s = 0; s < 2; ++s) t.hlsl[s] = to_hlsl(t.spirv[s], t.log);
        t.hlsl[1] = match_signature(t.hlsl[0], t.hlsl[1]);
    }
    if (wgsl)
        for (int s = 0; s < 2; ++s) t.wgsl[s] = to_wgsl(t.spirv[s], s, t);
    return t;
}

Translated translate_compute(const char* cs, Language to) {
    start_glslang();
    Translated t;
    const bool hlsl = to == Language::hlsl;
    for_wgsl_ = to == Language::wgsl;
    t.compute = true;
    auto c = parse(Stage::compute, cs, t.log);
    if (!c) return t;
    glslang::TProgram p;
    p.addShader(c.get());
    const auto messages = static_cast<EShMessages>(EShMsgSpvRules | EShMsgVulkanRules);
    if (!p.link(messages) || !p.mapIO()) {
        t.log = std::string("link: ") + p.getInfoLog();
        return t;
    }
    t.spirv[0] = to_spirv(p, EShLangCompute);
    std::map<std::string, int> by_name;
    reflect(t, 0, t.spirv[0], by_name);
    name_samplers(t);
    if (t.ok() && hlsl) t.hlsl[0] = to_hlsl(t.spirv[0], t.log);
    if (t.ok() && to == Language::wgsl) t.wgsl[0] = to_wgsl(t.spirv[0], 0, t);
    return t;
}

}  // namespace sg::gl::native
