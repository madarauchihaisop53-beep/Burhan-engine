// Minimal AAssetManager JNI bridge declaration for host compile checks (see README).
#pragma once

#include <jni.h>

#include "android/asset_manager.h"

AAssetManager* AAssetManager_fromJava(JNIEnv* env, jobject assetManager);
