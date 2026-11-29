// Minimal EGL declarations for host compile checks (see README).
#pragma once
#ifdef __cplusplus
extern "C" {
#endif


typedef void (*__eglMustCastToProperFunctionPointerType)(void);
typedef void (*EGLProc)(void);

EGLProc eglGetProcAddress(const char* procname);

#ifdef __cplusplus
}  // extern "C"
#endif
