# Redirects find_package(ZLIB) inside vendored subprojects (libpng, FreeType)
# to our own in-tree static zlib target ("zlibstatic").
if(TARGET zlibstatic)
    set(ZLIB_FOUND TRUE)
    set(ZLIB_VERSION_STRING "1.3.1")
    set(ZLIB_INCLUDE_DIRS
        "${CMAKE_SOURCE_DIR}/ThirdParty/zlib"
        "${CMAKE_BINARY_DIR}/ThirdParty/zlib"
    )
    set(ZLIB_INCLUDE_DIR "${CMAKE_SOURCE_DIR}/ThirdParty/zlib")
    set(ZLIB_LIBRARIES zlibstatic)
    if(NOT TARGET ZLIB::ZLIB)
        add_library(ZLIB::ZLIB ALIAS zlibstatic)
    endif()
endif()
