#include "KotlinDisplayOutputWrapper.h"
#include "JniLoader.h"

KotlinDisplayOutputWrapper::KotlinDisplayOutputWrapper(JNIEnv* env, jobject output)
    : javaDisplayOutput(env->NewGlobalRef(output)) {
    jclass cls = env->GetObjectClass(output);
    methodDraw = env->GetMethodID(cls, "onFrameAvailable", "()V");
    env->DeleteLocalRef(cls);
}

KotlinDisplayOutputWrapper::~KotlinDisplayOutputWrapper() {
    GetJNIEnv()->DeleteGlobalRef(javaDisplayOutput);
}

void KotlinDisplayOutputWrapper::Draw(void* pixels, int width, int height) {
    if (frames.Publish(pixels, width, height))
        GetJNIEnv()->CallVoidMethod(javaDisplayOutput, methodDraw);
}

extern "C" JNIEXPORT jlong JNICALL Java_com_retrogbm_DisplayOutput_nativeCopy(
        JNIEnv* env, jobject, jlong ptr, jobject target, jlong previous) {
    auto* display = static_cast<KotlinDisplayOutputWrapper*>(reinterpret_cast<IDisplayOutput*>(ptr));
    const auto bytes = env->GetDirectBufferCapacity(target);
    return bytes <= 0 ? 0 : static_cast<jlong>(display->frames.Copy(
            previous, env->GetDirectBufferAddress(target), static_cast<size_t>(bytes)));
}
extern "C" JNIEXPORT void JNICALL Java_com_retrogbm_DisplayOutput_nativeClear(
        JNIEnv*, jobject, jlong ptr) {
    static_cast<KotlinDisplayOutputWrapper*>(reinterpret_cast<IDisplayOutput*>(ptr))->frames.Clear();
}
