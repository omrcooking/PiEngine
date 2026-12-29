cmake_minimum_required(VERSION 3.22.1)
project(PiRuntimeAndroid LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Force LLD to retain NativeActivity's entry symbol (otherwise stripped as unreferenced).
set(CMAKE_SHARED_LINKER_FLAGS "${CMAKE_SHARED_LINKER_FLAGS} -u ANativeActivity_onCreate")

add_library(pi_runtime SHARED
    PiAndroidMain.cpp
    ${ANDROID_NDK}/sources/android/native_app_glue/android_native_app_glue.c
)

target_include_directories(pi_runtime PRIVATE
    ${ANDROID_NDK}/sources/android/native_app_glue
)

target_link_libraries(pi_runtime PRIVATE
    android
    log
    EGL
    GLESv3
    vulkan
)
