cmake_minimum_required(VERSION 3.24)
project(PiEngine VERSION 2027.1.0.14 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(WIN32 AND MSVC)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>DLL")
    add_compile_options(/permissive- /Zc:__cplusplus /utf-8)
    add_compile_definitions(UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
elseif(UNIX)
    add_compile_options(-fPIC)
endif()

if(ANDROID)
    message(STATUS "Configuring Pi Engine for Android (${ANDROID_ABI}, API ${ANDROID_PLATFORM})")
elseif(APPLE)
    message(STATUS "Configuring Pi Engine for macOS (${CMAKE_OSX_ARCHITECTURES})")
elseif(UNIX)
    message(STATUS "Configuring Pi Engine for Linux")
endif()

list(PREPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")

# ------------------------------------------------------------------------------
# Third-party: zlib v1.3.1 (static compression library)
# ------------------------------------------------------------------------------
set(ZLIB_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(SKIP_INSTALL_ALL ON CACHE BOOL "" FORCE)
add_subdirectory(ThirdParty/zlib ${CMAKE_BINARY_DIR}/ThirdParty/zlib EXCLUDE_FROM_ALL)

# ------------------------------------------------------------------------------
# Third-party: libpng v1.6.59 (static PNG decoder/encoder backed by zlib)
# ------------------------------------------------------------------------------
set(PNG_SHARED OFF CACHE BOOL "" FORCE)
set(PNG_STATIC ON CACHE BOOL "" FORCE)
set(PNG_TESTS OFF CACHE BOOL "" FORCE)
set(PNG_TOOLS OFF CACHE BOOL "" FORCE)
set(SKIP_INSTALL_LIBRARIES ON CACHE BOOL "" FORCE)
set(SKIP_INSTALL_HEADERS ON CACHE BOOL "" FORCE)
set(SKIP_INSTALL_EXPORT ON CACHE BOOL "" FORCE)
add_subdirectory(ThirdParty/libpng ${CMAKE_BINARY_DIR}/ThirdParty/libpng EXCLUDE_FROM_ALL)

# ------------------------------------------------------------------------------
# Third-party: FreeType 2.13.3 (static font rasterizer)
# ------------------------------------------------------------------------------
set(FT_DISABLE_HARFBUZZ ON CACHE BOOL "" FORCE)
set(FT_DISABLE_BZIP2 ON CACHE BOOL "" FORCE)
set(FT_DISABLE_BROTLI ON CACHE BOOL "" FORCE)
set(FT_DISABLE_PNG ON CACHE BOOL "" FORCE)
set(FT_DISABLE_ZLIB OFF CACHE BOOL "" FORCE)
set(FT_REQUIRE_ZLIB ON CACHE BOOL "" FORCE)
add_subdirectory(ThirdParty/freetype ${CMAKE_BINARY_DIR}/ThirdParty/freetype EXCLUDE_FROM_ALL)

# ------------------------------------------------------------------------------
# Third-party: Google Draco 1.5.9 (static mesh compression)
# ------------------------------------------------------------------------------
set(DRACO_TESTS OFF CACHE BOOL "" FORCE)
set(DRACO_JS_GLUE OFF CACHE BOOL "" FORCE)
set(DRACO_WASM OFF CACHE BOOL "" FORCE)
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
add_subdirectory(ThirdParty/draco ${CMAKE_BINARY_DIR}/ThirdParty/draco EXCLUDE_FROM_ALL)

# ------------------------------------------------------------------------------
# Third-party: Imath v3.1.12 + Alembic 1.8.13 (static, Ogawa backend, no HDF5)
# ------------------------------------------------------------------------------
set(IMATH_INSTALL ON CACHE BOOL "" FORCE)
set(PYTHON OFF CACHE BOOL "" FORCE)
set(BUILD_TESTING OFF CACHE BOOL "" FORCE)
add_subdirectory(ThirdParty/Imath ${CMAKE_BINARY_DIR}/ThirdParty/Imath EXCLUDE_FROM_ALL)

set(USE_HDF5 OFF CACHE BOOL "" FORCE)
set(USE_BINARIES OFF CACHE BOOL "" FORCE)
set(USE_TESTS OFF CACHE BOOL "" FORCE)
set(USE_EXAMPLES OFF CACHE BOOL "" FORCE)
set(USE_PYALEMBIC OFF CACHE BOOL "" FORCE)
set(ALEMBIC_SHARED_LIBS OFF CACHE BOOL "" FORCE)
set(ALEMBIC_DEBUG_WARNINGS_AS_ERRORS OFF CACHE BOOL "" FORCE)
set(QUIET ON CACHE BOOL "" FORCE)
add_subdirectory(ThirdParty/alembic ${CMAKE_BINARY_DIR}/ThirdParty/alembic EXCLUDE_FROM_ALL)
target_include_directories(Alembic PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/Imath/src
    ${CMAKE_BINARY_DIR}/ThirdParty/Imath/config
)

# ------------------------------------------------------------------------------
# Third-party: Lua 5.4.7 (compiled as C++ so Lua errors use native C++ exceptions
# instead of C longjmp across C++ frames â€” fixes 0xC0000374 heap corruption!)
# ------------------------------------------------------------------------------
file(GLOB LUA_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/lua/*.c")
list(REMOVE_ITEM LUA_SOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/lua/lua.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/lua/luac.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/lua/onelua.c"
)
set_source_files_properties(${LUA_SOURCES} PROPERTIES LANGUAGE CXX)
add_library(lua_static STATIC ${LUA_SOURCES})
target_include_directories(lua_static PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/lua)
if(MSVC)
    target_compile_options(lua_static PRIVATE /W0 /EHsc)
    target_compile_definitions(lua_static PRIVATE _CRT_SECURE_NO_WARNINGS)
endif()

# ------------------------------------------------------------------------------
# Rust FFI bridge: pi_muss_ffi (omrcooking/muss 0.5.0 -> C ABI DLL)
# ------------------------------------------------------------------------------
set(PI_MUSS_FFI_DIR "${CMAKE_CURRENT_SOURCE_DIR}/Source/MussFFI")
set(PI_MUSS_FFI_TARGET_DIR "${PI_MUSS_FFI_DIR}/target/release")
if(WIN32)
    set(PI_MUSS_FFI_DLL "${PI_MUSS_FFI_TARGET_DIR}/pi_muss_ffi.dll")
    set(PI_MUSS_FFI_LIB "${PI_MUSS_FFI_TARGET_DIR}/pi_muss_ffi.dll.lib")
elseif(APPLE)
    set(PI_MUSS_FFI_DLL "${PI_MUSS_FFI_TARGET_DIR}/libpi_muss_ffi.dylib")
    set(PI_MUSS_FFI_LIB "${PI_MUSS_FFI_DLL}")
else()
    set(PI_MUSS_FFI_DLL "${PI_MUSS_FFI_TARGET_DIR}/libpi_muss_ffi.so")
    set(PI_MUSS_FFI_LIB "${PI_MUSS_FFI_DLL}")
endif()

find_program(CARGO_EXECUTABLE cargo HINTS "$ENV{USERPROFILE}/.cargo/bin" "$ENV{HOME}/.cargo/bin")
if(WIN32 AND CARGO_EXECUTABLE AND NOT EXISTS "${PI_MUSS_FFI_DLL}")
    execute_process(
        COMMAND "${CARGO_EXECUTABLE}" build --release --manifest-path "${PI_MUSS_FFI_DIR}/Cargo.toml"
        RESULT_VARIABLE _muss_ffi_res
    )
    if(NOT _muss_ffi_res EQUAL 0)
        message(FATAL_ERROR "Failed to build pi_muss_ffi Rust crate.")
    endif()
endif()

set(PI_HAS_MUSS_FFI FALSE)
if(NOT ANDROID AND EXISTS "${PI_MUSS_FFI_DLL}")
    add_library(pi_muss_ffi SHARED IMPORTED GLOBAL)
    if(WIN32)
        set_target_properties(pi_muss_ffi PROPERTIES
            IMPORTED_LOCATION "${PI_MUSS_FFI_DLL}"
            IMPORTED_IMPLIB "${PI_MUSS_FFI_LIB}"
            INTERFACE_INCLUDE_DIRECTORIES "${PI_MUSS_FFI_DIR}"
        )
    else()
        set_target_properties(pi_muss_ffi PROPERTIES
            IMPORTED_LOCATION "${PI_MUSS_FFI_DLL}"
            INTERFACE_INCLUDE_DIRECTORIES "${PI_MUSS_FFI_DIR}"
        )
    endif()
    set(PI_HAS_MUSS_FFI TRUE)
endif()

# ------------------------------------------------------------------------------
# Third-party: ufbx v0.25.0 (single C file FBX loader)
# ------------------------------------------------------------------------------
add_library(ufbx STATIC ThirdParty/ufbx/ufbx.c)
target_include_directories(ufbx PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/ufbx)
if(MSVC)
    target_compile_options(ufbx PRIVATE /W0)
endif()

# ------------------------------------------------------------------------------
# Phase 1 Third-party: meshoptimizer, MikkTSpace, SMOL-V
# ------------------------------------------------------------------------------
add_subdirectory(ThirdParty/meshoptimizer ${CMAKE_BINARY_DIR}/ThirdParty/meshoptimizer EXCLUDE_FROM_ALL)

add_library(mikktspace STATIC ThirdParty/mikktspace/mikktspace.c)
target_include_directories(mikktspace PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/mikktspace)
if(MSVC)
    target_compile_options(mikktspace PRIVATE /W0)
endif()

add_library(smolv STATIC ThirdParty/smol-v/source/smolv.cpp)
target_include_directories(smolv PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/smol-v/source)
if(MSVC)
    target_compile_options(smolv PRIVATE /W0)
endif()

# ------------------------------------------------------------------------------
# Phases 2-5 Third-party: xatlas, RectangleBinPack, LZ4, TinyXML2, libtess2, TLSF, tiny-regex-c
# ------------------------------------------------------------------------------
add_library(xatlas STATIC ThirdParty/xatlas/source/xatlas/xatlas.cpp)
target_include_directories(xatlas PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/xatlas/source/xatlas)
if(MSVC)
    target_compile_options(xatlas PRIVATE /W0)
else()
    target_compile_options(xatlas PRIVATE -w)
endif()

add_library(rectbinpack STATIC
    ThirdParty/RectangleBinPack/Rect.cpp
    ThirdParty/RectangleBinPack/MaxRectsBinPack.cpp
)
target_include_directories(rectbinpack PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/RectangleBinPack)
if(MSVC)
    target_compile_options(rectbinpack PRIVATE /W0)
else()
    target_compile_options(rectbinpack PRIVATE -w)
endif()

add_library(lz4 STATIC ThirdParty/lz4/lib/lz4.c)
target_include_directories(lz4 PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/lz4/lib)
if(MSVC)
    target_compile_options(lz4 PRIVATE /W0)
else()
    target_compile_options(lz4 PRIVATE -w)
endif()

add_library(tinyxml2 STATIC ThirdParty/tinyxml2/tinyxml2.cpp)
target_include_directories(tinyxml2 PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/tinyxml2)
if(MSVC)
    target_compile_options(tinyxml2 PRIVATE /W0)
else()
    target_compile_options(tinyxml2 PRIVATE -w)
endif()

add_library(libtess2 STATIC
    ThirdParty/libtess2/Source/bucketalloc.c
    ThirdParty/libtess2/Source/dict.c
    ThirdParty/libtess2/Source/geom.c
    ThirdParty/libtess2/Source/mesh.c
    ThirdParty/libtess2/Source/priorityq.c
    ThirdParty/libtess2/Source/sweep.c
    ThirdParty/libtess2/Source/tess.c
)
target_include_directories(libtess2 PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/libtess2/Include)
if(MSVC)
    target_compile_options(libtess2 PRIVATE /W0)
else()
    target_compile_options(libtess2 PRIVATE -w)
endif()

add_library(tlsf STATIC ThirdParty/tlsf/tlsf.c)
target_include_directories(tlsf PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/tlsf)
if(MSVC)
    target_compile_options(tlsf PRIVATE /W0)
else()
    target_compile_options(tlsf PRIVATE -w)
endif()

add_library(tinyregex STATIC ThirdParty/tiny-regex-c/re.c)
target_include_directories(tinyregex PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/tiny-regex-c)
if(MSVC)
    target_compile_options(tinyregex PRIVATE /W0)
else()
    target_compile_options(tinyregex PRIVATE -w)
endif()

# ------------------------------------------------------------------------------
# v2027.1.0f15 Third-party: SQLite 3.47.2, Box2D v2.4.2 (2D Paper2D ONLY — 3D is 100% PhysX 5.13.0)
# ------------------------------------------------------------------------------
add_library(sqlite3_static STATIC ThirdParty/sqlite/sqlite3.c)
target_include_directories(sqlite3_static PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/sqlite)
target_compile_definitions(sqlite3_static PRIVATE SQLITE_THREADSAFE=1)
if(MSVC)
    target_compile_options(sqlite3_static PRIVATE /W0)
else()
    target_compile_options(sqlite3_static PRIVATE -w)
endif()

set(BOX2D_BUILD_UNIT_TESTS OFF CACHE BOOL "" FORCE)
set(BOX2D_BUILD_TESTBED OFF CACHE BOOL "" FORCE)
set(BOX2D_BUILD_DOCS OFF CACHE BOOL "" FORCE)
add_subdirectory(ThirdParty/box2d ${CMAKE_BINARY_DIR}/ThirdParty/box2d EXCLUDE_FROM_ALL)
if(MSVC AND TARGET box2d)
    target_compile_options(box2d PRIVATE /W0)
elseif(TARGET box2d)
    target_compile_options(box2d PRIVATE -w)
endif()

# ------------------------------------------------------------------------------
# v2027.1.0f16 Third-party: Brotli, Recast & Detour, Clipper2, LibYAML, double-conversion
# ------------------------------------------------------------------------------
file(GLOB PI_BROTLI_SRCS
    "${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/brotli/c/common/*.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/brotli/c/dec/*.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/brotli/c/enc/*.c"
)
add_library(brotli_static STATIC ${PI_BROTLI_SRCS})
target_include_directories(brotli_static PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/brotli/c/include")
if(MSVC)
    target_compile_options(brotli_static PRIVATE /W0)
else()
    target_compile_options(brotli_static PRIVATE -w)
endif()

file(GLOB PI_RECAST_SRCS
    "${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/recastnavigation/Recast/Source/*.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/recastnavigation/Detour/Source/*.cpp"
)
add_library(recast_detour STATIC ${PI_RECAST_SRCS})
target_include_directories(recast_detour PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/recastnavigation/Recast/Include"
    "${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/recastnavigation/Detour/Include"
)
if(MSVC)
    target_compile_options(recast_detour PRIVATE /W0)
else()
    target_compile_options(recast_detour PRIVATE -w)
endif()

file(GLOB PI_CLIPPER2_SRCS
    "${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/Clipper2/CPP/Clipper2Lib/src/*.cpp"
)
add_library(clipper2_static STATIC ${PI_CLIPPER2_SRCS})
target_include_directories(clipper2_static PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/Clipper2/CPP/Clipper2Lib/include"
)
if(MSVC)
    target_compile_options(clipper2_static PRIVATE /W0)
else()
    target_compile_options(clipper2_static PRIVATE -w)
endif()

file(GLOB PI_LIBYAML_SRCS
    "${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/libyaml/src/*.c"
)
add_library(libyaml_static STATIC ${PI_LIBYAML_SRCS})
target_include_directories(libyaml_static PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/libyaml/include")
target_compile_definitions(libyaml_static
    PUBLIC YAML_DECLARE_STATIC
    PRIVATE YAML_VERSION_MAJOR=0 YAML_VERSION_MINOR=2 YAML_VERSION_PATCH=5 YAML_VERSION_STRING="0.2.5"
)
if(MSVC)
    target_compile_options(libyaml_static PRIVATE /W0)
else()
    target_compile_options(libyaml_static PRIVATE -w)
endif()

file(GLOB PI_DBLCONV_SRCS
    "${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/double-conversion/double-conversion/*.cc"
)
add_library(double_conversion_static STATIC ${PI_DBLCONV_SRCS})
target_include_directories(double_conversion_static PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/double-conversion")
if(MSVC)
    target_compile_options(double_conversion_static PRIVATE /W0)
else()
    target_compile_options(double_conversion_static PRIVATE -w)
endif()

# ------------------------------------------------------------------------------
# v2027.1.0f17 Third-party: Yoga Layout v3.2.0, LMDB, sparsehash
# ------------------------------------------------------------------------------
add_subdirectory(ThirdParty/yoga/yoga ${CMAKE_BINARY_DIR}/ThirdParty/yoga EXCLUDE_FROM_ALL)
if(MSVC AND TARGET yogacore)
    target_compile_options(yogacore PRIVATE /W0)
elseif(TARGET yogacore)
    target_compile_options(yogacore PRIVATE -w)
endif()

add_library(lmdb_static STATIC
    ThirdParty/lmdb/libraries/liblmdb/mdb.c
    ThirdParty/lmdb/libraries/liblmdb/midl.c
)
target_include_directories(lmdb_static PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/lmdb/libraries/liblmdb")
if(WIN32)
    target_compile_definitions(lmdb_static PRIVATE NTSTATUS=long)
endif()
if(MSVC)
    target_compile_options(lmdb_static PRIVATE /W0)
else()
    target_compile_options(lmdb_static PRIVATE -w)
endif()

# ------------------------------------------------------------------------------
# v2027.1.0f18 Third-party: etcpak (ETC2 + bc7enc BC7), easywsclient, libogg, libvorbis
# ------------------------------------------------------------------------------
add_library(etcpak_core STATIC
    ThirdParty/etcpak/ProcessRGB.cpp
    ThirdParty/etcpak/Tables.cpp
    ThirdParty/etcpak/bc7enc.cpp
)
target_include_directories(etcpak_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/etcpak")
if(MSVC)
    target_compile_options(etcpak_core PRIVATE /W0)
else()
    target_compile_options(etcpak_core PRIVATE -w)
endif()

add_library(easywsclient_static STATIC ThirdParty/easywsclient/easywsclient.cpp)
target_include_directories(easywsclient_static PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/easywsclient")
if(MSVC)
    target_compile_options(easywsclient_static PRIVATE /W0)
else()
    target_compile_options(easywsclient_static PRIVATE -w)
endif()

set(BUILD_TESTING OFF CACHE BOOL "" FORCE)
set(INSTALL_DOCS OFF CACHE BOOL "" FORCE)
add_subdirectory(ThirdParty/ogg ${CMAKE_BINARY_DIR}/ThirdParty/ogg EXCLUDE_FROM_ALL)
if(MSVC AND TARGET ogg)
    target_compile_options(ogg PRIVATE /W0)
elseif(TARGET ogg)
    target_compile_options(ogg PRIVATE -w)
endif()

# ------------------------------------------------------------------------------
# v2027.1.0f19 Third-party: libvorbis, standalone Asio, astc-encoder
# ------------------------------------------------------------------------------
set(INSTALL_CMAKE_PACKAGE_MODULE OFF CACHE BOOL "" FORCE)
add_subdirectory(ThirdParty/vorbis ${CMAKE_BINARY_DIR}/ThirdParty/vorbis EXCLUDE_FROM_ALL)
foreach(_vlib vorbis vorbisenc vorbisfile)
    if(MSVC AND TARGET ${_vlib})
        target_compile_options(${_vlib} PRIVATE /W0)
    elseif(TARGET ${_vlib})
        target_compile_options(${_vlib} PRIVATE -w)
    endif()
endforeach()

set(ASTCENC_CLI OFF CACHE BOOL "" FORCE)
set(ASTCENC_WERROR OFF CACHE BOOL "" FORCE)
set(ASTCENC_UNITTEST OFF CACHE BOOL "" FORCE)
if(WIN32 OR CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64")
    set(ASTCENC_ISA_SSE41 ON CACHE BOOL "" FORCE)
else()
    set(ASTCENC_ISA_NEON ON CACHE BOOL "" FORCE)
endif()
add_subdirectory(ThirdParty/astc-encoder ${CMAKE_BINARY_DIR}/ThirdParty/astc-encoder EXCLUDE_FROM_ALL)

# ------------------------------------------------------------------------------
# v2027.1.0f20 Third-party: SPIRV-Cross (SPIR-V -> GLSL / HLSL / Metal MSL)
# ------------------------------------------------------------------------------
set(SPIRV_CROSS_CLI OFF CACHE BOOL "" FORCE)
set(SPIRV_CROSS_ENABLE_TESTS OFF CACHE BOOL "" FORCE)
set(SPIRV_CROSS_ENABLE_REFLECT OFF CACHE BOOL "" FORCE)
set(SPIRV_CROSS_ENABLE_C_API OFF CACHE BOOL "" FORCE)
set(SPIRV_CROSS_ENABLE_UTIL OFF CACHE BOOL "" FORCE)
set(SPIRV_CROSS_ENABLE_CPP OFF CACHE BOOL "" FORCE)
add_subdirectory(ThirdParty/SPIRV-Cross ${CMAKE_BINARY_DIR}/ThirdParty/SPIRV-Cross EXCLUDE_FROM_ALL)
foreach(_sclib spirv-cross-core spirv-cross-glsl spirv-cross-hlsl spirv-cross-msl)
    if(MSVC AND TARGET ${_sclib})
        target_compile_options(${_sclib} PRIVATE /W0)
    elseif(TARGET ${_sclib})
        target_compile_options(${_sclib} PRIVATE -w)
    endif()
endforeach()

# ------------------------------------------------------------------------------
# v2027.1.0f22 Third-party: mbed TLS v3.6.2 (mbedcrypto) + DirectXTex (Windows)
# ------------------------------------------------------------------------------
set(ENABLE_TESTING OFF CACHE BOOL "" FORCE)
set(ENABLE_PROGRAMS OFF CACHE BOOL "" FORCE)
set(MBEDTLS_FATAL_WARNINGS OFF CACHE BOOL "" FORCE)
add_subdirectory(ThirdParty/mbedtls ${CMAKE_BINARY_DIR}/ThirdParty/mbedtls EXCLUDE_FROM_ALL)
if(MSVC AND TARGET mbedcrypto)
    target_compile_options(mbedcrypto PRIVATE /W0)
elseif(TARGET mbedcrypto)
    target_compile_options(mbedcrypto PRIVATE -w)
endif()

if(WIN32)
    set(BUILD_TOOLS OFF CACHE BOOL "" FORCE)
    set(BUILD_SAMPLE OFF CACHE BOOL "" FORCE)
    set(BUILD_DX12 ON CACHE BOOL "" FORCE)
    set(BUILD_DX11 ON CACHE BOOL "" FORCE)
    add_subdirectory(ThirdParty/DirectXTex ${CMAKE_BINARY_DIR}/ThirdParty/DirectXTex EXCLUDE_FROM_ALL)
    if(MSVC AND TARGET DirectXTex)
        target_compile_options(DirectXTex PRIVATE /W0)
    endif()
endif()

# ------------------------------------------------------------------------------
# v2027.1.0f23 Third-party: HarfBuzz (complex text shaping)
# ------------------------------------------------------------------------------
set(HB_HAVE_FREETYPE OFF CACHE BOOL "" FORCE)
set(HB_HAVE_GLIB OFF CACHE BOOL "" FORCE)
set(HB_HAVE_GOBJECT OFF CACHE BOOL "" FORCE)
set(HB_HAVE_ICU OFF CACHE BOOL "" FORCE)
set(HB_BUILD_UTILS OFF CACHE BOOL "" FORCE)
set(HB_BUILD_SUBSET OFF CACHE BOOL "" FORCE)
set(HB_BUILD_TESTS OFF CACHE BOOL "" FORCE)
add_subdirectory(ThirdParty/harfbuzz ${CMAKE_BINARY_DIR}/ThirdParty/harfbuzz EXCLUDE_FROM_ALL)
if(MSVC AND TARGET harfbuzz)
    target_compile_options(harfbuzz PRIVATE /W0)
elseif(TARGET harfbuzz)
    target_compile_options(harfbuzz PRIVATE -w)
endif()

# ------------------------------------------------------------------------------
# v2027.1.0f24 Third-party: Khronos glslang (runtime GLSL -> SPIR-V compiler)
# ------------------------------------------------------------------------------
set(ENABLE_OPT OFF CACHE BOOL "" FORCE)
set(ENABLE_CTEST OFF CACHE BOOL "" FORCE)
set(ENABLE_GLSLANG_BINARIES OFF CACHE BOOL "" FORCE)
set(GLSLANG_TESTS OFF CACHE BOOL "" FORCE)
set(GLSLANG_ENABLE_INSTALL OFF CACHE BOOL "" FORCE)
add_subdirectory(ThirdParty/glslang ${CMAKE_BINARY_DIR}/ThirdParty/glslang EXCLUDE_FROM_ALL)
foreach(_glib glslang SPIRV glslang-default-resource-limits)
    if(MSVC AND TARGET ${_glib})
        target_compile_options(${_glib} PRIVATE /W0)
    elseif(TARGET ${_glib})
        target_compile_options(${_glib} PRIVATE -w)
    endif()
endforeach()

# ------------------------------------------------------------------------------
# v2027.1.0f44 Third-party: libatomic_ops lock-free atomic primitives
# ------------------------------------------------------------------------------
add_library(atomic_ops_static STATIC
    ThirdParty/libatomic_ops/src/atomic_ops.c
    ThirdParty/libatomic_ops/src/atomic_ops_stack.c
)
target_include_directories(atomic_ops_static PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/libatomic_ops/src")
if(MSVC)
    target_compile_options(atomic_ops_static PRIVATE /W0)
else()
    target_compile_options(atomic_ops_static PRIVATE -w)
endif()

# ------------------------------------------------------------------------------
# v2027.1.0f43 Third-party: c99-snprintf portable formatter
# ------------------------------------------------------------------------------
add_library(pi_snprintf STATIC ThirdParty/snprintf/snprintf.c)
target_include_directories(pi_snprintf PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/snprintf")
target_compile_definitions(pi_snprintf PRIVATE
    HAVE_STDARG_H=1
    HAVE_FLOAT_H=1
    HAVE_STDDEF_H=1
    HAVE_STDINT_H=1
    HAVE_STDLIB_H=1
    HAVE_STRING_H=1
    HAVE_LIMITS_H=1
)
if(MSVC)
    target_compile_options(pi_snprintf PRIVATE /W0)
else()
    target_compile_options(pi_snprintf PRIVATE -w)
endif()

# ------------------------------------------------------------------------------
# v2027.1.0f41 Third-party: libwebm (mkvmuxer / mkvparser)
# ------------------------------------------------------------------------------
add_library(libwebm_static STATIC
    ThirdParty/libwebm/mkvmuxer/mkvmuxer.cc
    ThirdParty/libwebm/mkvmuxer/mkvmuxerutil.cc
    ThirdParty/libwebm/mkvmuxer/mkvwriter.cc
    ThirdParty/libwebm/mkvparser/mkvparser.cc
    ThirdParty/libwebm/mkvparser/mkvreader.cc
)
target_include_directories(libwebm_static PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/libwebm")
if(MSVC)
    target_compile_options(libwebm_static PRIVATE /W0)
else()
    target_compile_options(libwebm_static PRIVATE -w)
endif()

# ------------------------------------------------------------------------------
# v2027.1.0f37 Third-party: libjpeg-turbo 3.0.4 (prebuilt static TurboJPEG w/ x86-64 SIMD)
# ------------------------------------------------------------------------------
set(PI_TURBOJPEG_LIB "${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/libjpeg-turbo/build_win64/turbojpeg-static.lib")
if(WIN32 AND EXISTS "${PI_TURBOJPEG_LIB}")
    set(PI_HAS_TURBOJPEG TRUE)
else()
    set(PI_HAS_TURBOJPEG FALSE)
endif()

# ------------------------------------------------------------------------------
# Third-party: SDL3 (static input/gamepad/events backend, no window/audio hijack)
# ------------------------------------------------------------------------------
set(SDL_SHARED OFF CACHE BOOL "" FORCE)
set(SDL_STATIC ON CACHE BOOL "" FORCE)
set(SDL_TESTS OFF CACHE BOOL "" FORCE)
set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
set(SDL_DISABLE_INSTALL ON CACHE BOOL "" FORCE)
set(SDL_AUDIO OFF CACHE BOOL "" FORCE)
if(ANDROID)
    set(SDL_VIDEO ON CACHE BOOL "" FORCE)
else()
    set(SDL_VIDEO OFF CACHE BOOL "" FORCE)
endif()
set(SDL_RENDER OFF CACHE BOOL "" FORCE)
set(SDL_GPU OFF CACHE BOOL "" FORCE)
set(SDL_CAMERA OFF CACHE BOOL "" FORCE)
set(SDL_DIALOG OFF CACHE BOOL "" FORCE)
set(SDL_TRAY OFF CACHE BOOL "" FORCE)
add_subdirectory(ThirdParty/SDL3 ${CMAKE_BINARY_DIR}/ThirdParty/SDL3 EXCLUDE_FROM_ALL)

# ------------------------------------------------------------------------------
# Third-party: NVIDIA PhysX 5.13.0 (static /MD Release CPU simulation)
# Pre-built in ThirdParty/PhysX/build_release/out/bin/win.x86_64.vc143.md/release
# ------------------------------------------------------------------------------
set(PI_PHYSX_INCLUDE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/PhysX/physx/include")
set(PI_PHYSX_LIB_DIR "${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/PhysX/build_release/out/bin/win.x86_64.vc143.md/release")
set(PI_PHYSX_ANDROID_LIB_DIR "${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/PhysX/build_android_arm64/lib")
set(PI_HAS_PHYSX FALSE)
if(WIN32 AND EXISTS "${PI_PHYSX_INCLUDE_DIR}/PxPhysicsAPI.h" AND EXISTS "${PI_PHYSX_LIB_DIR}/PhysX_static_64.lib")
    message(STATUS "NVIDIA PhysX 5 SDK enabled (${PI_PHYSX_LIB_DIR})")
    set(PI_HAS_PHYSX TRUE)
elseif(ANDROID AND ANDROID_ABI STREQUAL "arm64-v8a" AND EXISTS "${PI_PHYSX_INCLUDE_DIR}/PxPhysicsAPI.h" AND EXISTS "${PI_PHYSX_ANDROID_LIB_DIR}/libPhysX_static_64.a")
    set(PI_PHYSX_LIB_DIR "${PI_PHYSX_ANDROID_LIB_DIR}")
    message(STATUS "NVIDIA PhysX 5 SDK enabled for Android arm64-v8a (${PI_PHYSX_LIB_DIR})")
    set(PI_HAS_PHYSX TRUE)
else()
    message(WARNING "NVIDIA PhysX 5 prebuilt libs not found at ${PI_PHYSX_LIB_DIR}; compiling with PI_HAS_PHYSX=0.")
endif()

# Help CMake locate Qt6 if caller did not pass CMAKE_PREFIX_PATH.
if(WIN32 AND NOT DEFINED CMAKE_PREFIX_PATH AND EXISTS "C:/QtFramework/6.6.2/msvc2019_64")
    list(APPEND CMAKE_PREFIX_PATH "C:/QtFramework/6.6.2/msvc2019_64")
endif()

if(ANDROID)
    set(PI_HAS_QT6 FALSE)
elseif(WIN32)
    find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets Network Svg)
    set(PI_HAS_QT6 TRUE)
else()
    find_package(Qt6 QUIET COMPONENTS Core Gui Widgets Network Svg)
    set(PI_HAS_QT6 ${Qt6_FOUND})
endif()

function(pi_apply_warnings target_name)
    if(MSVC)
        target_compile_options(${target_name} PRIVATE /W4 /EHsc)
    else()
        target_compile_options(${target_name} PRIVATE -Wall -Wextra -Wno-unused-parameter)
    endif()
endfunction()

# ------------------------------------------------------------------------------
# PiCore (static library)
# ------------------------------------------------------------------------------
add_library(PiCore STATIC
    Source/Core/Logger.hpp
    Source/Core/Logger.cpp
    Source/Core/AsyncTaskQueue.hpp
    Source/Core/AsyncTaskQueue.cpp
    Source/Core/ConsoleVars.hpp
    Source/Core/ConsoleVars.cpp
    Source/Core/SaveGame.hpp
    Source/Core/SaveGame.cpp
    Source/Core/EnhancedInput.hpp
    Source/Core/EnhancedInput.cpp
    Source/Core/AiSystem.hpp
    Source/Core/AiSystem.cpp
    Source/Core/MovieRenderQueue.hpp
    Source/Core/MovieRenderQueue.cpp
    Source/Core/NetDriver.hpp
    Source/Core/NetDriver.cpp
    Source/Core/Scene.hpp
    Source/Core/Scene.cpp
    Source/Core/SceneSerializer.hpp
    Source/Core/SceneSerializer.cpp
    Source/Core/Animator.hpp
    Source/Core/Animator.cpp
    Source/Core/Spline.hpp
    Source/Core/Spline.cpp
    Source/Core/SplineMeshGenerator.hpp
    Source/Core/SplineMeshGenerator.cpp
    Source/Core/BuildingGenerator.hpp
    Source/Core/BuildingGenerator.cpp
    Source/Core/NavGrid.hpp
    Source/Core/NavGrid.cpp
    Source/Core/TimeOfDay.hpp
    Source/Core/TimeOfDay.cpp
    Source/Core/World.cpp
    Source/Core/EngineSelfTest.hpp
    Source/Core/EngineSelfTest.cpp
    Source/Core/MaterialAsset.hpp
    Source/Core/MaterialAsset.cpp
    Source/Core/TerrainGenerator.hpp
    Source/Core/TerrainGenerator.cpp
    Source/Core/TerrainSculptor.hpp
    Source/Core/TerrainSculptor.cpp
    Source/Core/EnvironmentScatter.hpp
    Source/Core/EnvironmentScatter.cpp
    Source/Core/PbrTextureGenerator.hpp
    Source/Core/PbrTextureGenerator.cpp
    Source/Core/Mesh.hpp
    Source/Core/Mesh.cpp
    Source/Core/MeshToolkit.hpp
    Source/Core/MeshToolkit.cpp
    Source/Core/AtlasToolkit.hpp
    Source/Core/AtlasToolkit.cpp
    Source/Core/DataToolkit.hpp
    Source/Core/DataToolkit.cpp
    Source/Core/UtilityToolkit.hpp
    Source/Core/UtilityToolkit.cpp
    Source/Core/SqliteDb.hpp
    Source/Core/SqliteDb.cpp
    Source/Core/Physics2DWorld.hpp
    Source/Core/Physics2DWorld.cpp
    Source/Core/RecastNavMesh.hpp
    Source/Core/RecastNavMesh.cpp
    Source/Core/DataFormatToolkit.hpp
    Source/Core/DataFormatToolkit.cpp
    Source/Core/UiCacheToolkit.hpp
    Source/Core/UiCacheToolkit.cpp
    Source/Core/TextureCompressToolkit.hpp
    Source/Core/TextureCompressToolkit.cpp
    Source/Core/NetAudioToolkit.hpp
    Source/Core/NetAudioToolkit.cpp
    Source/Core/ShaderCrossCompiler.hpp
    Source/Core/ShaderCrossCompiler.cpp
    Source/Core/CryptoToolkit.hpp
    Source/Core/CryptoToolkit.cpp
    Source/Core/TextShaper.hpp
    Source/Core/TextShaper.cpp
    Source/Core/GlslangCompiler.hpp
    Source/Core/GlslangCompiler.cpp
    Source/Core/RenderDocHook.hpp
    Source/Core/RenderDocHook.cpp
    Source/Core/JpegCodec.hpp
    Source/Core/JpegCodec.cpp
    Source/Core/AreaLightLtc.hpp
    Source/Core/AreaLightLtc.cpp
    Source/Core/WebmToolkit.hpp
    Source/Core/WebmToolkit.cpp
    Source/Core/MeshCompressor.hpp
    Source/Core/MeshCompressor.cpp
    Source/Core/ModelLoader.hpp
    Source/Core/ModelLoader.cpp
    Source/Core/ZipArchive.hpp
    Source/Core/ZipArchive.cpp
    Source/Core/ModelImporter.hpp
    Source/Core/ModelImporter.cpp
    Source/Core/UnrealAssetLoader.hpp
    Source/Core/UnrealAssetLoader.cpp
    Source/Core/UsdLoader.hpp
    Source/Core/UsdLoader.cpp
    Source/Core/Camera.hpp
    Source/Core/Camera.cpp
    Source/Core/CameraPath.hpp
    Source/Core/CameraPath.cpp
    Source/Core/VideoEncoder.hpp
    Source/Core/VideoEncoder.cpp
    Source/Core/InputSystem.hpp
    Source/Core/InputSystem.cpp
    Source/Core/TransformGizmo.hpp
    Source/Core/TransformGizmo.cpp
    Source/Core/ImageIO.hpp
    Source/Core/ImageIO.cpp
    Source/Core/FontAtlas.hpp
    Source/Core/FontAtlas.cpp
    Source/Core/DX12Renderer.hpp
    Source/Core/DX12Renderer.cpp
    Source/Core/DX12RayTracing.hpp
    Source/Core/DX12RayTracing.cpp
    Source/Core/IRenderer.hpp
    Source/Core/RendererFactory.cpp
    Source/Core/DX11Renderer.hpp
    Source/Core/DX11Renderer.cpp
    Source/Core/VulkanRenderer.hpp
    Source/Core/VulkanRenderer.cpp
    Source/Core/OpenGLRenderer.hpp
    Source/Core/OpenGLRenderer.cpp
    Source/Core/MetalRenderer.hpp
    Source/Core/DLSSContext.hpp
    Source/Core/DLSSContext.cpp
    Source/Core/PhysicsWorld.hpp
    Source/Core/PhysicsWorld.cpp
    Source/Core/AudioEngine.hpp
    Source/Core/AudioEngine.cpp
    Source/Core/PakVfs.hpp
    Source/Core/PakVfs.cpp
    Source/Core/Parci.hpp
    Source/Core/Parci.cpp
    Source/Core/Blueprint.hpp
    Source/Core/Blueprint.cpp
    Source/Core/CrashReporter.hpp
    Source/Core/CrashReporter.cpp
    Source/Core/ScriptEngine.hpp
    Source/Core/ScriptEngine.cpp
)
pi_apply_warnings(PiCore)
target_include_directories(PiCore
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/Source
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/miniaudio
        ${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/zlib
        ${CMAKE_BINARY_DIR}/ThirdParty/zlib
        ${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/libpng
        ${CMAKE_BINARY_DIR}/ThirdParty/libpng
        ${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/freetype/include
        ${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/draco/src
        ${CMAKE_BINARY_DIR}/ThirdParty/draco
        ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/ufbx
        ${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/alembic/lib
        ${CMAKE_BINARY_DIR}/ThirdParty/alembic/lib
        ${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/Imath/src
        ${CMAKE_BINARY_DIR}/ThirdParty/Imath/config
        ${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/DLSS/include
        ${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/xxHash
        ${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/utfcpp/source
        ${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/rapidjson/include
        ${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/stb
        ${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/tinyexr
        ${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/voronoi/src
        ${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/sparsehash/src
        ${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/asio/include
        ${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/TinySHA1
        ${CMAKE_BINARY_DIR}/ThirdParty/astc-encoder/Source
        ${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/Vulkan-Headers/include
        ${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/glslang
        ${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/renderdoc
        ${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/ltc_code/fit/results
)
if(ANDROID)
    set(PI_DRACO_LIB draco_static)
else()
    set(PI_DRACO_LIB draco)
endif()
target_link_libraries(PiCore PUBLIC
    SDL3::SDL3-static
    png_static
    freetype
    ${PI_DRACO_LIB}
    ufbx
    Alembic::Alembic
    lua_static
    zlibstatic
    meshoptimizer
    mikktspace
    smolv
    xatlas
    rectbinpack
    lz4
    tinyxml2
    libtess2
    tlsf
    tinyregex
    sqlite3_static
    box2d
    brotli_static
    recast_detour
    clipper2_static
    libyaml_static
    double_conversion_static
    yogacore
    lmdb_static
    etcpak_core
    easywsclient_static
    ogg
    vorbis
    vorbisenc
    vorbisfile
    spirv-cross-core
    spirv-cross-glsl
    spirv-cross-hlsl
    spirv-cross-msl
    mbedcrypto
    harfbuzz
    glslang
    SPIRV
    glslang-default-resource-limits
    libwebm_static
    pi_snprintf
    atomic_ops_static
)
if(PI_HAS_TURBOJPEG)
    target_compile_definitions(PiCore PUBLIC PI_HAS_TURBOJPEG=1)
    target_include_directories(PiCore PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/libjpeg-turbo")
    target_link_libraries(PiCore PUBLIC "${PI_TURBOJPEG_LIB}")
else()
    target_compile_definitions(PiCore PUBLIC PI_HAS_TURBOJPEG=0)
endif()
if(WIN32)
    target_link_libraries(PiCore PUBLIC DirectXTex)
endif()
if(WIN32 OR CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64")
    target_link_libraries(PiCore PUBLIC astcenc-sse4.1-static)
else()
    target_link_libraries(PiCore PUBLIC astcenc-neon-static)
endif()
if(PI_HAS_PHYSX)
    target_compile_definitions(PiCore PRIVATE PI_HAS_PHYSX=1 PX_PHYSX_STATIC_LIB)
    target_include_directories(PiCore PRIVATE "${PI_PHYSX_INCLUDE_DIR}")
    if(WIN32)
        target_link_libraries(PiCore PUBLIC
            "${PI_PHYSX_LIB_DIR}/PhysXExtensions_static_64.lib"
            "${PI_PHYSX_LIB_DIR}/PhysXCharacterKinematic_static_64.lib"
            "${PI_PHYSX_LIB_DIR}/PhysX_static_64.lib"
            "${PI_PHYSX_LIB_DIR}/PhysXCommon_static_64.lib"
            "${PI_PHYSX_LIB_DIR}/PhysXPvdSDK_static_64.lib"
            "${PI_PHYSX_LIB_DIR}/PhysXFoundation_static_64.lib"
        )
    else()
        target_link_libraries(PiCore PUBLIC
            "${PI_PHYSX_LIB_DIR}/libPhysXExtensions_static_64.a"
            "${PI_PHYSX_LIB_DIR}/libPhysXCharacterKinematic_static_64.a"
            "${PI_PHYSX_LIB_DIR}/libPhysX_static_64.a"
            "${PI_PHYSX_LIB_DIR}/libPhysXCommon_static_64.a"
            "${PI_PHYSX_LIB_DIR}/libPhysXPvdSDK_static_64.a"
            "${PI_PHYSX_LIB_DIR}/libPhysXFoundation_static_64.a"
        )
    endif()
else()
    target_compile_definitions(PiCore PRIVATE PI_HAS_PHYSX=0)
endif()
if(PI_HAS_MUSS_FFI)
    target_link_libraries(PiCore PUBLIC pi_muss_ffi)
    target_compile_definitions(PiCore PUBLIC PI_HAS_MUSS_FFI=1)
endif()
if(WIN32)
    target_link_libraries(PiCore PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/DLSS/lib/Windows_x86_64/x64/nvsdk_ngx_d.lib"
        d3d12.lib
        d3d11.lib
        dxgi.lib
        d3dcompiler.lib
        opengl32.lib
        mfplat.lib
        mfreadwrite.lib
        mfuuid.lib
        ole32.lib
        winhttp.lib
        bcrypt.lib
        dbghelp.lib
        ws2_32.lib
        windowscodecs.lib
    )
elseif(ANDROID)
    target_include_directories(PiCore PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/Source/Core/Compat"
        "${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/DirectXMath/Inc")
    target_compile_definitions(PiCore PRIVATE _XM_NO_INTRINSICS_)
    target_link_libraries(PiCore PUBLIC android log EGL GLESv3 dl m)
elseif(UNIX AND NOT APPLE)
    target_include_directories(PiCore PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/Source/Core/Compat"
        "${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/DirectXMath/Inc")
    target_compile_definitions(PiCore PRIVATE _XM_NO_INTRINSICS_)
    target_link_libraries(PiCore PUBLIC pthread dl)
    find_package(X11 QUIET)
    if(X11_FOUND)
        target_include_directories(PiCore PRIVATE ${X11_INCLUDE_DIR})
        target_link_libraries(PiCore PUBLIC ${X11_LIBRARIES})
    endif()
    find_package(OpenGL QUIET)
    if(OpenGL_FOUND)
        target_link_libraries(PiCore PUBLIC OpenGL::GL)
    endif()
endif()

# ------------------------------------------------------------------------------
# Multi-Backend RHI: Metal (macOS Objective-C++ / honest Windows guard) & Vulkan
# ------------------------------------------------------------------------------
if(APPLE)
    target_sources(PiCore PRIVATE Source/Core/MetalRenderer.mm)
    target_link_libraries(PiCore PUBLIC "-framework Metal" "-framework QuartzCore" "-framework Foundation")
else()
    target_sources(PiCore PRIVATE Source/Core/MetalRendererStub.cpp)
endif()

find_package(Vulkan QUIET)
if(NOT Vulkan_FOUND AND EXISTS "C:/VulkanSDK/1.4.370.0/Lib/vulkan-1.lib")
    set(Vulkan_INCLUDE_DIRS "C:/VulkanSDK/1.4.370.0/Include")
    set(Vulkan_LIBRARIES "C:/VulkanSDK/1.4.370.0/Lib/vulkan-1.lib")
    set(Vulkan_FOUND TRUE)
endif()
find_program(PI_GLSLC_EXE glslc HINTS "$ENV{VULKAN_SDK}/Bin" "C:/VulkanSDK/1.4.370.0/Bin")

if(Vulkan_FOUND AND PI_GLSLC_EXE)
    message(STATUS "Vulkan SDK enabled for Pi Engine RHI (glslc: ${PI_GLSLC_EXE})")
    set(PI_VK_SHADER_SRC_DIR "${CMAKE_CURRENT_SOURCE_DIR}/Source/Shaders/Vulkan")
    set(PI_VK_SPV_DIR "${CMAKE_BINARY_DIR}/generated/spv")
    set(PI_VK_GEN_DIR "${CMAKE_BINARY_DIR}/generated")
    set(PI_VK_SPV_HEADER "${PI_VK_GEN_DIR}/VulkanShadersSpv.hpp")
    file(MAKE_DIRECTORY "${PI_VK_SPV_DIR}")

    set(PI_VK_SPV_OUTPUTS "")
    foreach(SH_PAIR "sky.vert:sky_vert" "sky.frag:sky_frag" "pbr.vert:pbr_vert" "pbr.frag:pbr_frag" "shadow.vert:shadow_vert" "shadow.frag:shadow_frag" "line.vert:line_vert" "line.frag:line_frag")
        string(REPLACE ":" ";" _parts "${SH_PAIR}")
        list(GET _parts 0 _src_name)
        list(GET _parts 1 _out_name)
        set(_src_file "${PI_VK_SHADER_SRC_DIR}/${_src_name}")
        set(_spv_file "${PI_VK_SPV_DIR}/${_out_name}.spv")
        add_custom_command(
            OUTPUT "${_spv_file}"
            COMMAND "${PI_GLSLC_EXE}" --target-env=vulkan1.2 -O "${_src_file}" -o "${_spv_file}"
            DEPENDS "${_src_file}"
            COMMENT "Compiling Vulkan SPIR-V shader ${_src_name}"
        )
        list(APPEND PI_VK_SPV_OUTPUTS "${_spv_file}")
    endforeach()

    add_custom_command(
        OUTPUT "${PI_VK_SPV_HEADER}"
        COMMAND "${CMAKE_COMMAND}"
            "-DOUT_DIR=${PI_VK_GEN_DIR}"
            "-DSPIRV_DIR=${PI_VK_SPV_DIR}"
            "-DOUT_HEADER=${PI_VK_SPV_HEADER}"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/EmbedSpv.cmake"
        DEPENDS ${PI_VK_SPV_OUTPUTS} "${CMAKE_CURRENT_SOURCE_DIR}/cmake/EmbedSpv.cmake"
        COMMENT "Embedding Vulkan SPIR-V shaders into VulkanShadersSpv.hpp"
    )
    add_custom_target(PiVulkanShaders DEPENDS "${PI_VK_SPV_HEADER}")
    add_dependencies(PiCore PiVulkanShaders)
    target_compile_definitions(PiCore PUBLIC PI_HAS_VULKAN=1)
    target_include_directories(PiCore PRIVATE "${Vulkan_INCLUDE_DIRS}" "${PI_VK_GEN_DIR}")
    target_link_libraries(PiCore PUBLIC "${Vulkan_LIBRARIES}")
else()
    message(STATUS "Vulkan SDK or glslc not found; Vulkan backend will report unavailable.")
endif()

# Embed standalone DX12 HLSL shaders from Source/Shaders/DX12/*.hlsl
set(PI_DX12_SHADER_DIR "${CMAKE_CURRENT_SOURCE_DIR}/Source/Shaders/DX12")
set(PI_DX12_SHADER_HDR "${CMAKE_CURRENT_BINARY_DIR}/generated/DX12ShadersGenerated.hpp")
file(GLOB PI_DX12_SHADER_FILES "${PI_DX12_SHADER_DIR}/*.hlsl")
add_custom_command(
    OUTPUT "${PI_DX12_SHADER_HDR}"
    COMMAND "${CMAKE_COMMAND}"
        -DDX12_SHADER_DIR="${PI_DX12_SHADER_DIR}"
        -DOUT_HEADER="${PI_DX12_SHADER_HDR}"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/EmbedDX12Shaders.cmake"
    DEPENDS ${PI_DX12_SHADER_FILES} "${CMAKE_CURRENT_SOURCE_DIR}/cmake/EmbedDX12Shaders.cmake"
    COMMENT "Embedding DX12 HLSL shaders into DX12ShadersGenerated.hpp"
)
add_custom_target(PiDX12Shaders DEPENDS "${PI_DX12_SHADER_HDR}")
add_dependencies(PiCore PiDX12Shaders)
target_include_directories(PiCore PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")

# Compile DXR 1.1 Inline Ray Tracing (RayQuery) compute shader with dxc.exe (cs_6_5)
if(WIN32)
    find_program(PI_DXC_EXECUTABLE
        NAMES dxc dxc.exe
        HINTS
            "C:/Program Files (x86)/Windows Kits/10/bin/10.0.26100.0/x64"
            "C:/Program Files (x86)/Windows Kits/10/bin/10.0.22621.0/x64"
            "C:/VulkanSDK/1.4.370.0/Bin"
            "$ENV{VULKAN_SDK}/Bin"
    )
    if(PI_DXC_EXECUTABLE)
        message(STATUS "Found DXC for DXR 1.1 RayQuery shader: ${PI_DXC_EXECUTABLE}")
        set(PI_RT_HLSL "${CMAKE_CURRENT_SOURCE_DIR}/Source/Shaders/DX12/RayTracing.hlsl")
        set(PI_RT_DXIL "${CMAKE_CURRENT_BINARY_DIR}/generated/RayTracingCS.dxil")
        set(PI_RT_HDR  "${CMAKE_CURRENT_BINARY_DIR}/generated/DX12RayTracingCS.hpp")
        add_custom_command(
            OUTPUT "${PI_RT_DXIL}"
            COMMAND "${PI_DXC_EXECUTABLE}" -T cs_6_5 -E CSMain -O3 -Fo "${PI_RT_DXIL}" "${PI_RT_HLSL}"
            DEPENDS "${PI_RT_HLSL}"
            COMMENT "Compiling DXR 1.1 RayTracing.hlsl (cs_6_5) via DXC"
        )
        add_custom_command(
            OUTPUT "${PI_RT_HDR}"
            COMMAND "${CMAKE_COMMAND}"
                -DINPUT_BIN="${PI_RT_DXIL}"
                -DOUT_HEADER="${PI_RT_HDR}"
                -DSYMBOL_NAME="kRayTracingCS"
                -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/EmbedBinaryHeader.cmake"
            DEPENDS "${PI_RT_DXIL}" "${CMAKE_CURRENT_SOURCE_DIR}/cmake/EmbedBinaryHeader.cmake"
            COMMENT "Embedding DXR 1.1 DXIL into DX12RayTracingCS.hpp"
        )
        add_custom_target(PiDX12RayTracingShader DEPENDS "${PI_RT_HDR}")
        add_dependencies(PiCore PiDX12RayTracingShader)
        target_compile_definitions(PiCore PRIVATE PI_HAS_DXC_DXIL=1)
    else()
        message(STATUS "DXC not found; DXR 1.1 RayQuery shader will not be embedded.")
        target_compile_definitions(PiCore PRIVATE PI_HAS_DXC_DXIL=0)
    endif()
endif()

# ------------------------------------------------------------------------------
# PiOpenUsdBridge (Optional native OpenUSD 25.08 C-ABI DLL bridge)
# ------------------------------------------------------------------------------
set(PI_OPENUSD_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/OpenUSD")
if(WIN32 AND EXISTS "${PI_OPENUSD_ROOT}/include/pxr/pxr.h")
    message(STATUS "OpenUSD SDK found at: ${PI_OPENUSD_ROOT}")
    target_compile_definitions(PiCore PRIVATE PI_OPENUSD_DEFAULT_ROOT="${PI_OPENUSD_ROOT}")
    add_library(PiOpenUsdBridge SHARED
        Source/UsdBridge/PiOpenUsdBridge.hpp
        Source/UsdBridge/PiOpenUsdBridge.cpp
    )
    target_include_directories(PiOpenUsdBridge PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/Source
        "${PI_OPENUSD_ROOT}/include"
        "${PI_OPENUSD_ROOT}/python/include"
    )
    target_compile_definitions(PiOpenUsdBridge PRIVATE
        PI_USD_BRIDGE_EXPORTS
        NOMINMAX
        WIN32_LEAN_AND_MEAN
        PXR_BOOST_PYTHON_NO_PY_SIGNATURES
    )
    target_link_libraries(PiOpenUsdBridge PRIVATE
        "${PI_OPENUSD_ROOT}/lib/usd_usd.lib"
        "${PI_OPENUSD_ROOT}/lib/usd_usdGeom.lib"
        "${PI_OPENUSD_ROOT}/lib/usd_usdShade.lib"
        "${PI_OPENUSD_ROOT}/lib/usd_usdLux.lib"
        "${PI_OPENUSD_ROOT}/lib/usd_sdf.lib"
        "${PI_OPENUSD_ROOT}/lib/usd_vt.lib"
        "${PI_OPENUSD_ROOT}/lib/usd_gf.lib"
        "${PI_OPENUSD_ROOT}/lib/usd_tf.lib"
        "${PI_OPENUSD_ROOT}/lib/usd_arch.lib"
        "${PI_OPENUSD_ROOT}/lib/usd_ar.lib"
        "${PI_OPENUSD_ROOT}/lib/usd_plug.lib"
        "${PI_OPENUSD_ROOT}/lib/usd_python.lib"
        "${PI_OPENUSD_ROOT}/lib/tbb.lib"
        "${PI_OPENUSD_ROOT}/python/libs/python312.lib"
    )
    set(PI_HAS_OPENUSD TRUE)
else()
    set(PI_HAS_OPENUSD FALSE)
endif()

# ------------------------------------------------------------------------------
# PiPacker (static lib + CLI executable for .pipak v2 zlib-compressed archives)
# ------------------------------------------------------------------------------
add_library(PiPackerLib STATIC
    Source/Packer/Packer.hpp
    Source/Packer/Packer.cpp
)
pi_apply_warnings(PiPackerLib)
target_include_directories(PiPackerLib
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/Source
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/zlib
        ${CMAKE_BINARY_DIR}/ThirdParty/zlib
)
target_link_libraries(PiPackerLib PUBLIC PiCore zlibstatic)

add_executable(PiPacker
    Source/Packer/main.cpp
)
pi_apply_warnings(PiPacker)
target_link_libraries(PiPacker PRIVATE PiPackerLib)

# ------------------------------------------------------------------------------
# PiCrashHandler (Windows Win32 crash reporter GUI + out-of-process watchdog)
# ------------------------------------------------------------------------------
if(WIN32)
    add_executable(PiCrashHandler WIN32
        Source/CrashHandler/main.cpp
        Source/Editor/Resources/pi_engine.rc
    )
    pi_apply_warnings(PiCrashHandler)
    target_link_libraries(PiCrashHandler PRIVATE
        user32.lib
        gdi32.lib
        comctl32.lib
        dwmapi.lib
        shell32.lib
        dbghelp.lib
        advapi32.lib
    )
    set_target_properties(PiCrashHandler PROPERTIES
        OUTPUT_NAME "PiCrashHandler"
        WIN32_EXECUTABLE TRUE
    )
endif()

# ------------------------------------------------------------------------------
# PiRuntime (Cross-platform standalone game runtime â€” ZERO Qt6, ZERO source coupling)
# ------------------------------------------------------------------------------
if(ANDROID)
    add_library(PiRuntimeAndroid SHARED
        Platform/Android/app/src/main/cpp/PiAndroidMain.cpp
        "${CMAKE_ANDROID_NDK}/sources/android/native_app_glue/android_native_app_glue.c"
    )
    pi_apply_warnings(PiRuntimeAndroid)
    target_include_directories(PiRuntimeAndroid PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/Source
        "${CMAKE_ANDROID_NDK}/sources/android/native_app_glue"
    )
    target_link_libraries(PiRuntimeAndroid PRIVATE PiCore android log EGL GLESv3)
    set_target_properties(PiRuntimeAndroid PROPERTIES OUTPUT_NAME "pi_runtime")
elseif(WIN32)
    add_executable(PiRuntime WIN32
        Source/Runtime/main.cpp
        Source/Editor/Resources/pi_engine.rc
    )
    pi_apply_warnings(PiRuntime)
    target_include_directories(PiRuntime PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/Source)
    target_link_libraries(PiRuntime PRIVATE PiCore dwmapi.lib shell32.lib gdi32.lib)
    set_target_properties(PiRuntime PROPERTIES
        OUTPUT_NAME "PiRuntime"
        WIN32_EXECUTABLE TRUE
    )
elseif(APPLE)
    add_executable(PiRuntime MACOSX_BUNDLE
        Source/Runtime/main_posix.cpp
    )
    pi_apply_warnings(PiRuntime)
    target_include_directories(PiRuntime PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/Source)
    target_link_libraries(PiRuntime PRIVATE PiCore)
    set_target_properties(PiRuntime PROPERTIES
        OUTPUT_NAME "PiRuntime"
        MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/Platform/macOS/Info.plist.in"
    )
else()
    add_executable(PiRuntime
        Source/Runtime/main_posix.cpp
    )
    pi_apply_warnings(PiRuntime)
    target_include_directories(PiRuntime PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/Source)
    target_link_libraries(PiRuntime PRIVATE PiCore)
    set_target_properties(PiRuntime PROPERTIES OUTPUT_NAME "PiRuntime")
endif()

# ------------------------------------------------------------------------------
# PiEngineEditor (Qt6 GUI + embedded multi-backend viewport; skipped on Android)
# ------------------------------------------------------------------------------
if(PI_HAS_QT6)
set(CMAKE_AUTOMOC ON)

set(PI_EDITOR_SOURCES
    Source/Editor/MaterialIcons.hpp
    Source/Editor/MaterialIcons.cpp
    Source/Editor/CustomTitleBar.hpp
    Source/Editor/CustomTitleBar.cpp
    Source/Editor/DX12ViewportWindow.hpp
    Source/Editor/DX12ViewportWindow.cpp
    Source/Editor/EditorMcpServer.hpp
    Source/Editor/EditorMcpServer.cpp
    Source/Editor/ExportGameDialog.hpp
    Source/Editor/ExportGameDialog.cpp
    Source/Editor/MovieMakerDialog.hpp
    Source/Editor/MovieMakerDialog.cpp
    Source/Editor/BlueprintEditorDialog.hpp
    Source/Editor/BlueprintEditorDialog.cpp
    Source/Editor/FilePanelWidget.hpp
    Source/Editor/FilePanelWidget.cpp
    Source/Editor/TimelineWidget.hpp
    Source/Editor/TimelineWidget.cpp
    Source/Editor/AudioMixerWidget.hpp
    Source/Editor/AudioMixerWidget.cpp
    Source/Editor/ProfilerWidget.hpp
    Source/Editor/ProfilerWidget.cpp
    Source/Editor/SceneStatsWidget.hpp
    Source/Editor/SceneStatsWidget.cpp
    Source/Editor/CommandPaletteDialog.hpp
    Source/Editor/CommandPaletteDialog.cpp
    Source/Editor/HistoryWidget.hpp
    Source/Editor/HistoryWidget.cpp
    Source/Editor/ProjectLauncherDialog.hpp
    Source/Editor/ProjectLauncherDialog.cpp
    Source/Editor/ProjectSettingsDialog.hpp
    Source/Editor/ProjectSettingsDialog.cpp
    Source/Editor/TerrainSculptDialog.hpp
    Source/Editor/TerrainSculptDialog.cpp
    Source/Editor/AssetPlacementDialog.hpp
    Source/Editor/AssetPlacementDialog.cpp
    Source/Editor/ProjectManager.hpp
    Source/Editor/ProjectManager.cpp
    Source/Editor/ScriptEditorDialog.hpp
    Source/Editor/ScriptEditorDialog.cpp
    Source/Editor/SplashScreen.hpp
    Source/Editor/SplashScreen.cpp
    Source/Editor/MainWindow.hpp
    Source/Editor/MainWindow.cpp
    Source/Editor/MainWindowDocks.cpp
    Source/Editor/MainWindowGenerators.cpp
    Source/Editor/MainWindowInspector.cpp
    Source/Editor/MainWindowInspectorSlots.cpp
    Source/Editor/MainWindowMcp.cpp
    Source/Editor/MainWindowMenus.cpp
    Source/Editor/MainWindowSceneIO.cpp
    Source/Editor/MainWindowTheme.cpp
    Source/Editor/MainWindowToolsMenu.cpp
    Source/Editor/MainWindowViewport.cpp
    Source/Editor/MaterialPreviewWidget.hpp
    Source/Editor/MaterialPreviewWidget.cpp
    Source/Editor/main.cpp
)
if(WIN32)
    list(APPEND PI_EDITOR_SOURCES Source/Editor/Resources/pi_engine.rc)
    add_executable(PiEngineEditor WIN32 ${PI_EDITOR_SOURCES})
elseif(APPLE)
    add_executable(PiEngineEditor MACOSX_BUNDLE ${PI_EDITOR_SOURCES})
else()
    add_executable(PiEngineEditor ${PI_EDITOR_SOURCES})
endif()

pi_apply_warnings(PiEngineEditor)
target_include_directories(PiEngineEditor PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/Source)
target_link_libraries(PiEngineEditor PRIVATE
    PiCore
    PiPackerLib
    Qt6::Core
    Qt6::Gui
    Qt6::Widgets
    Qt6::Network
    Qt6::Svg
)
if(WIN32)
    target_link_libraries(PiEngineEditor PRIVATE dwmapi.lib)
    set_target_properties(PiEngineEditor PROPERTIES
        OUTPUT_NAME "PiEngine"
        WIN32_EXECUTABLE TRUE
    )
    add_dependencies(PiEngineEditor PiRuntime PiCrashHandler)
else()
    set_target_properties(PiEngineEditor PROPERTIES OUTPUT_NAME "PiEngine")
    add_dependencies(PiEngineEditor PiRuntime)
endif()

if(PI_HAS_OPENUSD AND WIN32)
    add_dependencies(PiEngineEditor PiOpenUsdBridge)
    add_custom_command(TARGET PiEngineEditor POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "$<TARGET_FILE:PiOpenUsdBridge>"
            "$<TARGET_FILE_DIR:PiEngineEditor>/PiOpenUsdBridge.dll"
        COMMENT "Deploying PiOpenUsdBridge.dll beside PiEngine.exe"
    )
endif()

if(WIN32)
    add_custom_command(TARGET PiEngineEditor POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "$<TARGET_FILE:PiRuntime>"
            "$<TARGET_FILE_DIR:PiEngineEditor>/PiRuntime.exe"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "$<TARGET_FILE:PiCrashHandler>"
            "$<TARGET_FILE_DIR:PiEngineEditor>/PiCrashHandler.exe"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${PI_MUSS_FFI_DLL}"
            "$<TARGET_FILE_DIR:PiEngineEditor>/pi_muss_ffi.dll"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/DLSS/lib/Windows_x86_64/rel/nvngx_dlss.dll"
            "$<TARGET_FILE_DIR:PiEngineEditor>/nvngx_dlss.dll"
        COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${CMAKE_CURRENT_SOURCE_DIR}/Source/MussLib"
            "$<TARGET_FILE_DIR:PiEngineEditor>/MussLib"
        COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${CMAKE_CURRENT_SOURCE_DIR}/Source/Editor/Resources"
            "$<TARGET_FILE_DIR:PiEngineEditor>/Resources"
        COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${CMAKE_CURRENT_SOURCE_DIR}/Templates"
            "$<TARGET_FILE_DIR:PiEngineEditor>/Templates"
        COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${CMAKE_CURRENT_SOURCE_DIR}/Platform"
            "$<TARGET_FILE_DIR:PiEngineEditor>/Platform"
        COMMENT "Deploying pi_muss_ffi.dll, nvngx_dlss.dll, MussLib, Resources, Templates, and Platform beside PiEngine.exe"
    )
    add_custom_command(TARGET PiPacker POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${PI_MUSS_FFI_DLL}"
            "$<TARGET_FILE_DIR:PiPacker>/pi_muss_ffi.dll"
        COMMENT "Copying pi_muss_ffi.dll beside PiPacker.exe"
    )

    # Phase 1: Catch2 unit test runner (PiUnitTests.exe)
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/Catch2/CMakeLists.txt")
        set(CATCH_INSTALL_DOCS OFF CACHE BOOL "" FORCE)
        set(CATCH_INSTALL_EXTRAS OFF CACHE BOOL "" FORCE)
        add_subdirectory(ThirdParty/Catch2 ${CMAKE_BINARY_DIR}/ThirdParty/Catch2 EXCLUDE_FROM_ALL)
        add_executable(PiUnitTests
            Source/Tests/PiUnitTests.cpp
        )
        pi_apply_warnings(PiUnitTests)
        target_link_libraries(PiUnitTests PRIVATE PiCore Catch2::Catch2)
    endif()

    get_target_property(_qmake_executable Qt6::qmake IMPORTED_LOCATION)
    get_filename_component(_qt_bin_dir "${_qmake_executable}" DIRECTORY)
    find_program(WINDEPLOYQT_EXECUTABLE windeployqt HINTS "${_qt_bin_dir}")

    if(WINDEPLOYQT_EXECUTABLE)
        add_custom_command(TARGET PiEngineEditor POST_BUILD
            COMMAND "${WINDEPLOYQT_EXECUTABLE}"
                --no-translations
                --no-opengl-sw
                --no-system-d3d-compiler
                --$<IF:$<CONFIG:Debug>,debug,release>
                "$<TARGET_FILE:PiEngineEditor>"
            COMMENT "Deploying Qt6 runtime beside PiEngine.exe"
        )
    endif()
endif()
endif() # PI_HAS_QT6
