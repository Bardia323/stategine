cmake_minimum_required(VERSION 3.16)

# The version lives in one header; read it rather than repeat it.
file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/include/sg/Version.hpp" _sg_version_line
     REGEX "^#define SG_VERSION_STRING ")
string(REGEX REPLACE "^#define SG_VERSION_STRING \"([^\"]+)\".*" "\\1" _sg_version
       "${_sg_version_line}")
project(stategine VERSION ${_sg_version} LANGUAGES CXX)
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/lib")
# A file compiled before, with the same text and flags, is not compiled again
# (ccache, where there is one). A project that pulls the engine in decides
# for itself; built on its own, the engine uses it if it is there.
option(SG_CCACHE "Compile through ccache when it is installed (top level only)" ON)
if(CMAKE_SOURCE_DIR STREQUAL PROJECT_SOURCE_DIR AND SG_CCACHE AND NOT CMAKE_CXX_COMPILER_LAUNCHER)
  find_program(SG_CCACHE_PROGRAM ccache)
  if(SG_CCACHE_PROGRAM)
    set(CMAKE_CXX_COMPILER_LAUNCHER "${SG_CCACHE_PROGRAM}")
    set(CMAKE_C_COMPILER_LAUNCHER "${SG_CCACHE_PROGRAM}")
  endif()
endif()
# Faster native builds: use a fast linker (mold > lld > gold) and -pipe when available.
option(SG_FAST_LINK "Use mold/lld/gold when available on ELF platforms" ON)
set(_sg_fast_link_flag "")
if(SG_FAST_LINK AND UNIX AND NOT APPLE AND NOT EMSCRIPTEN AND NOT WIN32)
  foreach(_sg_ld IN ITEMS mold lld gold)
    find_program(_sg_ld_${_sg_ld} NAMES "ld.${_sg_ld}")
    if(_sg_ld_${_sg_ld})
      set(_sg_fast_link_flag "-fuse-ld=${_sg_ld}")
      add_link_options("${_sg_fast_link_flag}")
      break()
    endif()
  endforeach()
endif()
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang" AND NOT WIN32)
  add_compile_options(-pipe)
endif()
# Precompiled STL headers for engine libraries (cuts C++ parse time by 35-50%).
option(SG_PCH "Use precompiled standard headers for engine libraries" ON)
set(_sg_pch_headers <algorithm> <array> <cmath> <cstdint> <functional> <memory> <optional> <sstream> <string> <unordered_map> <utility> <variant> <vector>)

# Built on its own, stategine builds its examples and tests. Pulled into a
# project (FetchContent, add_subdirectory), it is only a library: no demos, no
# GLFW download, no flags forced onto the project's own code.
if(CMAKE_SOURCE_DIR STREQUAL PROJECT_SOURCE_DIR)
  set(SG_TOP_LEVEL ON)
else()
  set(SG_TOP_LEVEL OFF)
endif()

option(SG_BUILD_EXAMPLES "Build the examples and demos" ${SG_TOP_LEVEL})
option(SG_BUILD_TESTS "Build the tests, law checks and compile-fail cases" ${SG_TOP_LEVEL})
option(SG_BUILD_GL "Build the OpenGL room example (downloads GLFW)" ${SG_TOP_LEVEL})
option(SG_BUILD_NET_BENCH "Build the standalone networking benchmark" OFF)
if(EMSCRIPTEN)
  # Driver probing is native only; validation and rollback retain exceptions -
  # WebAssembly's own (-fwasm-exceptions): JavaScript's way puts every call that
  # may throw through a trampoline into JS and back, half a frame's plan's cost.
  set(SG_BUILD_GL OFF)
  add_compile_options(-fwasm-exceptions)
  add_link_options(-fwasm-exceptions -sALLOW_MEMORY_GROWTH=1 -sEXIT_RUNTIME=1)
endif()

