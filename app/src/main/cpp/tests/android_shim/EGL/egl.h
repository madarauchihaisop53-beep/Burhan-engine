// Minimal EGL declarations for host compile checks (see README).
#pragma once

typedef void (*__eglMustCastToProperFunctionPointerType)(void);
typedef void (*EGLProc)(void);

EGLProc eglGetProcAddress(const char* procname);
