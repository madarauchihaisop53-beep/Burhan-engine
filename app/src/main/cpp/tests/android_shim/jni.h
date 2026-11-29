// Minimal JNI declarations for host compile checks. Not ABI compatible with a real JVM.
#pragma once

#include <cstdint>

using jint = int32_t;
using jlong = int64_t;
using jdouble = double;
using jfloat = float;
using jboolean = uint8_t;
using jbyte = int8_t;

struct _jobject;
using jobject = _jobject*;
using jclass = _jobject*;
using jstring = _jobject*;

#define JNIEXPORT
#define JNICALL

struct JNIEnv {
    const char* GetStringUTFChars(jstring, jboolean*) { return nullptr; }
    void ReleaseStringUTFChars(jstring, const char*) {}
    jstring NewStringUTF(const char*) { return nullptr; }
};
