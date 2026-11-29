// Minimal AAssetManager declarations for host compile checks (see README).
#pragma once

#include <sys/types.h>
#ifdef __cplusplus
extern "C" {
#endif


struct AAssetManager;
struct AAsset;
struct AAssetDir;

enum {
    AASSET_MODE_UNKNOWN = 0,
    AASSET_MODE_RANDOM = 1,
    AASSET_MODE_STREAMING = 2,
    AASSET_MODE_BUFFER = 3,
};

AAsset* AAssetManager_open(AAssetManager* manager, const char* filename, int mode);
void AAsset_close(AAsset* asset);
off64_t AAsset_getLength(AAsset* asset);
int AAsset_read(AAsset* asset, void* buffer, size_t count);
AAssetDir* AAssetManager_openDir(AAssetManager* manager, const char* dirname);
const char* AAssetDir_getNextFileName(AAssetDir* assetDir);
void AAssetDir_close(AAssetDir* assetDir);

#ifdef __cplusplus
}  // extern "C"
#endif
