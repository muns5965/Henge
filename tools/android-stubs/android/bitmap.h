/* Stand-in for the NDK's <android/bitmap.h> (signatures and the two constants g7shm_jni.c uses follow the NDK; layout of AndroidBitmapInfo is the NDK's). */
#ifndef ANDROID_BITMAP_H
#define ANDROID_BITMAP_H
#include <jni.h>
#include <stdint.h>
typedef struct { uint32_t width; uint32_t height; uint32_t stride; int32_t format; uint32_t flags; } AndroidBitmapInfo;
enum { ANDROID_BITMAP_RESULT_SUCCESS = 0 };
enum { ANDROID_BITMAP_FORMAT_NONE = 0, ANDROID_BITMAP_FORMAT_RGBA_8888 = 1 };
int AndroidBitmap_getInfo(JNIEnv *env, jobject jbitmap, AndroidBitmapInfo *info);
int AndroidBitmap_lockPixels(JNIEnv *env, jobject jbitmap, void **addrPtr);
int AndroidBitmap_unlockPixels(JNIEnv *env, jobject jbitmap);
#endif
