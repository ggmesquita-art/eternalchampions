cmake_minimum_required(VERSION 3.16)
project(EternalChampionsRecomp VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)
set(GENESIS_NATIVE_IPO "OFF" CACHE STRING "" FORCE)

option(EC_GEN_DEV_TRACE "Compila os traces de som dev (chip_ring/snd_ring, F12/--snd-dump)" OFF)

find_package(SDL3 3.4 QUIET CONFIG)
if(NOT SDL3_FOUND)
    include(FetchContent)
    set(SDL_SHARED ON CACHE BOOL "" FORCE)
    set(SDL_STATIC OFF CACHE BOOL "" FORCE)
    set(SDL_TESTS OFF CACHE BOOL "" FORCE)
    set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
    set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(SDL3
        GIT_REPOSITORY https://github.com/libsdl-org/SDL.git
        GIT_TAG        release-3.4.22
        GIT_SHALLOW    TRUE
    )
    FetchContent_MakeAvailable(SDL3)
endif()
find_package(PNG REQUIRED)

set(RECOMP_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../segagenesisrecomp")
include("${RECOMP_ROOT}/cmake/GenesisRecompGenerated.cmake")

genesisrecomp_add_generated_sources(
    EC_GEN_SOURCES
    ec
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "../roms/eternal_champions_us.gen"
)

genesisrecomp_runner_sources(RUNNER_SOURCES TRACE ON)

# Mode B+ GPU Compute Shaders (DXIL + SPIR-V + MSL)
set(EC_SHADER_SRC_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../neural/infer/shaders")
set(EC_SHADER_OUT_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated/shaders")
set(EC_BPLUS_SHADERS_H "${CMAKE_CURRENT_BINARY_DIR}/generated/bplus_gpu_shaders.h")
file(MAKE_DIRECTORY "${EC_SHADER_OUT_DIR}")

set(EC_DXC_EXECUTABLE "" CACHE FILEPATH "Path to DXC compiler with SPIR-V support")
set(_ec_dxc "${EC_DXC_EXECUTABLE}")
if(NOT _ec_dxc)
    find_program(EC_SYSTEM_DXC NAMES dxc)
    if(EC_SYSTEM_DXC)
        set(_dxc_probe_hlsl "${CMAKE_CURRENT_BINARY_DIR}/_dxc_probe.hlsl")
        set(_dxc_probe_spv  "${CMAKE_CURRENT_BINARY_DIR}/_dxc_probe.spv")
        file(WRITE "${_dxc_probe_hlsl}" "[numthreads(1,1,1)] void main(){}\n")
        execute_process(
            COMMAND "${EC_SYSTEM_DXC}" -spirv -fspv-target-env=vulkan1.1 -T cs_6_0 -E main -Fo "${_dxc_probe_spv}" "${_dxc_probe_hlsl}"
            RESULT_VARIABLE _dxc_probe_rc
            OUTPUT_QUIET ERROR_QUIET
        )
        file(REMOVE "${_dxc_probe_hlsl}" "${_dxc_probe_spv}")
        if(_dxc_probe_rc EQUAL 0)
            set(_ec_dxc "${EC_SYSTEM_DXC}")
        endif()
    endif()
    if(NOT _ec_dxc AND NOT APPLE)
        include(FetchContent)
        if(WIN32)
            FetchContent_Declare(ec_dxc
                URL https://github.com/microsoft/DirectXShaderCompiler/releases/download/v1.10.2611/dxc_2026_11_26.zip
                DOWNLOAD_EXTRACT_TIMESTAMP TRUE
            )
            FetchContent_MakeAvailable(ec_dxc)
            if(CMAKE_HOST_SYSTEM_PROCESSOR MATCHES "ARM64|aarch64")
                set(_ec_dxc "${ec_dxc_SOURCE_DIR}/bin/arm64/dxc.exe")
            else()
                set(_ec_dxc "${ec_dxc_SOURCE_DIR}/bin/x64/dxc.exe")
            endif()
        elseif(UNIX)
            FetchContent_Declare(ec_dxc
                URL https://github.com/microsoft/DirectXShaderCompiler/releases/download/v1.10.2611/linux_dxc_2026_11_25.x86_x64.tar.gz
                DOWNLOAD_EXTRACT_TIMESTAMP TRUE
            )
            FetchContent_MakeAvailable(ec_dxc)
            set(_ec_dxc "${ec_dxc_SOURCE_DIR}/bin/dxc")
        endif()
    endif()
endif()
if(NOT APPLE AND (NOT _ec_dxc OR NOT EXISTS "${_ec_dxc}"))
    message(FATAL_ERROR "SPIR-V capable DXC not found (${_ec_dxc}). Pass -DEC_DXC_EXECUTABLE=<path>.")
endif()

set(EC_SHADER_BINS "")
set(EC_SHADER_SRCS "")
foreach(sh IN ITEMS bplus_dedither bplus_conv3x3 bplus_upscale)
    list(APPEND EC_SHADER_SRCS "${EC_SHADER_SRC_DIR}/${sh}.metal")
    if(_ec_dxc)
        set(_hlsl "${EC_SHADER_SRC_DIR}/${sh}.hlsl")
        set(_dxil "${EC_SHADER_OUT_DIR}/${sh}.dxil")
        set(_spv  "${EC_SHADER_OUT_DIR}/${sh}.spv")
        if(sh STREQUAL "bplus_conv3x3")
            set(_sm_profile cs_6_2)
            set(_sm_extra -enable-16bit-types)
        else()
            set(_sm_profile cs_6_0)
            set(_sm_extra)
        endif()
        add_custom_command(
            OUTPUT "${_dxil}"
            COMMAND "${_ec_dxc}" -T ${_sm_profile} -E main ${_sm_extra} -O3 -Fo "${_dxil}" "${_hlsl}"
            DEPENDS "${_hlsl}"
            COMMENT "Compiling ${sh}.hlsl -> DXIL"
            VERBATIM
        )
        add_custom_command(
            OUTPUT "${_spv}"
            COMMAND "${_ec_dxc}" -spirv -fspv-target-env=vulkan1.1 -T ${_sm_profile} -E main ${_sm_extra} -O3 -Fo "${_spv}" "${_hlsl}"
            DEPENDS "${_hlsl}"
            COMMENT "Compiling ${sh}.hlsl -> SPIR-V"
            VERBATIM
        )
        list(APPEND EC_SHADER_BINS "${_dxil}" "${_spv}")
    endif()
endforeach()

add_custom_command(
    OUTPUT "${EC_BPLUS_SHADERS_H}"
    COMMAND ${CMAKE_COMMAND}
        "-DOUT_HEADER=${EC_BPLUS_SHADERS_H}"
        "-DSRC_DIR=${EC_SHADER_SRC_DIR}"
        "-DBIN_DIR=${EC_SHADER_OUT_DIR}"
        -P "${EC_SHADER_SRC_DIR}/embed_shader.cmake"
    DEPENDS "${EC_SHADER_SRC_DIR}/embed_shader.cmake" ${EC_SHADER_SRCS} ${EC_SHADER_BINS}
    COMMENT "Generating bplus_gpu_shaders.h"
    VERBATIM
)

# Mode C HD Compositor Graphics Shaders (DXIL + SPIR-V + MSL)
set(EC_HD_SHADER_SRC_DIR "${CMAKE_CURRENT_SOURCE_DIR}/shaders")
set(EC_HD_SHADER_OUT_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated/hd_shaders")
set(EC_HD_SHADERS_H "${CMAKE_CURRENT_BINARY_DIR}/generated/hd_gpu_shaders.h")
file(MAKE_DIRECTORY "${EC_HD_SHADER_OUT_DIR}")

set(EC_HD_SHADER_BINS "")
set(EC_HD_SHADER_SRCS "")
foreach(sh IN ITEMS hd_plane_vs hd_plane_fs hd_sprite_vs hd_sprite_fs)
    list(APPEND EC_HD_SHADER_SRCS "${EC_HD_SHADER_SRC_DIR}/${sh}.metal")
    if(_ec_dxc)
        set(_hlsl "${EC_HD_SHADER_SRC_DIR}/${sh}.hlsl")
        set(_dxil "${EC_HD_SHADER_OUT_DIR}/${sh}.dxil")
        set(_spv  "${EC_HD_SHADER_OUT_DIR}/${sh}.spv")
        if(sh MATCHES "_vs$")
            set(_hd_profile vs_6_0)
        else()
            set(_hd_profile ps_6_0)
        endif()
        add_custom_command(
            OUTPUT "${_dxil}"
            COMMAND "${_ec_dxc}" -T ${_hd_profile} -E main -O3 -Fo "${_dxil}" "${_hlsl}"
            DEPENDS "${_hlsl}"
            COMMENT "Compiling ${sh}.hlsl -> DXIL"
            VERBATIM
        )
        add_custom_command(
            OUTPUT "${_spv}"
            COMMAND "${_ec_dxc}" -spirv -fspv-target-env=vulkan1.1 -T ${_hd_profile} -E main -O3 -Fo "${_spv}" "${_hlsl}"
            DEPENDS "${_hlsl}"
            COMMENT "Compiling ${sh}.hlsl -> SPIR-V"
            VERBATIM
        )
        list(APPEND EC_HD_SHADER_BINS "${_dxil}" "${_spv}")
    endif()
endforeach()

add_custom_command(
    OUTPUT "${EC_HD_SHADERS_H}"
    COMMAND ${CMAKE_COMMAND}
        "-DOUT_HEADER=${EC_HD_SHADERS_H}"
        "-DSRC_DIR=${EC_HD_SHADER_SRC_DIR}"
        "-DBIN_DIR=${EC_HD_SHADER_OUT_DIR}"
        -P "${EC_HD_SHADER_SRC_DIR}/embed_hd_shaders.cmake"
    DEPENDS "${EC_HD_SHADER_SRC_DIR}/embed_hd_shaders.cmake" ${EC_HD_SHADER_SRCS} ${EC_HD_SHADER_BINS}
    COMMENT "Generating hd_gpu_shaders.h"
    VERBATIM
)

# Optical Flow Frame Generation Compute Shaders (DXIL + SPIR-V + MSL)
set(EC_FG_SHADER_OUT_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated/fg_shaders")
set(EC_FG_SHADERS_H "${CMAKE_CURRENT_BINARY_DIR}/generated/fg_gpu_shaders.h")
file(MAKE_DIRECTORY "${EC_FG_SHADER_OUT_DIR}")

set(EC_FG_SHADER_BINS "")
set(EC_FG_SHADER_SRCS "")
foreach(sh IN ITEMS fg_luma_down fg_flow_search fg_flow_smooth fg_warp)
    list(APPEND EC_FG_SHADER_SRCS "${EC_HD_SHADER_SRC_DIR}/${sh}.metal")
    if(_ec_dxc)
        set(_hlsl "${EC_HD_SHADER_SRC_DIR}/${sh}.hlsl")
        set(_dxil "${EC_FG_SHADER_OUT_DIR}/${sh}.dxil")
        set(_spv  "${EC_FG_SHADER_OUT_DIR}/${sh}.spv")
        add_custom_command(
            OUTPUT "${_dxil}"
            COMMAND "${_ec_dxc}" -T cs_6_0 -E main -O3 -Fo "${_dxil}" "${_hlsl}"
            DEPENDS "${_hlsl}"
            COMMENT "Compiling ${sh}.hlsl -> DXIL"
            VERBATIM
        )
        add_custom_command(
            OUTPUT "${_spv}"
            COMMAND "${_ec_dxc}" -spirv -fspv-target-env=vulkan1.1 -T cs_6_0 -E main -O3 -Fo "${_spv}" "${_hlsl}"
            DEPENDS "${_hlsl}"
            COMMENT "Compiling ${sh}.hlsl -> SPIR-V"
            VERBATIM
        )
        list(APPEND EC_FG_SHADER_BINS "${_dxil}" "${_spv}")
    endif()
endforeach()

add_custom_command(
    OUTPUT "${EC_FG_SHADERS_H}"
    COMMAND ${CMAKE_COMMAND}
        "-DOUT_HEADER=${EC_FG_SHADERS_H}"
        "-DSRC_DIR=${EC_HD_SHADER_SRC_DIR}"
        "-DBIN_DIR=${EC_FG_SHADER_OUT_DIR}"
        -P "${EC_HD_SHADER_SRC_DIR}/embed_fg_shaders.cmake"
    DEPENDS "${EC_HD_SHADER_SRC_DIR}/embed_fg_shaders.cmake" ${EC_FG_SHADER_SRCS} ${EC_FG_SHADER_BINS}
    COMMENT "Generating fg_gpu_shaders.h"
    VERBATIM
)

# RetroArch .slang Shader Chain Builtins (SPIR-V + DXIL + MSL via glslangValidator + spirv-cross + dxc)
find_package(Python3 REQUIRED COMPONENTS Interpreter)

set(EC_GLSLANG_EXECUTABLE "" CACHE FILEPATH "Path to glslangValidator")
set(_ec_glslang "${EC_GLSLANG_EXECUTABLE}")
if(NOT _ec_glslang)
    find_program(EC_SYSTEM_GLSLANG NAMES glslangValidator glslang)
    if(EC_SYSTEM_GLSLANG)
        set(_ec_glslang "${EC_SYSTEM_GLSLANG}")
    else()
        include(FetchContent)
        if(WIN32)
            if(CMAKE_HOST_SYSTEM_PROCESSOR MATCHES "ARM64|aarch64")
                FetchContent_Declare(ec_glslang
                    URL https://github.com/KhronosGroup/glslang/releases/download/16.7.0/glslang-16.7.0-windows-aarch64-release.zip
                    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
                )
            else()
                FetchContent_Declare(ec_glslang
                    URL https://github.com/KhronosGroup/glslang/releases/download/16.7.0/glslang-16.7.0-windows-x86_64-release.zip
                    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
                )
            endif()
            FetchContent_MakeAvailable(ec_glslang)
            if(EXISTS "${ec_glslang_SOURCE_DIR}/bin/glslangValidator.exe")
                set(_ec_glslang "${ec_glslang_SOURCE_DIR}/bin/glslangValidator.exe")
            else()
                set(_ec_glslang "${ec_glslang_SOURCE_DIR}/bin/glslang.exe")
            endif()
        elseif(APPLE)
            FetchContent_Declare(ec_glslang
                GIT_REPOSITORY https://github.com/KhronosGroup/glslang.git
                GIT_TAG        16.7.0
                GIT_SHALLOW    TRUE
            )
            set(ENABLE_GLSLANG_BINARIES ON CACHE BOOL "" FORCE)
            set(ENABLE_CTEST OFF CACHE BOOL "" FORCE)
            set(BUILD_TESTING OFF CACHE BOOL "" FORCE)
            FetchContent_MakeAvailable(ec_glslang)
            set(_ec_glslang "$<TARGET_FILE:glslang-standalone>")
        elseif(UNIX)
            FetchContent_Declare(ec_glslang
                URL https://github.com/KhronosGroup/glslang/releases/download/16.7.0/glslang-16.7.0-linux-x86_64-release.zip
                DOWNLOAD_EXTRACT_TIMESTAMP TRUE
            )
            FetchContent_MakeAvailable(ec_glslang)
            if(EXISTS "${ec_glslang_SOURCE_DIR}/bin/glslangValidator")
                set(_ec_glslang "${ec_glslang_SOURCE_DIR}/bin/glslangValidator")
            else()
                set(_ec_glslang "${ec_glslang_SOURCE_DIR}/bin/glslang")
            endif()
        endif()
    endif()
endif()

set(EC_SPIRV_CROSS_EXECUTABLE "" CACHE FILEPATH "Path to spirv-cross CLI")
set(_ec_spirv_cross "${EC_SPIRV_CROSS_EXECUTABLE}")
if(NOT _ec_spirv_cross)
    find_program(EC_SYSTEM_SPIRV_CROSS NAMES spirv-cross)
    if(EC_SYSTEM_SPIRV_CROSS)
        set(_ec_spirv_cross "${EC_SYSTEM_SPIRV_CROSS}")
    else()
        include(FetchContent)
        set(SPIRV_CROSS_CLI ON CACHE BOOL "" FORCE)
        set(SPIRV_CROSS_ENABLE_TESTS OFF CACHE BOOL "" FORCE)
        set(SPIRV_CROSS_C_API_GLSL OFF CACHE BOOL "" FORCE)
        set(SPIRV_CROSS_C_API_HLSL OFF CACHE BOOL "" FORCE)
        set(SPIRV_CROSS_C_API_MSL OFF CACHE BOOL "" FORCE)
        set(SPIRV_CROSS_C_API_CPP OFF CACHE BOOL "" FORCE)
        set(SPIRV_CROSS_C_API_REFLECT OFF CACHE BOOL "" FORCE)
        set(SPIRV_CROSS_SKIP_INSTALL ON CACHE BOOL "" FORCE)
        FetchContent_Declare(ec_spirv_cross
            GIT_REPOSITORY https://github.com/KhronosGroup/SPIRV-Cross.git
            GIT_TAG        main
            GIT_SHALLOW    TRUE
        )
        FetchContent_MakeAvailable(ec_spirv_cross)
        set(_ec_spirv_cross "$<TARGET_FILE:spirv-cross>")
    endif()
endif()

set(EC_SLANG_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../assets/shaders")
set(EC_SLANG_BUILTIN_SRCS
    "${EC_SLANG_ROOT}/ec/ec-dedither.slang"
    "${EC_SLANG_ROOT}/libretro-slang/fsr/fsr-pass0.slang"
    "${EC_SLANG_ROOT}/libretro-slang/fsr/fsr-pass1.slang"
    "${EC_SLANG_ROOT}/libretro-slang/anti-aliasing/fxaa.slang"
    "${EC_SLANG_ROOT}/libretro-slang/scalefx/scalefx-pass0.slang"
    "${EC_SLANG_ROOT}/libretro-slang/scalefx/scalefx-pass1.slang"
    "${EC_SLANG_ROOT}/libretro-slang/scalefx/scalefx-pass2.slang"
    "${EC_SLANG_ROOT}/libretro-slang/scalefx/scalefx-pass3.slang"
    "${EC_SLANG_ROOT}/libretro-slang/scalefx/scalefx-pass4.slang"
    "${EC_SLANG_ROOT}/libretro-slang/xbr/super-xbr/super-xbr-pass0.slang"
    "${EC_SLANG_ROOT}/libretro-slang/xbr/super-xbr/super-xbr-pass1.slang"
    "${EC_SLANG_ROOT}/libretro-slang/xbr/super-xbr/super-xbr-pass2.slang"
    "${EC_SLANG_ROOT}/libretro-slang/xbr/super-xbr/custom-jinc2-sharper.slang"
)
set(EC_SLANG_OUT_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated/slang_shaders")
set(EC_SHADER_CHAIN_BUILTINS_H "${CMAKE_CURRENT_BINARY_DIR}/generated/shader_chain_builtins.h")
set(_slang_dxc_arg "")
if(_ec_dxc)
    set(_slang_dxc_arg --dxc "${_ec_dxc}")
endif()
add_custom_command(
    OUTPUT "${EC_SHADER_CHAIN_BUILTINS_H}"
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/../tools/shaders/compile_slang.py"
        --glslang "${_ec_glslang}"
        --spirv-cross "${_ec_spirv_cross}"
        ${_slang_dxc_arg}
        --out-dir "${EC_SLANG_OUT_DIR}"
        --out-header "${EC_SHADER_CHAIN_BUILTINS_H}"
        --root "${EC_SLANG_ROOT}"
        ${EC_SLANG_BUILTIN_SRCS}
    DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/../tools/shaders/compile_slang.py"
        "${EC_SLANG_ROOT}/libretro-slang/fsr/ffx_a.h"
        "${EC_SLANG_ROOT}/libretro-slang/fsr/ffx_fsr1.h"
        ${EC_SLANG_BUILTIN_SRCS}
    COMMENT "Compiling 13 RetroArch .slang shaders -> SPIR-V/DXIL/MSL + shader_chain_builtins.h"
    VERBATIM
)

add_executable(EternalChampionsRecomp
    ec_spec.c
    ec_audio.c
    ec_boss.c
    ec_framegen.c
    ec_hd.c
    ec_hud_names.c
    ec_interp.c
    ec_pause.c
    ec_shader_chain.c
    ec_video.c
    ../neural/infer/ec_bplus_gpu.c
    ../neural/infer/ec_bplus_ort.c
    "${EC_BPLUS_SHADERS_H}"
    "${EC_HD_SHADERS_H}"
    "${EC_FG_SHADERS_H}"
    "${EC_SHADER_CHAIN_BUILTINS_H}"
    ${EC_GEN_SOURCES}
    ${RUNNER_SOURCES}
)

target_include_directories(EternalChampionsRecomp PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${CMAKE_CURRENT_SOURCE_DIR}/../neural/infer"
    "${CMAKE_CURRENT_BINARY_DIR}/generated"
    "${EC_GEN_SOURCES_DIR}"
    "${RECOMP_ROOT}/runner"
    "${RECOMP_ROOT}/runner/include"
    "${RECOMP_ROOT}/runner/video"
    "${RECOMP_ROOT}/runner/audio"
    "${RECOMP_ROOT}/runner/external/ymfm/src"
    "${RECOMP_ROOT}/runner/external/superzazu"
    "${RECOMP_ROOT}/runner/external/clowncommon"
    "${RECOMP_ROOT}/runner/external/minicoro"
    "${RECOMP_ROOT}/runner/external/xxhash"
    "${RECOMP_ROOT}/recompiler/src"
    "${RECOMP_ROOT}/external/m68k-recomp-core/common"
    "${RECOMP_ROOT}/external/m68k-recomp-core/profiles/genesis"
)

target_compile_definitions(EternalChampionsRecomp PRIVATE
    RECOMP_LAUNCHER=0
    GENESIS_HAS_RECOMP_NET=0
)
if(EC_GEN_DEV_TRACE)
    target_compile_definitions(EternalChampionsRecomp PRIVATE GEN_DEV_TRACE)
endif()

target_link_libraries(EternalChampionsRecomp PRIVATE
    SDL3::SDL3
    PNG::PNG
)
if(UNIX)
    target_link_libraries(EternalChampionsRecomp PRIVATE m pthread dl)
endif()
if(WIN32)
    add_custom_command(TARGET EternalChampionsRecomp POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "$<TARGET_FILE:SDL3::SDL3>"
            "$<TARGET_FILE_DIR:EternalChampionsRecomp>")
endif()
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    set_target_properties(EternalChampionsRecomp PROPERTIES
        BUILD_RPATH "$ORIGIN"
        INSTALL_RPATH "$ORIGIN")
endif()

genesisrecomp_runner_target(EternalChampionsRecomp)
if(APPLE)
    # espaco no cabecalho Mach-O para o packaging/macos/package.sh reescrever os caminhos das dylibs
    target_link_options(EternalChampionsRecomp PRIVATE -Wl,-headerpad_max_install_names)
endif()

# Launcher (EternalChampions.exe): frontend proprio, SDL3 + libpng, sem tocar no jogo.
option(EC_BUILD_LAUNCHER "Compila o EternalChampions.exe (launcher)" ON)
if(EC_BUILD_LAUNCHER)
    add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../launcher ${CMAKE_BINARY_DIR}/launcher_build)
endif()
