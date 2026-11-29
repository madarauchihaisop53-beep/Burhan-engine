// Single source of truth for the engine version string.
#pragma once

namespace burhan {

inline constexpr const char* kEngineName = "BURHAN Engine";
inline constexpr const char* kEngineVersion = "0.1.0";

// Human readable "0.1.0 (milestone-1)" style string used by the editor and the
// JNI version call.
inline const char* engineVersionString() { return kEngineVersion; }

}  // namespace burhan
