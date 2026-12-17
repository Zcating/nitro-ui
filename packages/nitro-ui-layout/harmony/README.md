# NitroUILayout for HarmonyOS

The layout provider is shared C++ with a CMake build, so it needs no ArkTS sources.
The HarmonyOS build will compile `Sources/` and `include/` through the app's CMake
project once the renderer brings its native target. This directory reserves the
platform convention.
