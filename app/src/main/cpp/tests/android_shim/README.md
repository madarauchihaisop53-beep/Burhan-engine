# Android API shim (compile check only)

These headers are **not** the Android NDK. They declare the small subset of the NDK/JNI surface
that `platform/android_platform.cpp` and `editor_bridge/jni_bridge.cpp` use, so a normal host
build can type-check those two translation units with `-D__ANDROID__`.

What this proves: the Android-only sources compile — includes resolve, JNI calls have the right
arity, signature strings match the Kotlin declarations, `GlApi` is wired correctly.
What this does **not** prove: that the code links against a real NDK/libEGL, or behaves
correctly on a device. Only a device/emulator build can show that.

Nothing here is compiled into the engine or the APK; the shim is only on the include path of the
`burhan_android_compile_check` target.
