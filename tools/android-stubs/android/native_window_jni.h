/* Host-only stand-in for <android/native_window_jni.h> (check-android-jni-c.sh). */
#pragma once
#include <jni.h>
#include <android/native_window.h>
ANativeWindow *ANativeWindow_fromSurface(JNIEnv *env, jobject surface);
