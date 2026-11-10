# The renderer drawn by WebGPU (src/gl/native/WebGPU.cpp): the GL calls sg/gl
# makes answered by the browser's own WebGPU, its programs WGSL made when the
# game was built and shipped with it (Glsl.hpp: kept_wgsl) - nothing
# translated where it runs. On by itself in a browser's build.
#
# On a desktop it is the browser's twin: the same device on Dawn (Google's
# WebGPU, `SG_DAWN_DIR`: a release of it unpacked - include/, lib64/, bin/tint),
# beside Vulkan and D3D12 (`SG_GPU=webgpu`). The twin draws the game once and
# keeps what the browser will read - its WGSL among it (Tint, run as a tool).
option(SG_WEBGPU "Build the WebGPU backend behind sg/gl (on in a browser's build)" ${EMSCRIPTEN})
set(SG_DAWN_DIR "" CACHE PATH "A Dawn release unpacked (include/, lib64/libwebgpu_dawn.a, bin/tint): the desktop's WebGPU")
set(SG_DAWN_STDCXX "" CACHE FILEPATH "A newer libstdc++.so.6 to link, where Dawn's release was built against one newer than this compiler's")
if(NOT SG_WEBGPU OR NOT TARGET stategine_gl)
  return()
endif()
if(EMSCRIPTEN)
  # In a browser there is no glslang, Tint, Vulkan or D3D12: the GL front,
  # the WebGPU device, and the programs kept for it.
  add_library(stategine_native STATIC
              ${CMAKE_CURRENT_SOURCE_DIR}/src/gl/native/Front.cpp ${CMAKE_CURRENT_SOURCE_DIR}/src/gl/native/WebGPU.cpp
              ${CMAKE_CURRENT_SOURCE_DIR}/src/gl/native/Kept.cpp ${CMAKE_CURRENT_SOURCE_DIR}/src/gl/native/Web.cpp)
  target_include_directories(stategine_native PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
  target_compile_options(stategine_native PUBLIC --use-port=emdawnwebgpu)
  target_link_options(stategine_native PUBLIC --use-port=emdawnwebgpu)
  target_link_libraries(stategine_native PUBLIC stategine glfw)
  target_link_libraries(stategine_gl PUBLIC stategine_native)
  target_compile_definitions(stategine_gl PUBLIC SG_NATIVE_GPU=1)
elseif(TARGET stategine_native)
  if(NOT SG_DAWN_DIR OR NOT EXISTS "${SG_DAWN_DIR}/lib64/libwebgpu_dawn.a")
    message(FATAL_ERROR "SG_WEBGPU on a desktop needs SG_DAWN_DIR: a Dawn release unpacked (github.com/google/dawn/releases)")
  endif()
  target_sources(stategine_native PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src/gl/native/WebGPU.cpp)
  target_include_directories(stategine_native SYSTEM PRIVATE "${SG_DAWN_DIR}/include")
  target_link_libraries(stategine_native PUBLIC "${SG_DAWN_DIR}/lib64/libwebgpu_dawn.a" ${CMAKE_DL_LIBS})
  if(SG_DAWN_STDCXX)
    get_filename_component(_sg_stdcxx_dir "${SG_DAWN_STDCXX}" DIRECTORY)
    target_link_libraries(stategine_native PUBLIC "${SG_DAWN_STDCXX}")
    target_link_options(stategine_native PUBLIC "-Wl,-rpath,${_sg_stdcxx_dir}")
  endif()
  target_compile_definitions(stategine_native PRIVATE "SG_TINT_PATH=\"${SG_DAWN_DIR}/bin/tint\"")
  # What takes out of a program everything that cannot run (SPIRV-Tools'
  # optimiser), before Tint is given it: a program made for the game it is
  # in (src/gl/native/Glsl.hpp: frozen) is then a fraction of the whole one.
  include(${CMAKE_CURRENT_LIST_DIR}/shader_tools.cmake)
  FetchContent_Declare(sg_spirv_headers GIT_REPOSITORY https://github.com/KhronosGroup/SPIRV-Headers.git
                       GIT_TAG ${SG_KHRONOS_TAG} GIT_SHALLOW TRUE)
  FetchContent_Declare(sg_spirv_tools GIT_REPOSITORY https://github.com/KhronosGroup/SPIRV-Tools.git
                       GIT_TAG ${SG_KHRONOS_TAG} GIT_SHALLOW TRUE)
  set(SPIRV_SKIP_TESTS ON CACHE BOOL "" FORCE)
  set(SPIRV_SKIP_EXECUTABLES ON CACHE BOOL "" FORCE)
  set(SPIRV_WERROR OFF CACHE BOOL "" FORCE)
  set(SKIP_SPIRV_TOOLS_INSTALL ON CACHE BOOL "" FORCE)
  set(SPIRV_HEADERS_ENABLE_INSTALL OFF CACHE BOOL "" FORCE)
  set(SPIRV_HEADERS_ENABLE_TESTS OFF CACHE BOOL "" FORCE)
  FetchContent_MakeAvailable(sg_spirv_headers sg_spirv_tools)
  target_link_libraries(stategine_native PRIVATE SPIRV-Tools-opt)
  target_compile_definitions(stategine_native PRIVATE SG_SPIRV_OPT=1)
  # A program's two stages made WGSL and said, or why they are not: to find
  # what Tint will not take before a game meets it.
  add_executable(sg_wgsl ${CMAKE_CURRENT_SOURCE_DIR}/tools/sg_wgsl.cpp)
  target_include_directories(sg_wgsl PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src/gl/native)
  target_link_libraries(sg_wgsl PRIVATE stategine_native)
else()
  message(FATAL_ERROR "SG_WEBGPU on a desktop needs SG_NATIVE_GPU (the GL front it stands behind)")
endif()
# (Said to the shaders' text and the renderer too: a skin's joints are a
# picture there, not a buffer; a picture is never read where it is drawn into.)
target_compile_definitions(stategine_looks PUBLIC SG_WEBGPU=1)
target_compile_definitions(stategine_native PUBLIC SG_WEBGPU=1)
