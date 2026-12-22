# NitroUILayoutStarlight for HarmonyOS

The Starlight layout provider is shared C++ with a CMake build, so it needs no ArkTS
sources. The HarmonyOS build will compile it through the app's CMake project once the
renderer brings its native target. This directory reserves the platform convention.
