// JNI glue declarations.
//
// The Java/Kotlin side is `com.burhan.engine.nativebridge.BurhanNative`; the entry
// point names in jni_bridge.cpp must match that class exactly (Java_package_Class_method).
// All behaviour lives in NativeBridge so it can be tested without Android.
#pragma once

#include "core/version.hpp"

namespace burhan {
constexpr const char* kJniClassPath = "com.burhan.engine.nativebridge.BurhanNative";
}  // namespace burhan
