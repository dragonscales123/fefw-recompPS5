# SPDX-License-Identifier: GPL-3.0-or-later
# Builds without Windows (compat/win32/README.md): Linux, where the runtime's own tests run, and the PlayStation 5 (the payload SDK's
# toolchain file, ../ps5/README.md in the repository root). Included by CMakeLists.txt when the target is not Windows.
set(_compat "${CMAKE_CURRENT_SOURCE_DIR}/compat")
set(NXRT_PS5 OFF)
if(CMAKE_CXX_COMPILER MATCHES "prospero" OR PS5_PAYLOAD_SDK)
    set(NXRT_PS5 ON)
endif()
if(NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    message(FATAL_ERROR "a build without Windows needs clang")
endif()

# strict aliasing off: the sources count on MSVC's and clang-cl's rules (clang-cl has it off by default). Frame pointers: stackwalk.cpp.
add_compile_options("$<$<COMPILE_LANGUAGE:C,CXX>:-mcx16;-msse4.2;-mpclmul;-maes;-fno-strict-aliasing;-fno-omit-frame-pointer>")
# DWORD is 32 bits as on Windows, but no long there: %lu for one is right on Windows and prints the same here.
add_compile_options("$<$<COMPILE_LANGUAGE:C,CXX>:-Wno-format>")
if(NXRT_PS5)
    add_compile_options("$<$<COMPILE_LANGUAGE:C,CXX>:-march=znver2>")
else()
    # The library the PS5 SDK has too; the names of libstdc++'s headers clash with __try.
    add_compile_options("$<$<COMPILE_LANGUAGE:CXX>:-stdlib=libc++>")
    add_link_options(-stdlib=libc++ -fuse-ld=lld -Wl,-z,stack-size=67108864)
endif()
add_link_options(-Wl,--no-dependent-libraries)       # the sources' #pragma comment(lib, "winmm.lib") and the like

# A title (eboot.bin and its folder) in place of a payload: it gets a game's memory. ps5/README.md.
option(NXRT_PS5_TITLE "PlayStation 5: link executables as titles (needs PS5_Vulkan)" OFF)
if(NXRT_PS5 AND NXRT_PS5_TITLE)
    get_filename_component(_root "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
    set(NXRT_PS5_VULKAN_DIR "" CACHE PATH "PS5_Vulkan checkout with its RADV release archive")
    set(_link_conf "${CMAKE_BINARY_DIR}/ps5-link.conf")
    file(WRITE "${_link_conf}"
        "vulkan='${NXRT_PS5_VULKAN_DIR}'\nsdk='${PS5_PAYLOAD_SDK}'\nsource='${_root}'\n"
        "dist='${CMAKE_BINARY_DIR}/dist'\nwork='${CMAKE_BINARY_DIR}/ps5-link'\n"
        "title_fefw=\"PPSA99215|Fortune's Weave Recomp\"\ntitle_nxrt_tests='PPSA99216|FEFW Recomp Tests'\n")
    set(CMAKE_CXX_LINK_EXECUTABLE "bash \"${_root}/ps5/link-title.sh\" \"${_link_conf}\" <TARGET> <OBJECTS> <LINK_LIBRARIES>")
    add_compile_definitions(NXRT_PS5_TITLE)
endif()

file(GLOB _nxwin "${_compat}/win32/src/*.cpp")
if(NXRT_PS5)
    list(FILTER _nxwin EXCLUDE REGEX "host_linux[.]cpp$")
else()
    list(FILTER _nxwin EXCLUDE REGEX "host_ps5[.]cpp$")
endif()
if(NXRT_PS5)
    list(APPEND _nxwin "${_compat}/ps5/setjmp.cpp")
endif()
add_library(nxwin STATIC ${_nxwin})
target_include_directories(nxwin PUBLIC "${_compat}/win32/include")
# Names the sources use without a header (nxwin_crt.h says which): C++ files of this project only, so PUBLIC on nxwin and not global.
target_compile_options(nxwin PUBLIC "$<$<COMPILE_LANGUAGE:CXX>:SHELL:-include nxwin_crt.h>")
target_compile_options(nxwin PRIVATE -Wall -Wextra)
if(NOT NXRT_PS5)
    find_package(Threads REQUIRED)
    target_link_libraries(nxwin PUBLIC Threads::Threads ${CMAKE_DL_LIBS})
else()
    target_link_libraries(nxwin PUBLIC ps5platform SceAudioOut)     # the SDK's platform library (direct memory), the console's audio
endif()

# Files over a Windows library, and what stands in for them.
function(nxrt_compat_sources var)
    set(l ${${var}})
    list(FILTER l EXCLUDE REGEX "/src/(services/audio_devices|services/audio_xaudio2|media/movie_mf)[.]cpp$")
    file(GLOB host CONFIGURE_DEPENDS "${PROJECT_SOURCE_DIR}/compat/host/*.cpp")
    if(NOT NXRT_BUILD_GFX)
        list(APPEND host "${PROJECT_SOURCE_DIR}/compat/nogfx/no_gfx.cpp")
    endif()
    set(${var} ${l} ${host} PARENT_SCOPE)
endfunction()

# Tests of those files (XAudio2, Media Foundation) and of how MSVC throws C++ exceptions (as a Windows exception: not here).
function(nxrt_compat_tests target)
    get_target_property(l ${target} SOURCES)
    list(FILTER l EXCLUDE REGEX "/tests/(test_svc_xaudio2|test_movie_mf|test_render_throw_veh)[.]cpp$")
    if(NOT NXRT_BUILD_GFX)
        list(FILTER l EXCLUDE REGEX "/tests/(test_texture_pool_readiness|test_prewarm_detach)[.]cpp$")     # includes the Vulkan headers
    endif()
    set_target_properties(${target} PROPERTIES SOURCES "${l}")
endfunction()

# An executable of such a build: at a fixed low address, with the map symbols.cpp reads next to it.
find_package(Python3 REQUIRED COMPONENTS Interpreter)
find_program(NXRT_LLVM_NM NAMES llvm-nm llvm-nm-20 llvm-nm-19 llvm-nm-18 nm)
function(nxrt_compat_executable target)
    if(NOT NXRT_PS5)
        target_link_options(${target} PRIVATE -no-pie)
    elseif(NXRT_PS5_TITLE)
        target_sources(${target} PRIVATE "${PROJECT_SOURCE_DIR}/compat/ps5/title.cpp")
    endif()
    add_custom_command(TARGET ${target} POST_BUILD
        COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/scripts/elf_map.py" "$<TARGET_FILE:${target}>" "$<TARGET_FILE:${target}>.map" "${NXRT_LLVM_NM}"
        VERBATIM)
endfunction()
