# Native bridge: methods are resolved by JNI symbol name, never renamed.
-keep class com.burhan.engine.nativebridge.BurhanNative { *; }
-keepclasseswithmembernames class * { native <methods>; }