# --- the library ---------------------------------------------------------------
# A header says what a thing is; its .cpp, what it does. Each .cpp is
# compiled once, on its own and all at once, and the linker brings them
# together: a changed body recompiles its own file, not every file that
# includes its header.
file(GLOB _sg_sources CONFIGURE_DEPENDS
     ${CMAKE_CURRENT_SOURCE_DIR}/src/core/*.cpp ${CMAKE_CURRENT_SOURCE_DIR}/src/algebra/*.cpp
     ${CMAKE_CURRENT_SOURCE_DIR}/src/domains/*.cpp ${CMAKE_CURRENT_SOURCE_DIR}/src/domains/modeler/*.cpp
     ${CMAKE_CURRENT_SOURCE_DIR}/src/domains/terrain/*.cpp
     ${CMAKE_CURRENT_SOURCE_DIR}/src/physics/*.cpp
     ${CMAKE_CURRENT_SOURCE_DIR}/src/spatial/*.cpp)
add_library(stategine STATIC ${_sg_sources})
add_library(stategine::stategine ALIAS stategine)
target_include_directories(stategine PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_compile_features(stategine PUBLIC cxx_std_17)
if(_sg_fast_link_flag)
  target_link_options(stategine INTERFACE "${_sg_fast_link_flag}")
endif()
if(SG_PCH)
  target_precompile_headers(stategine PRIVATE ${_sg_pch_headers})
endif()
if(EMSCRIPTEN)
  # (A program built on it throws as it does: WebAssembly's own exceptions.)
  target_compile_options(stategine PUBLIC -fwasm-exceptions)
  target_link_options(stategine PUBLIC -fwasm-exceptions)
endif()
# Learned models (MotionBricks' motion): ONNX Runtime, opened at run time.
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/onnxruntime.cmake)
set(SG_MOTIONBRICKS_MODEL "" CACHE FILEPATH "MotionBricks' SOMA model (.onnx) a program opens when it says none (SG_MOTIONBRICKS over it)")
if(SG_MOTIONBRICKS_MODEL)
  target_compile_definitions(stategine PRIVATE "SG_MOTIONBRICKS_MODEL=\"${SG_MOTIONBRICKS_MODEL}\"")
endif()
# The modeller's meshes are kept on disk by what made them (sg/core/Cache.hpp):
# the recipe, and this - the code that turns a recipe into a mesh.
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/StategineDigest.cmake)
file(GLOB _sg_modeler_code CONFIGURE_DEPENDS
     ${CMAKE_CURRENT_SOURCE_DIR}/src/domains/modeler/*.cpp ${CMAKE_CURRENT_SOURCE_DIR}/src/domains/modeler/*.hpp
     ${CMAKE_CURRENT_SOURCE_DIR}/src/domains/Shapes.cpp ${CMAKE_CURRENT_SOURCE_DIR}/include/sg/domains/Modeler.hpp
     ${CMAKE_CURRENT_SOURCE_DIR}/include/sg/domains/Shapes.hpp ${CMAKE_CURRENT_SOURCE_DIR}/include/sg/spatial/*.hpp
     ${CMAKE_CURRENT_SOURCE_DIR}/src/spatial/*.cpp)
list(SORT _sg_modeler_code)
stategine_code_digest(stategine SG_MODELER_CODE ${_sg_modeler_code})
# And a terrain's land, by its recipe and the code that makes it.
file(GLOB _sg_terrain_code CONFIGURE_DEPENDS
     ${CMAKE_CURRENT_SOURCE_DIR}/src/domains/terrain/*.cpp ${CMAKE_CURRENT_SOURCE_DIR}/src/domains/terrain/*.hpp
     ${CMAKE_CURRENT_SOURCE_DIR}/include/sg/domains/Terrain.hpp)
list(SORT _sg_terrain_code)
stategine_code_digest(stategine SG_TERRAIN_CODE ${_sg_terrain_code})
# And a being's clips read from glTF, their keys reduced, by the code that reads them.
stategine_code_digest(stategine SG_BEING_CLIP_CODE ${CMAKE_CURRENT_SOURCE_DIR}/src/domains/BeingGltf.cpp)
# And a texture's pictures, by its settings, its files and the code that paints them.
stategine_code_digest(stategine SG_TEXTURE_CODE ${CMAKE_CURRENT_SOURCE_DIR}/src/domains/Texture.cpp
                      ${CMAKE_CURRENT_SOURCE_DIR}/include/sg/domains/Texture.hpp)
# And a ground's maps, by its material, its params and the code that makes them.
stategine_code_digest(stategine SG_GROUNDS_CODE ${CMAKE_CURRENT_SOURCE_DIR}/src/domains/Grounds.cpp
                      ${CMAKE_CURRENT_SOURCE_DIR}/src/domains/Distribution.cpp)

# Derived networking machinery above core. The network is an ordinary State;
# no transport or reconciliation capability is added to the engine.
add_library(stategine_net STATIC src/net/Cellular.cpp src/net/Reconcile.cpp src/net/CpuBackend.cpp
    src/net/Partition.cpp src/net/Exchange.cpp src/net/Distributed.cpp src/net/Placement.cpp src/net/Transport.cpp src/net/IceSession.cpp
    src/net/Canonical.cpp src/net/Integrity.cpp src/net/Epoch.cpp src/net/Verify.cpp src/net/Agreement.cpp src/net/Protocol.cpp src/net/Prediction.cpp)
add_library(stategine::net ALIAS stategine_net)
target_link_libraries(stategine_net PUBLIC stategine)
if(SG_PCH)
  target_precompile_headers(stategine_net PRIVATE ${_sg_pch_headers})
endif()
include(cmake/network_integrity.cmake)
include(cmake/network_gpu.cmake)

# Drawing (sg/gl, sg/render): a library of its own on top, for what shows a
# world. It needs no window: GL is loaded through the window's own
# glfwGetProcAddress, and sg/gl/Window.hpp - GLFW's - stays a header.
file(GLOB _sg_render_sources CONFIGURE_DEPENDS
     ${CMAKE_CURRENT_SOURCE_DIR}/src/render/*.cpp)
add_library(stategine_render STATIC ${_sg_render_sources})
add_library(stategine::render ALIAS stategine_render)
target_link_libraries(stategine_render PUBLIC stategine)
if(SG_PCH)
  target_precompile_headers(stategine_render PRIVATE ${_sg_pch_headers})
endif()
# A picture packed for the card (sg/render/Pack.hpp) is kept on disk by its
# pixels and by this - the code that packs it.
stategine_code_digest(stategine_render SG_PACK_CODE ${CMAKE_CURRENT_SOURCE_DIR}/src/render/Pack.cpp
                      ${CMAKE_CURRENT_SOURCE_DIR}/include/sg/render/Pack.hpp)
# What a look is made of that calls nothing on the card: the styles
# (sg/gl/Style.hpp) and the shaders' GLSL, kept as text. Built for every
# target, the browser's too, so a game's looks build wherever the game does
# (a browser draws them with its own WGSL twins: docs/browser.md).
set(_sg_looks_sources ${CMAKE_CURRENT_SOURCE_DIR}/src/gl/Style.cpp ${CMAKE_CURRENT_SOURCE_DIR}/src/gl/Shaders.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/gl/LensShaders.cpp)
add_library(stategine_looks STATIC ${_sg_looks_sources})
add_library(stategine::looks ALIAS stategine_looks)
target_link_libraries(stategine_looks PUBLIC stategine)
# The GL renderer: native, and in a browser on WebGL 2 (cmake/webgl.cmake).
if(TRUE)
  file(GLOB _sg_gl_sources CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/gl/*.cpp
       ${CMAKE_CURRENT_SOURCE_DIR}/src/gl/trace/*.cpp)  # rays traced through the world (docs/trace.md)
  list(REMOVE_ITEM _sg_gl_sources ${_sg_looks_sources})
  add_library(stategine_gl STATIC ${_sg_gl_sources})
  add_library(stategine::gl ALIAS stategine_gl)
  target_link_libraries(stategine_gl PUBLIC stategine_render stategine_looks)
  if(SG_PCH)
    target_precompile_headers(stategine_gl PRIVATE ${_sg_pch_headers})
  endif()
  # A room's light probes baked are kept on disk by the room and by this - the
  # code that bakes them and draws what they are baked from.
  stategine_code_digest(stategine_gl SG_PROBE_CODE ${CMAKE_CURRENT_SOURCE_DIR}/src/gl/Probes.cpp
                        ${CMAKE_CURRENT_SOURCE_DIR}/src/gl/World.cpp ${CMAKE_CURRENT_SOURCE_DIR}/src/gl/WorldBatches.cpp
                        ${CMAKE_CURRENT_SOURCE_DIR}/src/gl/WorldDraw.cpp ${CMAKE_CURRENT_SOURCE_DIR}/src/gl/WorldHash.hpp
                        ${CMAKE_CURRENT_SOURCE_DIR}/src/gl/WorldLights.cpp ${CMAKE_CURRENT_SOURCE_DIR}/src/gl/WorldLooks.cpp
                        ${CMAKE_CURRENT_SOURCE_DIR}/src/gl/WorldCascades.cpp
                        ${CMAKE_CURRENT_SOURCE_DIR}/src/gl/WorldPost.cpp ${CMAKE_CURRENT_SOURCE_DIR}/src/gl/WorldShadows.cpp
                        ${CMAKE_CURRENT_SOURCE_DIR}/src/gl/WorldShapes.cpp ${CMAKE_CURRENT_SOURCE_DIR}/src/gl/WorldTargets.cpp
                        ${CMAKE_CURRENT_SOURCE_DIR}/src/gl/WorldThings.cpp ${CMAKE_CURRENT_SOURCE_DIR}/src/gl/WorldViews.cpp
                        ${CMAKE_CURRENT_SOURCE_DIR}/src/gl/Shaders.cpp ${CMAKE_CURRENT_SOURCE_DIR}/src/domains/Probe.cpp)
endif()
# Vulkan and D3D12 behind the same calls (opt in: SG_NATIVE_GPU).
include(cmake/native_gpu.cmake)
# ... by WebGPU: a browser's own, and its twin on a desktop (SG_WEBGPU).
include(cmake/webgpu.cmake)
# ... and the same calls answered by a browser's WebGL 2 (SG_WEBGL).
include(cmake/webgl.cmake)

# Sound (sg/audio): a library of its own on top, as drawing is. A mixer that
# reads the states - what each thing sounds as, each place's sound look, the
# curves - and owns only voices, filters and reverbs. No sound device: the
# program hands it one (the lab's miniaudio) and asks it for samples.
file(GLOB _sg_audio_sources CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/audio/*.cpp)
add_library(stategine_audio STATIC ${_sg_audio_sources})
add_library(stategine::audio ALIAS stategine_audio)
target_link_libraries(stategine_audio PUBLIC stategine)

# Pictures (sg/pictures): a picture file read as pixels, for a program to
# hand the engine (Texture::set_reader) - the engine reads no image format of
# its own. Beside it, knowing nothing of states: PNG, JPEG, TGA, BMP and PNM
# by stb_image (third_party/stb, public domain or MIT; its commit in COMMIT).
add_library(stategine_pictures STATIC ${CMAKE_CURRENT_SOURCE_DIR}/src/pictures/Pictures.cpp)
add_library(stategine::pictures ALIAS stategine_pictures)
target_include_directories(stategine_pictures PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include
                           PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/third_party/stb)

# A game's modules, built the same way: stategine_module(), and
# stategine_check_modules() to hold them to it.
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/StategineModules.cmake)

# Opt-in extras, for projects that want what the engine's own targets use.
#   stategine::warnings        -Wall -Wextra, or /W4
#   stategine::static_runtime  MinGW: link the runtime in, so binaries run
#                              outside the toolchain shell (no-op elsewhere)
add_library(stategine_warnings INTERFACE)
add_library(stategine::warnings ALIAS stategine_warnings)
target_compile_options(stategine_warnings INTERFACE
                       $<IF:$<CXX_COMPILER_ID:MSVC>,/W4,-Wall -Wextra>)

add_library(stategine_static_runtime INTERFACE)
add_library(stategine::static_runtime ALIAS stategine_static_runtime)
if(MINGW)
  target_link_options(stategine_static_runtime INTERFACE -static-libgcc -static-libstdc++
                      -static -lpthread)
endif()

# Everything this repository builds for itself uses both.
# The GPU backends of the algebra (include/sg/gpu): each built in where its
# toolchain is found, and nothing otherwise - every backend then runs on the
# CPU, and says it is not here.
add_library(stategine_gpu INTERFACE)
add_library(stategine::gpu ALIAS stategine_gpu)
include(cmake/gpu.cmake OPTIONAL)

add_library(stategine_dev INTERFACE)
target_link_libraries(stategine_dev INTERFACE stategine stategine_render stategine_warnings
                      stategine_static_runtime)
if(TARGET stategine_gl AND NOT EMSCRIPTEN)  # (the browser's tests draw nothing)
  target_link_libraries(stategine_dev INTERFACE stategine_gl)
endif()

# The DSL (sg/dsl): a notation for the construction the engine already has, and
# its compiler, sgc. The library reads a source, holds it to the ontology and
# lowers it to a Plan of the engine's own calls; sgc writes them as C++, and
# `apply` makes them on a live graph (a world rewriting itself by graph.edit).
# There is no runtime here: the one that runs the result is the engine.
option(SG_BUILD_DSL "Build the DSL compiler (sgc) and its library" ON)
if(CMAKE_CROSSCOMPILING)
  set(_sg_build_sgc OFF)
else()
  set(_sg_build_sgc ON)
endif()
option(SG_BUILD_SGC "Build the native host DSL executable" ${_sg_build_sgc})
set(STATEGINE_SGC_EXECUTABLE "" CACHE FILEPATH "Native sgc used when cross compiling")
if(SG_BUILD_DSL)
  file(GLOB _sg_dsl_sources CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/dsl/*.cpp)
  add_library(stategine_dsl STATIC ${_sg_dsl_sources})
  add_library(stategine::dsl ALIAS stategine_dsl)
  target_link_libraries(stategine_dsl PUBLIC stategine)
  if(SG_BUILD_SGC)
    if(CMAKE_CROSSCOMPILING)
      message(FATAL_ERROR "sgc is a host tool: disable SG_BUILD_SGC and supply STATEGINE_SGC_EXECUTABLE")
    endif()
    add_executable(sgc tools/sgc.cpp)
    target_link_libraries(sgc PRIVATE stategine_dsl stategine_warnings stategine_static_runtime)
  elseif(STATEGINE_SGC_EXECUTABLE AND EXISTS "${STATEGINE_SGC_EXECUTABLE}")
    add_executable(sgc IMPORTED GLOBAL)
    set_target_properties(sgc PROPERTIES IMPORTED_LOCATION "${STATEGINE_SGC_EXECUTABLE}")
  elseif(SG_BUILD_TESTS OR SG_BUILD_EXAMPLES)
    message(FATAL_ERROR "Supply an existing native STATEGINE_SGC_EXECUTABLE")
  endif()
  include(cmake/StategineDsl.cmake)
endif()

# sgmodel: a recipe in, a picture of it (and its mesh) out - for whoever writes
# recipes to look at what they made.
if(NOT CMAKE_CROSSCOMPILING)
  add_executable(sgmodel tools/sgmodel.cpp)
  target_link_libraries(sgmodel PRIVATE stategine stategine_warnings stategine_static_runtime)
  # sgterrain: a terrain recipe in, a picture of the land (and its mesh) out.
  add_executable(sgterrain tools/sgterrain.cpp)
  target_link_libraries(sgterrain PRIVATE stategine stategine_warnings stategine_static_runtime)
endif()

if(SG_BUILD_EXAMPLES)
  add_executable(sg_demo examples/demo.cpp)
  target_link_libraries(sg_demo PRIVATE stategine_dev)

  add_executable(sg_room examples/room.cpp)
  target_link_libraries(sg_room PRIVATE stategine_dev)
endif()

# --- the OpenGL example (GLFW fetched on demand) -----------------------------
if(SG_BUILD_EXAMPLES AND SG_BUILD_GL)
  include(FetchContent)
  set(GLFW_BUILD_DOCS OFF CACHE BOOL "" FORCE)
  set(GLFW_BUILD_TESTS OFF CACHE BOOL "" FORCE)
  set(GLFW_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
  FetchContent_Declare(
    glfw
    GIT_REPOSITORY https://github.com/glfw/glfw.git
    GIT_TAG 3.4
    GIT_SHALLOW TRUE)
  FetchContent_MakeAvailable(glfw)

  # sgland: a terrain recipe drawn by the renderer itself, as a game would.
  add_executable(sgland tools/sgland.cpp)
  target_link_libraries(sgland PRIVATE stategine_dev glfw)
  if(WIN32)
    target_link_libraries(sgland PRIVATE opengl32)
  endif()

  # sgmat: a material on a stage that never moves, beside grey, chrome and
  # colour references, by the renderer itself (docs/materials.md).
  if(SG_BUILD_DSL)
    add_executable(sgmat tools/sgmat.cpp)
    target_link_libraries(sgmat PRIVATE stategine_dev stategine_dsl stategine_pictures glfw)
    stategine_compile_dsl(sgmat NAME sgmat SOURCES tools/sgmat.sg)
    stategine_compile_dsl(sgmat NAME sgmat_worn SOURCES tools/sgmat_worn.sg)
    if(WIN32)
      target_link_libraries(sgmat PRIVATE opengl32)
    endif()
    # The stage holds its laws and draws a worn texture under every preset
    # with nothing to report (sgmat exits 2 on any `!` problem).
    if(SG_BUILD_TESTS)
      add_test(NAME sgmat COMMAND sgmat ${CMAKE_SOURCE_DIR}/tools/materials/rusted_steel.mat --preset all
               -o ${CMAKE_BINARY_DIR}/out/sgmat/test.sheet.png -w 320 -h 180)
    endif()
  endif()
  add_executable(sg_room3d examples/room3d.cpp)
  target_link_libraries(sg_room3d PRIVATE stategine_dev glfw)
  if(WIN32)
    target_link_libraries(sg_room3d PRIVATE opengl32)
  endif()

  # Looks against a real GL context: broken shaders are named, fall back to
  # the built-ins, and anything prepare() did not see is counted as late.
  # Needs a display, so it only exists alongside the GL example.
  if(SG_BUILD_TESTS)
    add_executable(sg_looks_gl tests/looks_gl.cpp)
    target_link_libraries(sg_looks_gl PRIVATE stategine_dev glfw)
    if(WIN32)
      target_link_libraries(sg_looks_gl PRIVATE opengl32)
    endif()
    add_test(NAME sg_looks_gl COMMAND sg_looks_gl)

    # Light through a doorway: a lamp in one room lights the floor of the
    # room glued to it, through the opening only.
    if(SG_BUILD_DSL)
    add_executable(sg_doorway_light_gl tests/doorway_light_gl.cpp)
    target_link_libraries(sg_doorway_light_gl PRIVATE stategine_dev glfw)
    target_link_libraries(sg_doorway_light_gl PRIVATE stategine_dsl)
    stategine_compile_dsl(sg_doorway_light_gl NAME doorway_light SOURCES tests/dsl/doorway_light.sg)
    if(WIN32)
      target_link_libraries(sg_doorway_light_gl PRIVATE opengl32)
    endif()
    add_test(NAME sg_doorway_light_gl COMMAND sg_doorway_light_gl)

    # Views two doorways on, and a mirror seen through a doorway: the far room's lit air, and the eye's room in the mirror.
    add_executable(sg_deep_views_gl tests/deep_views_gl.cpp)
    target_link_libraries(sg_deep_views_gl PRIVATE stategine_dev glfw)
    target_link_libraries(sg_deep_views_gl PRIVATE stategine_dsl)
    stategine_compile_dsl(sg_deep_views_gl NAME deep_views SOURCES tests/dsl/deep_views.sg)
    if(WIN32)
      target_link_libraries(sg_deep_views_gl PRIVATE opengl32)
    endif()
    add_test(NAME sg_deep_views_gl COMMAND sg_deep_views_gl)
    endif()

    # Every crossing one picture: rooms glued every way, walked and seen.
    add_executable(sg_crossings_gl tests/crossings_gl.cpp)
    target_link_libraries(sg_crossings_gl PRIVATE stategine_dev glfw)
    if(WIN32)
      target_link_libraries(sg_crossings_gl PRIVATE opengl32)
    endif()
    add_test(NAME sg_crossings_gl COMMAND sg_crossings_gl)

    # Things of one shape drawn in one call: the same picture, far fewer calls.
    add_executable(sg_instancing_gl tests/instancing_gl.cpp)
    target_link_libraries(sg_instancing_gl PRIVATE stategine_dev glfw)
    if(WIN32)
      target_link_libraries(sg_instancing_gl PRIVATE opengl32)
    endif()
    add_test(NAME sg_instancing_gl COMMAND sg_instancing_gl)

    # Drawn at fewer pixels and made whole over frames (render_scale): the same picture, for less.
    add_executable(sg_upscale_gl tests/upscale_gl.cpp)
    target_link_libraries(sg_upscale_gl PRIVATE stategine_dev glfw)
    if(WIN32)
      target_link_libraries(sg_upscale_gl PRIVATE opengl32)
    endif()
    add_test(NAME sg_upscale_gl COMMAND sg_upscale_gl)

    # Work on the card's own: a compute program's writes read back, and drawn as the draws it says.
    add_executable(sg_compute_gl tests/compute_gl.cpp)
    target_link_libraries(sg_compute_gl PRIVATE stategine_dev glfw)
    if(WIN32)
      target_link_libraries(sg_compute_gl PRIVATE opengl32)
    endif()
    add_test(NAME sg_compute_gl COMMAND sg_compute_gl)

    # A packed picture, read by a real card exactly as it is decoded here.
    add_executable(sg_pack_gl tests/pack_gl.cpp)
    target_link_libraries(sg_pack_gl PRIVATE stategine_dev glfw)
    if(WIN32)
      target_link_libraries(sg_pack_gl PRIVATE opengl32)
    endif()
    add_test(NAME sg_pack_gl COMMAND sg_pack_gl)

    # What is not seen is not drawn: shadow maps hold what their lamp sees, and specks are left out.
    add_executable(sg_culling_gl tests/culling_gl.cpp)
    target_link_libraries(sg_culling_gl PRIVATE stategine_dev glfw)
    if(WIN32)
      target_link_libraries(sg_culling_gl PRIVATE opengl32)
    endif()
    add_test(NAME sg_culling_gl COMMAND sg_culling_gl)

    # The card's own clock: each stage of a frame as the card spent it, read late, never waited for.
    add_executable(sg_card_gl tests/card_gl.cpp)
    target_link_libraries(sg_card_gl PRIVATE stategine_dev glfw)
    if(WIN32)
      target_link_libraries(sg_card_gl PRIVATE opengl32)
    endif()
    add_test(NAME sg_card_gl COMMAND sg_card_gl)

    # Each part of a view asks only the lamps whose range reaches it: the same picture, less of the card's time.
    add_executable(sg_lamps_gl tests/lamps_gl.cpp)
    target_link_libraries(sg_lamps_gl PRIVATE stategine_dev glfw)
    if(WIN32)
      target_link_libraries(sg_lamps_gl PRIVATE opengl32)
    endif()
    add_test(NAME sg_lamps_gl COMMAND sg_lamps_gl)
    add_executable(sg_ao_gl tests/ao_gl.cpp)
    target_link_libraries(sg_ao_gl PRIVATE stategine_dev glfw)
    if(WIN32)
      target_link_libraries(sg_ao_gl PRIVATE opengl32)
    endif()
    add_test(NAME sg_ao_gl COMMAND sg_ao_gl)

    # A look's sky as a planet's: blue at noon, red low towards a setting sun, far things seen through its air; nothing of it unless the look says.
    add_executable(sg_sky_gl tests/sky_gl.cpp)
    target_link_libraries(sg_sky_gl PRIVATE stategine_dev glfw)
    if(WIN32)
      target_link_libraries(sg_sky_gl PRIVATE opengl32)
    endif()
    add_test(NAME sg_sky_gl COMMAND sg_sky_gl)

    # Light traced along rays (docs/trace.md): nothing of it unless a look says; the sun's shadow traced and its maps not laid; a thing that says trace 0 not met.
    add_executable(sg_trace_gl tests/trace_gl.cpp)
    target_link_libraries(sg_trace_gl PRIVATE stategine_dev glfw)
    if(WIN32)
      target_link_libraries(sg_trace_gl PRIVATE opengl32)
    endif()
    add_test(NAME sg_trace_gl COMMAND sg_trace_gl)

    # The light from all round traced (trace.gi): nothing of it unless a look says; the ceiling over a sunlit floor lit by it, a red wall's colour on the floor, a box's foot darker.
    if(SG_BUILD_DSL)
      add_executable(sg_gi_gl tests/gi_gl.cpp)
      target_link_libraries(sg_gi_gl PRIVATE stategine_dev glfw stategine_dsl)
      stategine_compile_dsl(sg_gi_gl NAME gi SOURCES tests/dsl/gi.sg)
      if(WIN32)
        target_link_libraries(sg_gi_gl PRIVATE opengl32)
      endif()
      add_test(NAME sg_gi_gl COMMAND sg_gi_gl)
    endif()

    # The eye's lens (README *The lens*): nothing new unless a camera says; a thin lens's depth of field (sharp at the focus, the rest by its circle of confusion, lamps as discs); a shutter's motion blur by how far things went while it was open.
    # How each pixel of the eye's view moved (GLWorldView::set_motion, DLSS's motion vectors): nothing still, the jitter none; a thing going sideways as far as it went; a turn of the eye as the picture moved.
    add_executable(sg_motion_gl tests/motion_gl.cpp)
    target_link_libraries(sg_motion_gl PRIVATE stategine_dev glfw)
    if(WIN32)
      target_link_libraries(sg_motion_gl PRIVATE opengl32)
    endif()
    add_test(NAME sg_motion_gl COMMAND sg_motion_gl)

    # The card's own upscaler (Quality::upscaler: DLSS on Vulkan): the screen's picture, lit, as the TAA's, as sharp, still once settled; where it cannot be (drawn by GL), why said and the TAA in its place.
    add_executable(sg_dlss_gl tests/dlss_gl.cpp)
    target_link_libraries(sg_dlss_gl PRIVATE stategine_dev glfw)
    if(WIN32)
      target_link_libraries(sg_dlss_gl PRIVATE opengl32)
    endif()
    add_test(NAME sg_dlss_gl COMMAND sg_dlss_gl)
    add_test(NAME sg_dlss_fallback_gl COMMAND sg_dlss_gl)
    set_tests_properties(sg_dlss_fallback_gl PROPERTIES ENVIRONMENT "SG_GPU=gl")

    # A style laid under a look: the look's own kept, the rest the style's, the world's lines the world's (sg/gl/Style.hpp).
    add_executable(sg_style tests/style.cpp)
    target_link_libraries(sg_style PRIVATE stategine_dev glfw)
    add_test(NAME sg_style COMMAND sg_style)

    add_executable(sg_lens_gl tests/lens_gl.cpp)
    target_link_libraries(sg_lens_gl PRIVATE stategine_dev glfw)
    if(WIN32)
      target_link_libraries(sg_lens_gl PRIVATE opengl32)
    endif()
    add_test(NAME sg_lens_gl COMMAND sg_lens_gl)

    # Fog pooled where a world says: the wall through it its colour, past it as it was; its wisps moved by its world's time alone.
    add_executable(sg_fog_gl tests/fog_gl.cpp)
    target_link_libraries(sg_fog_gl PRIVATE stategine_dev glfw)
    if(WIN32)
      target_link_libraries(sg_fog_gl PRIVATE opengl32)
    endif()
    add_test(NAME sg_fog_gl COMMAND sg_fog_gl)

    # A terrain's horizon toward the sun: the ground behind a ridge in its shadow under a low sun; made again only as the sun's bearing turns.
    add_executable(sg_horizon_gl tests/horizon_gl.cpp)
    target_link_libraries(sg_horizon_gl PRIVATE stategine_dev glfw)
    if(WIN32)
      target_link_libraries(sg_horizon_gl PRIVATE opengl32)
    endif()
    add_test(NAME sg_horizon_gl COMMAND sg_horizon_gl)

    # Things strewn by the many: a wooded land laid strewn draws as it does laid as fixtures, a few elements for thousands.
    add_executable(sg_strewn_gl tests/strewn_gl.cpp)
    target_link_libraries(sg_strewn_gl PRIVATE stategine_dev glfw)
    if(WIN32)
      target_link_libraries(sg_strewn_gl PRIVATE opengl32)
    endif()
    add_test(NAME sg_strewn_gl COMMAND sg_strewn_gl)

    # Ripples on water: a ring where its world's time says it has spread to, still while that is, gone once it has died away.
    add_executable(sg_ripple_gl tests/ripple_gl.cpp)
    target_link_libraries(sg_ripple_gl PRIVATE stategine_dev glfw)
    if(WIN32)
      target_link_libraries(sg_ripple_gl PRIVATE opengl32)
    endif()
    add_test(NAME sg_ripple_gl COMMAND sg_ripple_gl)

    # Land as it is worn and as it goes: a photographed ground, damp by its water, drifting with its world's time.
    add_executable(sg_land_gl tests/land_gl.cpp)
    target_link_libraries(sg_land_gl PRIVATE stategine_dev glfw)
    if(WIN32)
      target_link_libraries(sg_land_gl PRIVATE opengl32)
    endif()
    add_test(NAME sg_land_gl COMMAND sg_land_gl)

    # A skin posed on the card by its joints: the picture of it posed on the processor, bent as its clip bends it.
    add_executable(sg_skin_gl tests/skin_gl.cpp)
    target_link_libraries(sg_skin_gl PRIVATE stategine_dev glfw)
    if(WIN32)
      target_link_libraries(sg_skin_gl PRIVATE opengl32)
    endif()
    add_test(NAME sg_skin_gl COMMAND sg_skin_gl)

    # A model far off drawn with fewer faces where no pixel shows the difference.
    add_executable(sg_lod_gl tests/lod_gl.cpp)
    target_link_libraries(sg_lod_gl PRIVATE stategine_dev glfw)
    if(WIN32)
      target_link_libraries(sg_lod_gl PRIVATE opengl32)
    endif()
    add_test(NAME sg_lod_gl COMMAND sg_lod_gl)

    # The worlds a game may go to next made ready beside the frames: the first frame in one makes nothing.
    add_executable(sg_ahead_gl tests/ahead_gl.cpp)
    target_link_libraries(sg_ahead_gl PRIVATE stategine_dev glfw)
    if(WIN32)
      target_link_libraries(sg_ahead_gl PRIVATE opengl32)
    endif()
    add_test(NAME sg_ahead_gl COMMAND sg_ahead_gl)

    # Pictures sent by their levels: coarse first, each finer as it is drawn with; all sent, the picture whole.
    add_executable(sg_stream_gl tests/stream_gl.cpp)
    target_link_libraries(sg_stream_gl PRIVATE stategine_dev glfw)
    if(WIN32)
      target_link_libraries(sg_stream_gl PRIVATE opengl32)
    endif()
    add_test(NAME sg_stream_gl COMMAND sg_stream_gl)

    # A shadow is where its thing is, the frame it is there: six lamps' maps of a moving box.
    add_executable(sg_shadow_lag_gl tests/shadow_lag_gl.cpp)
    target_link_libraries(sg_shadow_lag_gl PRIVATE stategine_dev glfw)
    if(WIN32)
      target_link_libraries(sg_shadow_lag_gl PRIVATE opengl32)
    endif()
    add_test(NAME sg_shadow_lag_gl COMMAND sg_shadow_lag_gl)

    # No two surfaces fight: a plate flush in a wall is seen, near and far, square on and edge on.
    add_executable(sg_coplanar_gl tests/coplanar_gl.cpp)
    target_link_libraries(sg_coplanar_gl PRIVATE stategine_dev glfw)
    if(WIN32)
      target_link_libraries(sg_coplanar_gl PRIVATE opengl32)
    endif()
    add_test(NAME sg_coplanar_gl COMMAND sg_coplanar_gl)

    # The seams the photographic rooms found, closed: what is worn shown by
    # itself, a joined room drawn to its end, a card's picture on its face.
    add_executable(sg_guards_gl tests/guards_gl.cpp)
    target_link_libraries(sg_guards_gl PRIVATE stategine_dev glfw)
    if(WIN32)
      target_link_libraries(sg_guards_gl PRIVATE opengl32)
    endif()
    add_test(NAME sg_guards_gl COMMAND sg_guards_gl)

    # How things are drawn, a state the renderer follows: changed while drawing, and back.
    add_executable(sg_graphics_gl tests/graphics_gl.cpp)
    target_link_libraries(sg_graphics_gl PRIVATE stategine_dev glfw)
    if(WIN32)
      target_link_libraries(sg_graphics_gl PRIVATE opengl32)
    endif()
    add_test(NAME sg_graphics_gl COMMAND sg_graphics_gl)

    # A model made again is drawn as it is now: never a mesh made before it.
    add_executable(sg_models_gl tests/models_gl.cpp)
    target_link_libraries(sg_models_gl PRIVATE stategine_dev glfw)
    if(WIN32)
      target_link_libraries(sg_models_gl PRIVATE opengl32)
    endif()
    add_test(NAME sg_models_gl COMMAND sg_models_gl)

    # A world's air lit by its lamps, shadowed, gathered once while nothing
    # moves; and a look's grade.
    add_executable(sg_air_gl tests/air_gl.cpp)
    target_link_libraries(sg_air_gl PRIVATE stategine_dev glfw)
    if(WIN32)
      target_link_libraries(sg_air_gl PRIVATE opengl32)
    endif()
    add_test(NAME sg_air_gl COMMAND sg_air_gl)

    # What a look lays over its finished picture: debanded where nothing was
    # drawn, smeared over the last frame shown - and with neither said, as it was.
    add_executable(sg_finish_gl tests/finish_gl.cpp)
    target_link_libraries(sg_finish_gl PRIVATE stategine_dev glfw)
    if(WIN32)
      target_link_libraries(sg_finish_gl PRIVATE opengl32)
    endif()
    add_test(NAME sg_finish_gl COMMAND sg_finish_gl)

    # The eye's exposure: as before when a look says nothing; adjusting to
    # the light, eased at its rate, and settled the same however come to.
    add_executable(sg_exposure_gl tests/exposure_gl.cpp)
    target_link_libraries(sg_exposure_gl PRIVATE stategine_dev glfw)
    if(WIN32)
      target_link_libraries(sg_exposure_gl PRIVATE opengl32)
    endif()
    add_test(NAME sg_exposure_gl COMMAND sg_exposure_gl)

    # A bare bulb shadows all round it: six maps, a face of a cube each, no seam.
    add_executable(sg_point_shadow_gl tests/point_shadow_gl.cpp)
    target_link_libraries(sg_point_shadow_gl PRIVATE stategine_dev glfw)
    if(WIN32)
      target_link_libraries(sg_point_shadow_gl PRIVATE opengl32)
    endif()
    add_test(NAME sg_point_shadow_gl COMMAND sg_point_shadow_gl)

    # Light probes: baked lamp by lamp, a long room lit unlike from end to end,
    # a lamp dimmed exactly, and the probes' laws.
    add_executable(sg_probes_gl tests/probes_gl.cpp)
    target_link_libraries(sg_probes_gl PRIVATE stategine_dev glfw)
    if(WIN32)
      target_link_libraries(sg_probes_gl PRIVATE opengl32)
    endif()
    add_test(NAME sg_probes_gl COMMAND sg_probes_gl)
  endif()
endif()

if(SG_BUILD_TESTS)
  enable_testing()
  add_executable(sg_tests tests/test_engine.cpp)
  target_link_libraries(sg_tests PRIVATE stategine_dev)
  if(EMSCRIPTEN)
    target_sources(sg_tests PRIVATE src/gl/Shaders.cpp)
  endif()
  add_test(NAME sg_tests COMMAND sg_tests)

  # The laws, compiled (sg/algebra) - the same reports as the verifier's, on
  # every backend built in (sg/gpu).
  add_executable(sg_algebra tests/test_algebra.cpp)
  target_link_libraries(sg_algebra PRIVATE stategine_dev stategine_gpu)
  add_test(NAME sg_algebra COMMAND sg_algebra)

  # The core, built with no domain and no renderer in sight. This target exists
  # to fail: if anything in core/ grows a dependency on rooms or on pixels, the
  # build breaks here rather than the claim quietly becoming untrue.
  add_executable(sg_core_only tests/core_only.cpp)
  target_link_libraries(sg_core_only PRIVATE stategine_dev)
  add_test(NAME sg_core_only COMMAND sg_core_only)

  # Physics (sg/physics): rigid bodies - resting, stacking, tipping, rolling,
  # a table turned over by its edge, a mug carried, and how long a step takes -
  # and ropes: hanging, lying over edges, calming down, coming to rest.
  add_executable(sg_rigid tests/test_rigid.cpp)
  target_link_libraries(sg_rigid PRIVATE stategine_dev)
  add_test(NAME sg_rigid COMMAND sg_rigid)
  # Derived data kept on disk (sg/core/Cache.hpp): read back whole or not at
  # all, and the modeller's meshes shared between two programs.
  add_executable(sg_cache tests/test_cache.cpp)
  target_link_libraries(sg_cache PRIVATE stategine_dev)
  add_test(NAME sg_cache COMMAND sg_cache)
  if(EMSCRIPTEN)
    # (Two programs over one folder on the real disk: Node starts them, as a
    # Wasm program cannot.)
    target_link_options(sg_cache PRIVATE -sNODERAWFS=1)
    add_test(NAME sg_cache_programs COMMAND ${CMAKE_CROSSCOMPILING_EMULATOR}
             ${CMAKE_CURRENT_SOURCE_DIR}/tests/cache_programs.js $<TARGET_FILE:sg_cache>)
  endif()
  # Sound as declared state (sg/audio): curves as data, ramps in dB, ways
  # through doorways, a room's reverb from its shape, the laws, the mixer.
  add_executable(sg_audio tests/test_audio.cpp)
  target_link_libraries(sg_audio PRIVATE stategine_dev stategine_audio)
  add_test(NAME sg_audio COMMAND sg_audio)
  set_target_properties(sg_audio PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/laws")
  add_executable(sg_rooms tests/test_room.cpp)
  target_link_libraries(sg_rooms PRIVATE stategine_dev)
  add_test(NAME sg_rooms COMMAND sg_rooms)
  add_executable(sg_walk tests/test_walk.cpp)
  target_link_libraries(sg_walk PRIVATE stategine_dev)
  add_test(NAME sg_walk COMMAND sg_walk)
  # A save game (sg/domains/Save.hpp): the kept states written and read back,
  # and what follows from them brought back through the graph's links.
  add_executable(sg_save tests/test_save.cpp)
  target_link_libraries(sg_save PRIVATE stategine_dev)
  add_test(NAME sg_save COMMAND sg_save)
  add_executable(sg_texture tests/test_texture.cpp)
  target_link_libraries(sg_texture PRIVATE stategine_dev)
  add_test(NAME sg_texture COMMAND sg_texture)
  # A picture file read back as it was written (stategine::pictures).
  add_executable(sg_pictures tests/test_pictures.cpp)
  target_link_libraries(sg_pictures PRIVATE stategine_dev stategine_pictures)
  add_test(NAME sg_pictures COMMAND sg_pictures)
  # A picture packed for the card: the picture, within a level, every time.
  add_executable(sg_pack tests/test_pack.cpp)
  target_link_libraries(sg_pack PRIVATE stategine_dev)
  add_test(NAME sg_pack COMMAND sg_pack)
  # A project's render settings, as the file it ships with.
  add_executable(sg_render_conf tests/test_render_conf.cpp)
  target_link_libraries(sg_render_conf PRIVATE stategine_dev)
  add_test(NAME sg_render_conf COMMAND sg_render_conf)
  add_executable(sg_modeler tests/test_modeler.cpp)
  target_link_libraries(sg_modeler PRIVATE stategine_dev)
  add_test(NAME sg_modeler COMMAND sg_modeler)
  # Every word of every library and style made (the fast tier makes one of each).
  add_test(NAME sg_modeler_libraries CONFIGURATIONS full COMMAND sg_modeler --full)
  add_executable(sg_terrain tests/test_terrain.cpp)
  target_link_libraries(sg_terrain PRIVATE stategine_dev)
  add_test(NAME sg_terrain COMMAND sg_terrain)
  add_executable(sg_being tests/test_being.cpp)
  target_link_libraries(sg_being PRIVATE stategine_dev)
  add_test(NAME sg_being COMMAND sg_being)
  # A being's motion exactly: two-bone reach, cubic clips, keys thinned within tolerance.
  add_executable(sg_being_motion tests/test_being_motion.cpp)
  target_link_libraries(sg_being_motion PRIVATE stategine_dev)
  set_target_properties(sg_being_motion PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/laws")
  add_test(NAME sg_being_motion COMMAND sg_being_motion)
  add_executable(sg_ragdoll tests/test_ragdoll.cpp)
  target_link_libraries(sg_ragdoll PRIVATE stategine_dev)
  add_test(NAME sg_ragdoll COMMAND sg_ragdoll)
  add_executable(sg_distribution tests/test_distribution.cpp)
  target_link_libraries(sg_distribution PRIVATE stategine_dev)
  add_test(NAME sg_distribution COMMAND sg_distribution)
  add_executable(sg_grounds tests/test_grounds.cpp)
  target_link_libraries(sg_grounds PRIVATE stategine_dev)
  add_test(NAME sg_grounds COMMAND sg_grounds)
  add_executable(sg_mesh_wear tests/test_mesh_wear.cpp)
  target_link_libraries(sg_mesh_wear PRIVATE stategine_dev)
  add_test(NAME sg_mesh_wear COMMAND sg_mesh_wear)
  add_executable(sg_spatial tests/test_spatial.cpp)
  target_link_libraries(sg_spatial PRIVATE stategine_dev)
  add_test(NAME sg_spatial COMMAND sg_spatial)
  add_executable(sg_fields tests/test_fields.cpp)
  target_link_libraries(sg_fields PRIVATE stategine_dev)
  add_test(NAME sg_fields COMMAND sg_fields)
  add_executable(sg_rope tests/test_rope.cpp)
  target_link_libraries(sg_rope PRIVATE stategine_dev)
  add_test(NAME sg_rope COMMAND sg_rope)
  # What passes through a seam: view, light, sound, things - as each doorway
  # admits them, a door's opening letting light and sound through, and the
  # pieces each channel joins held to their seams.
  add_executable(sg_channels tests/test_channels.cpp)
  target_link_libraries(sg_channels PRIVATE stategine_dev)
  add_test(NAME sg_channels COMMAND sg_channels)
  # Rooms made one room (the DSL's `space`): one state, its doorway between them a hole walked and seen through; what cannot be one refused.
  # MotionBricks: poses to the model and back, held to its own engine; its motion where the model can run.
  add_executable(sg_bricks tests/bricks.cpp)
  target_link_libraries(sg_bricks PRIVATE stategine_dev)
  target_compile_definitions(sg_bricks PRIVATE SG_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
  add_test(NAME sg_bricks COMMAND sg_bricks)
  # A mover: steered by MotionBricks' bricks to where it is told; a body led by it.
  add_executable(sg_mover tests/mover.cpp)
  target_link_libraries(sg_mover PRIVATE stategine_dev)
  add_test(NAME sg_mover COMMAND sg_mover)
  # Physics as a state of its own: things fall, land and rest, by its own arrows.
  add_executable(sg_physics_state tests/physics_state.cpp)
  target_link_libraries(sg_physics_state PRIVATE stategine_dev)
  add_test(NAME sg_physics_state COMMAND sg_physics_state)
  add_executable(sg_loose_hand tests/loose_hand.cpp)
  target_link_libraries(sg_loose_hand PRIVATE stategine_dev)
  add_test(NAME sg_loose_hand COMMAND sg_loose_hand)
  add_executable(sg_space tests/space.cpp)
  target_link_libraries(sg_space PRIVATE stategine_dev)
  add_test(NAME sg_space COMMAND sg_space)
  # The guardrails (sg/domains/Guard.hpp): each mistake a built place was found with, a tiny place that shows it named, and mended let be.
  add_executable(sg_guard tests/guard.cpp)
  target_link_libraries(sg_guard PRIVATE stategine_dev)
  add_test(NAME sg_guard COMMAND sg_guard)
  # The inspector (sg/render/Inspect.hpp) and the walker tried (sg::walked_onto): what floats, is sunk, fights or is climbed,
  # measured on what is drawn and walked - each fault a tiny place that shows it, and mended.
  add_executable(sg_inspect tests/inspect.cpp)
  target_link_libraries(sg_inspect PRIVATE stategine_dev)
  add_test(NAME sg_inspect COMMAND sg_inspect)
  # Every shader's light-from-all-round arrays as many as the engine hands it (gl::kShaderProbes).
  # (The native GL shaders' own: the browser draws through WebGPU, with none of them.)
  if(NOT EMSCRIPTEN)
    add_executable(sg_shader_counts tests/shader_counts.cpp)
    target_link_libraries(sg_shader_counts PRIVATE stategine_dev)
    add_test(NAME sg_shader_counts COMMAND sg_shader_counts)
  endif()
  # The rigid world's laws: a step tried again from the same bodies and the
  # same cache (contacts, joints, islands) is the same to the last bit; a
  # stack asleep wakes whole; casts and rays through the index meet what
  # every body tried in turn meets.
  add_executable(sg_rigid_laws tests/test_rigid_laws.cpp)
  target_link_libraries(sg_rigid_laws PRIVATE stategine_dev)
  add_test(NAME sg_rigid_laws COMMAND sg_rigid_laws)
  if(NOT EMSCRIPTEN)
    set_target_properties(sg_rigid_laws PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/laws")
  endif()

  # The laws on live data, each one shown both holding and breaking.
  add_executable(sg_laws tests/test_laws.cpp)
  target_link_libraries(sg_laws PRIVATE stategine_dev)
  add_test(NAME sg_laws COMMAND sg_laws)

  # States stepped at once on lanes, and work shared out over the hands: a
  # frame the same however many it was done on.
  add_executable(sg_lanes tests/test_lanes.cpp)
  target_link_libraries(sg_lanes PRIVATE stategine_dev)
  add_test(NAME sg_lanes COMMAND sg_lanes)
  # (It also times lanes against one hand: alone, or other tests' work is in its numbers.)
  set_tests_properties(sg_lanes PROPERTIES RUN_SERIAL TRUE)
  add_executable(sg_director tests/test_director.cpp)
  target_link_libraries(sg_director PRIVATE stategine_dev)
  add_test(NAME sg_director COMMAND sg_director)
  # A lens: kept as data, mounted by a camera's arrow, another in its place.
  add_executable(sg_lens tests/test_lens.cpp)
  target_link_libraries(sg_lens PRIVATE stategine_dev)
  add_test(NAME sg_lens COMMAND sg_lens)
  # People and what they meet: a conversation of any number of speakers,
  # the face that speaks with it, a door between two rooms.
  add_executable(sg_people tests/test_people.cpp)
  target_link_libraries(sg_people PRIVATE stategine_dev)
  add_test(NAME sg_people COMMAND sg_people)

  # Work kept - a portal's carry, the laws' answers, validate's - is the same
  # as work done again: each run both ways and held to one answer.
  add_executable(sg_incremental tests/test_incremental.cpp)
  target_link_libraries(sg_incremental PRIVATE stategine_dev)
  add_test(NAME sg_incremental COMMAND sg_incremental)

  # Who may change what: watching is const (checked by the compiler), the
  # legitimate ways still work - an embedding acting on a state other than
  # its host - and structure is counted while values are not.
  add_executable(sg_authority tests/test_authority.cpp)
  target_link_libraries(sg_authority PRIVATE stategine_dev)
  add_test(NAME sg_authority COMMAND sg_authority)

  # --- typed composition: mistakes that must not compile -------------------------
  # Each case builds as a control, so the file itself is known good. With
  # SG_EXPECT_FAIL it gains one ill-typed line, and the test passes only when the
  # compiler refuses it *with Stategine's own message* - failing for any other
  # reason (a typo, a missing header) does not count.
  function(sg_compile_fail name expect)
    add_library(sg_cf_${name}_control OBJECT tests/compile_fail/${name}.cpp)
    target_link_libraries(sg_cf_${name}_control PRIVATE stategine_dev)
    add_library(sg_cf_${name} OBJECT EXCLUDE_FROM_ALL tests/compile_fail/${name}.cpp)
    target_link_libraries(sg_cf_${name} PRIVATE stategine_dev)
    target_compile_definitions(sg_cf_${name} PRIVATE SG_EXPECT_FAIL)
    add_test(NAME compile_fail_${name}
             COMMAND ${CMAKE_COMMAND} --build ${PROJECT_BINARY_DIR} --target sg_cf_${name}
                     --config $<CONFIG>)
    set_tests_properties(compile_fail_${name} PROPERTIES PASS_REGULAR_EXPRESSION "${expect}")
  endfunction()

  sg_compile_fail(arrow_mismatch "g \\* f needs cod\\(f\\) == dom\\(g\\)")
  sg_compile_fail(functor_mismatch "compose\\(G, F\\) needs cod\\(F\\) == dom\\(G\\)")
  sg_compile_fail(arrow_leaves_state "an arrow inside a state cannot leave it")
  sg_compile_fail(functor_object_map "needs X to be an object of F's source")
  sg_compile_fail(lens_halves "needs out to run back along in")
  sg_compile_fail(not_parallel "only parallel arrows can commute")

  # The engine's own headers kept to its rules: each part includes only what
  # it builds on, and a header says what a thing is.
  set_property(GLOBAL PROPERTY STATEGINE_MODULES
    "sg/core=${CMAKE_CURRENT_SOURCE_DIR}/include/sg/core:"
    "sg/algebra=${CMAKE_CURRENT_SOURCE_DIR}/include/sg/algebra:sg/core"
    "sg/domains=${CMAKE_CURRENT_SOURCE_DIR}/include/sg/domains:sg/core,sg/physics,sg/spatial"
    "sg/spatial=${CMAKE_CURRENT_SOURCE_DIR}/include/sg/spatial:"
    "sg/physics=${CMAKE_CURRENT_SOURCE_DIR}/include/sg/physics:sg/core,sg/spatial"
    "sg/net=${CMAKE_CURRENT_SOURCE_DIR}/include/sg/net:sg/core"
    "sg/gl=${CMAKE_CURRENT_SOURCE_DIR}/include/sg/gl:sg/core,sg/domains,sg/render,sg/spatial"
    "sg/render=${CMAKE_CURRENT_SOURCE_DIR}/include/sg/render:sg/core,sg/domains,sg/spatial"
    "sg/web=${CMAKE_CURRENT_SOURCE_DIR}/include/sg/web:sg/core,sg/domains,sg/render,sg/net,sg/dsl,sg/spatial"
    "sg/gpu=${CMAKE_CURRENT_SOURCE_DIR}/include/sg/gpu:sg/core,sg/algebra"
    "sg/dsl=${CMAKE_CURRENT_SOURCE_DIR}/include/sg/dsl:sg/core,sg/domains")
  # Check implementation includes too: renderer executors may depend on the
  # neutral plan, while no world/numerical/notation module may depend on web.
  set_property(GLOBAL APPEND PROPERTY STATEGINE_MODULES
    "sg/core=${CMAKE_CURRENT_SOURCE_DIR}/src/core:"
    "sg/domains=${CMAKE_CURRENT_SOURCE_DIR}/src/domains:sg/core,sg/spatial,sg/physics"
    "sg/spatial=${CMAKE_CURRENT_SOURCE_DIR}/src/spatial:sg/core"
    "sg/physics=${CMAKE_CURRENT_SOURCE_DIR}/src/physics:sg/core,sg/spatial"
    "sg/net=${CMAKE_CURRENT_SOURCE_DIR}/src/net:sg/core"
    "sg/render=${CMAKE_CURRENT_SOURCE_DIR}/src/render:sg/core,sg/domains,sg/spatial"
    "sg/gl=${CMAKE_CURRENT_SOURCE_DIR}/src/gl:sg/core,sg/domains,sg/render,sg/spatial"
    "sg/dsl=${CMAKE_CURRENT_SOURCE_DIR}/src/dsl:sg/core,sg/domains"
    "sg/web=${CMAKE_CURRENT_SOURCE_DIR}/src/web:sg/core,sg/domains,sg/render,sg/net,sg/dsl,sg/spatial")
  # Sound, held to the same rules.
  set_property(GLOBAL APPEND PROPERTY STATEGINE_MODULES
    "sg/audio=${CMAKE_CURRENT_SOURCE_DIR}/include/sg/audio:sg/core,sg/domains,sg/spatial"
    "sg/audio=${CMAKE_CURRENT_SOURCE_DIR}/src/audio:sg/core,sg/domains,sg/spatial"
    # Pictures read as pixels: beside the engine, knowing nothing of it.
    "sg/pictures=${CMAKE_CURRENT_SOURCE_DIR}/include/sg/pictures:"
    "sg/pictures=${CMAKE_CURRENT_SOURCE_DIR}/src/pictures:")
  stategine_check_modules(NAME sg_shape)
  set_property(GLOBAL PROPERTY STATEGINE_MODULES "")

  # The DSL: what it says and refuses, the vertical slice compiled by sgc and
  # run by the engine, one construction read three ways, and a world that
  # compiles from inside (its source and its compiler states, its change an edit).
  if(SG_BUILD_DSL)
    add_executable(sg_net tests/test_net.cpp)
    target_link_libraries(sg_net PRIVATE stategine_net stategine_dsl stategine_warnings stategine_static_runtime)
    stategine_compile_dsl(sg_net NAME network SOURCES tests/dsl/network.sg)
    add_test(NAME sg_net COMMAND sg_net)
    add_executable(sg_net_numerics tests/test_net_numerics.cpp)
    target_link_libraries(sg_net_numerics PRIVATE stategine_net stategine_dsl stategine_warnings stategine_static_runtime)
    stategine_compile_dsl(sg_net_numerics NAME network_numerics SOURCES tests/dsl/network_numerics.sg)
    add_test(NAME sg_net_numerics COMMAND sg_net_numerics)
    # The save game's test also builds its world from the notation.
    target_link_libraries(sg_save PRIVATE stategine_dsl)
    stategine_compile_dsl(sg_save NAME save SOURCES tests/dsl/save.sg)
    target_compile_definitions(sg_save PRIVATE SG_SAVE_DSL=1)

    add_executable(sg_net_distributed tests/test_net_distributed.cpp examples/Distributed.cpp)
    target_link_libraries(sg_net_distributed PRIVATE stategine_net stategine_dsl stategine_warnings stategine_static_runtime)
    stategine_compile_dsl(sg_net_distributed NAME distributed SOURCES examples/distributed.sg)
    stategine_compile_dsl(sg_net_distributed NAME distributed_vectors SOURCES tests/dsl/distributed_vectors.sg)
    add_test(NAME sg_net_distributed COMMAND sg_net_distributed)

    add_executable(sg_net_placement tests/test_net_placement.cpp examples/Distributed.cpp)
    target_link_libraries(sg_net_placement PRIVATE stategine_net stategine_dsl stategine_warnings stategine_static_runtime)
    stategine_compile_dsl(sg_net_placement NAME distributed SOURCES examples/distributed.sg)
    add_test(NAME sg_net_placement COMMAND sg_net_placement)

    add_executable(sg_net_agreement tests/test_net_agreement.cpp)
    target_link_libraries(sg_net_agreement PRIVATE stategine_net stategine_warnings stategine_static_runtime)
    add_test(NAME sg_net_agreement COMMAND sg_net_agreement)

    if(NOT EMSCRIPTEN)
    add_executable(sg_net_transport tests/test_net_transport.cpp examples/Udp.cpp)
    target_link_libraries(sg_net_transport PRIVATE stategine_net stategine_warnings stategine_static_runtime)
    if(WIN32)
      target_link_libraries(sg_net_transport PRIVATE ws2_32)
    endif()
    add_test(NAME sg_net_transport COMMAND sg_net_transport)

    add_executable(sg_net_peer examples/net_peer.cpp examples/Distributed.cpp examples/Udp.cpp)
    target_link_libraries(sg_net_peer PRIVATE stategine_net stategine_dsl stategine_warnings stategine_static_runtime)
    if(WIN32)
      target_link_libraries(sg_net_peer PRIVATE ws2_32)
    endif()
    stategine_compile_dsl(sg_net_peer NAME distributed SOURCES examples/distributed.sg)
    find_package(Python3 QUIET COMPONENTS Interpreter)
    if(Python3_Interpreter_FOUND)
      add_test(NAME sg_net_processes CONFIGURATIONS full COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/net_processes.py
        $<TARGET_FILE:sg_net_peer> ${CMAKE_CURRENT_BINARY_DIR}/out/network/processes)
      set_tests_properties(sg_net_processes PROPERTIES TIMEOUT 180)
    endif()

    endif() # native socket/process fixtures

    add_executable(sg_projected tests/projected.cpp examples/Fields.cpp)
    target_link_libraries(sg_projected PRIVATE stategine_dev stategine_dsl)
    stategine_compile_dsl(sg_projected NAME fields SOURCES examples/fields.sg)
    add_test(NAME sg_projected COMMAND sg_projected)
    if(TARGET glfw)
      add_executable(sg_projected_gl tests/projected.cpp examples/Fields.cpp)
      target_compile_definitions(sg_projected_gl PRIVATE SG_PROJECTED_GL)
      target_link_libraries(sg_projected_gl PRIVATE stategine_dev stategine_dsl glfw)
      stategine_compile_dsl(sg_projected_gl NAME fields SOURCES examples/fields.sg)
      if(WIN32)
        target_link_libraries(sg_projected_gl PRIVATE opengl32)
      endif()
      add_test(NAME sg_projected_gl COMMAND sg_projected_gl)
    endif()
    add_executable(sg_dsl tests/dsl/test_dsl.cpp)
    target_link_libraries(sg_dsl PRIVATE stategine_dev stategine_dsl)
    stategine_compile_dsl(sg_dsl NAME scenario SOURCES tests/dsl/scenario.sg)
    stategine_compile_dsl(sg_dsl NAME world SOURCES src/dsl/compiler.sg tests/dsl/desk.sg)
    stategine_compile_dsl(sg_dsl NAME kitchen SOURCES tests/dsl/kitchen.sg)
    if(EMSCRIPTEN)
      target_compile_definitions(sg_dsl PRIVATE SG_DSL_DIR="/tests/dsl")
      target_link_options(sg_dsl PRIVATE "--preload-file" "${CMAKE_CURRENT_SOURCE_DIR}/tests/dsl@/tests/dsl")
    else()
      target_compile_definitions(sg_dsl PRIVATE SG_DSL_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/dsl")
    endif()
    add_test(NAME sg_dsl COMMAND sg_dsl)

    # Two invariants held hard: applying a plan is all or nothing (and so is a
    # world compiling from inside), and facts keep every value the engine holds
    # as data, so declarations that differ in one are not equivalent.
    add_executable(sg_dsl_strong tests/dsl/test_dsl_strong.cpp)
    target_link_libraries(sg_dsl_strong PRIVATE stategine_dev stategine_dsl)
    stategine_compile_dsl(sg_dsl_strong NAME strongworld SOURCES src/dsl/compiler.sg tests/dsl/desk.sg)
    add_test(NAME sg_dsl_strong COMMAND sg_dsl_strong)

    # A relation that holds at once, and contents that reach it in time: a
    # global state and two local ones, glued by a cover, each side relaxing
    # toward what its restriction says by its own driven arrow.
    add_executable(sg_relax tests/test_relax.cpp)
    target_link_libraries(sg_relax PRIVATE stategine_dev stategine_dsl)
    stategine_compile_dsl(sg_relax NAME relax_product SOURCES tests/dsl/relax.sg tests/dsl/relax_product.sg)
    stategine_compile_dsl(sg_relax NAME relax_bond SOURCES tests/dsl/relax.sg tests/dsl/relax_bond.sg)
    add_test(NAME sg_relax COMMAND sg_relax)
  endif()

  add_executable(sg_bench tests/bench.cpp)
  target_link_libraries(sg_bench PRIVATE stategine_dev)
  target_compile_options(sg_bench PRIVATE $<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-O2>)

  # How the costs grow with the world, and what each shortcut saves (or not).
  add_executable(sg_bench_scale tests/bench_scale.cpp)
  target_link_libraries(sg_bench_scale PRIVATE stategine_dev)
  target_compile_options(sg_bench_scale PRIVATE $<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-O2>)
endif()

# A standalone DSL world, with the same peer protocol and optional GL view.
if(NOT EMSCRIPTEN AND SG_BUILD_DSL AND (SG_BUILD_EXAMPLES OR SG_BUILD_TESTS))
  add_executable(sg_net_keys examples/net_keys.cpp examples/Signed.cpp)
  target_link_libraries(sg_net_keys PRIVATE stategine_net stategine_warnings stategine_static_runtime)
  add_executable(sg_net_verified_peer examples/net_verified_peer.cpp examples/Signed.cpp examples/Udp.cpp examples/NetIo.cpp)
  target_link_libraries(sg_net_verified_peer PRIVATE stategine_net stategine_dsl stategine_warnings stategine_static_runtime)
  stategine_compile_dsl(sg_net_verified_peer NAME verified SOURCES examples/verified.sg)
  if(WIN32)
    target_link_libraries(sg_net_verified_peer PRIVATE ws2_32)
  endif()
  if(SG_BUILD_TESTS AND Python3_Interpreter_FOUND)
    add_test(NAME sg_net_verified_processes CONFIGURATIONS full COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/net_verified_processes.py
      $<TARGET_FILE:sg_net_verified_peer> $<TARGET_FILE:sg_net_keys> ${CMAKE_CURRENT_BINARY_DIR}/out/network/verified-processes)
    set_tests_properties(sg_net_verified_processes PROPERTIES TIMEOUT 120)
  endif()
  add_executable(sg_net_pong examples/pong/main.cpp examples/pong/Pong.cpp examples/pong/Motion.cpp examples/pong/Secure.cpp examples/Signed.cpp examples/Udp.cpp examples/NetIo.cpp)
  target_link_libraries(sg_net_pong PRIVATE stategine_net stategine_dsl stategine_warnings stategine_static_runtime)
  stategine_compile_dsl(sg_net_pong NAME pong SOURCES examples/pong/pong.sg)
  if(WIN32)
    target_link_libraries(sg_net_pong PRIVATE ws2_32)
  endif()
  if(TARGET glfw)
    target_sources(sg_net_pong PRIVATE examples/pong/View.cpp)
    target_compile_definitions(sg_net_pong PRIVATE SG_PONG_GL)
    target_link_libraries(sg_net_pong PRIVATE stategine_gl glfw)
    if(WIN32)
      target_link_libraries(sg_net_pong PRIVATE opengl32)
    endif()
  endif()
  if(SG_BUILD_TESTS AND Python3_Interpreter_FOUND)
    add_test(NAME sg_net_pong CONFIGURATIONS full COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/net_pong.py
      $<TARGET_FILE:sg_net_pong> ${CMAKE_CURRENT_BINARY_DIR}/out/pong/tests $<TARGET_FILE:sg_net_keys>)
    set_tests_properties(sg_net_pong PROPERTIES TIMEOUT 180)
  endif()
endif()

include(cmake/network_ice.cmake)
include(cmake/web.cmake)
if(SG_BUILD_NET_BENCH)
  if(NOT SG_BUILD_DSL)
    message(FATAL_ERROR "sg_net_bench requires the DSL for its declared worlds")
  endif()
  add_executable(sg_net_bench benchmarks/network.cpp)
  target_link_libraries(sg_net_bench PRIVATE stategine_net stategine_dsl stategine_warnings stategine_static_runtime)
endif()

# Native programs stay at the build root; archives and checks have their folders.
if(SG_BUILD_TESTS AND NOT EMSCRIPTEN)
  foreach(_check sg_tests sg_algebra sg_core_only sg_rigid sg_cache sg_rooms sg_walk sg_texture sg_pack sg_render_conf sg_modeler sg_terrain sg_being sg_ragdoll sg_spatial sg_fields
      sg_rope sg_laws sg_lanes sg_director sg_incremental sg_authority sg_looks_gl sg_doorway_light_gl sg_deep_views_gl sg_crossings_gl
      sg_instancing_gl sg_upscale_gl sg_compute_gl sg_pack_gl sg_culling_gl sg_card_gl sg_lamps_gl sg_ao_gl sg_sky_gl sg_fog_gl sg_horizon_gl sg_strewn_gl sg_ripple_gl sg_land_gl sg_skin_gl sg_lod_gl sg_ahead_gl sg_stream_gl sg_air_gl sg_exposure_gl sg_point_shadow_gl sg_probes_gl sg_shadow_lag_gl sg_coplanar_gl sg_guards_gl sg_graphics_gl sg_models_gl sg_net sg_net_numerics sg_net_distributed sg_net_placement
      sg_net_agreement sg_net_transport sg_projected sg_projected_gl sg_dsl
      sg_dsl_strong sg_net_ice sg_web_rtc_peer sg_view_plan sg_cross_platform
      sg_browser_render stategine_shape sg_finish_gl)
    if(TARGET ${_check})
      set_target_properties(${_check} PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/laws")
    endif()
  endforeach()
endif()

# A source reloaded into the world it made, replacing only what changed; a
# transition's guard said in the notation; saves stamped with the facts they
# were written against.
if(SG_BUILD_TESTS AND SG_BUILD_DSL AND TARGET stategine_dsl)
  add_executable(sg_dsl_reload tests/dsl/test_dsl_reload.cpp)
  target_link_libraries(sg_dsl_reload PRIVATE stategine_dev stategine_dsl)
  stategine_compile_dsl(sg_dsl_reload NAME guarded SOURCES tests/dsl/guarded.sg)
  add_test(NAME sg_dsl_reload COMMAND sg_dsl_reload)
  if(NOT EMSCRIPTEN)
    set_target_properties(sg_dsl_reload PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/laws")
  endif()
endif()

# Two tiers of tests. `ctest` runs the fast one: the laws, the DSL and every
# domain. `ctest -C full` runs everything - also the networking acceptance
# runs across separate processes (pong, verified and plain peers), which
# guard only that path and take most of the time: run them when it changes,
# and before a release. Labels say which is which (`-L fast`, `-L full`).
# Portable to the browser: the engine built with Emscripten and its tests run
# there (tools/wasm_check.sh, docs/browser.md). Full tier: it builds everything again.
if(SG_BUILD_TESTS AND NOT EMSCRIPTEN AND UNIX AND SG_BUILD_SGC)
  add_test(NAME sg_wasm_portable CONFIGURATIONS full COMMAND bash ${CMAKE_CURRENT_SOURCE_DIR}/tools/wasm_check.sh ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_BINARY_DIR})
  set_tests_properties(sg_wasm_portable PROPERTIES TIMEOUT 3600)
endif()

if(SG_BUILD_TESTS)
  set(_sg_full_tests sg_net_processes sg_net_verified_processes sg_net_pong sg_modeler_libraries sg_wasm_portable)
  get_property(_sg_all_tests DIRECTORY PROPERTY TESTS)
  foreach(_t IN LISTS _sg_all_tests)
    if(_t IN_LIST _sg_full_tests)
      set_tests_properties(${_t} PROPERTIES LABELS full)
    else()
      set_tests_properties(${_t} PROPERTIES LABELS fast)
    endif()
  endforeach()
endif()

# The laws of the graph itself: footprints on transports and arrows, what a
# carry sees a frame late, what goes when something is taken away, keys that
# name another thing, embeddings that nest round or crowd a portal, and the
# lookups the engine runs by.
if(SG_BUILD_TESTS)
  add_executable(sg_graph_laws tests/test_graph_laws.cpp)
  target_link_libraries(sg_graph_laws PRIVATE stategine_dev)
  add_test(NAME sg_graph_laws COMMAND sg_graph_laws)
  set_tests_properties(sg_graph_laws PROPERTIES LABELS fast)
  if(NOT EMSCRIPTEN)
    set_target_properties(sg_graph_laws PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/laws")
  endif()
endif()
