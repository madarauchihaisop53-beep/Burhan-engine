/*
 * Link-only stubs for the ARM64 ABI check.
 *
 * scripts/verify-arm64-abi.sh cross-compiles the engine for aarch64 with clang (via zig) and
 * links libburhan_engine.so to prove the JNI surface is complete. Without the NDK these
 * platform symbols have no implementation, so they are defined here as no-ops. They are NEVER
 * compiled into the APK; the real implementations come from libandroid/libEGL/liblog.
 */
/* Link-only stubs: stand in for libandroid/libEGL/liblog so the ARM64 shared-library link
   can be verified without the NDK. NOT used in any shipped build. */
#include <stddef.h>
#include <stdarg.h>
struct AAssetManager; struct AAsset; struct AAssetDir; struct JNIEnv;
struct AAsset* AAssetManager_open(struct AAssetManager* m, const char* f, int mode) { (void)m;(void)f;(void)mode; return 0; }
void AAsset_close(struct AAsset* a) { (void)a; }
long long AAsset_getLength(struct AAsset* a) { (void)a; return 0; }
int AAsset_read(struct AAsset* a, void* b, size_t n) { (void)a;(void)b;(void)n; return 0; }
struct AAssetDir* AAssetManager_openDir(struct AAssetManager* m, const char* d) { (void)m;(void)d; return 0; }
const char* AAssetDir_getNextFileName(struct AAssetDir* d) { (void)d; return 0; }
void AAssetDir_close(struct AAssetDir* d) { (void)d; }
struct AAssetManager* AAssetManager_fromJava(struct JNIEnv* e, void* o) { (void)e;(void)o; return 0; }
int __android_log_print(int p, const char* t, const char* f, ...) { (void)p;(void)t;(void)f; return 0; }
void* eglGetProcAddress(const char* n) { (void)n; return 0; }
