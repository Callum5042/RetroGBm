#include "KotlinDisplayOutputWrapper.h"
#include "JniLoader.h"

KotlinDisplayOutputWrapper::KotlinDisplayOutputWrapper(JNIEnv* env, jobject javaDisplayOutput) {
    this->javaDisplayOutput = env->NewGlobalRef(javaDisplayOutput);
    jclass cls = env->GetObjectClass(javaDisplayOutput);

    methodDraw = env->GetMethodID(cls, "onFrameAvailable", "()V");
    env->DeleteLocalRef(cls);
}

KotlinDisplayOutputWrapper::~KotlinDisplayOutputWrapper() {
    JNIEnv* env = GetJNIEnv();
    env->DeleteGlobalRef(javaDisplayOutput);
}

void KotlinDisplayOutputWrapper::Draw(void* pixels, int width, int height) {
    if (frames.Publish(pixels, width, height))
        GetJNIEnv()->CallVoidMethod(javaDisplayOutput, methodDraw);
}

extern "C" JNIEXPORT void JNICALL Java_com_retrogbm_DisplayOutput_nativeCopy(
        JNIEnv* env, jobject, jlong ptr, jobject target, jintArray dimensions) {
    auto* display = static_cast<KotlinDisplayOutputWrapper*>(reinterpret_cast<IDisplayOutput*>(ptr));
    const auto bytes = env->GetDirectBufferCapacity(target);
    const auto size = display->frames.Copy(env->GetDirectBufferAddress(target), bytes > 0 ? bytes : 0);
    const jint dimensionsOut[] = {size.width, size.height};
    env->SetIntArrayRegion(dimensions, 0, 2, dimensionsOut);
}
extern "C" JNIEXPORT void JNICALL Java_com_retrogbm_DisplayOutput_nativeClear(
        JNIEnv*, jobject, jlong ptr) {
    static_cast<KotlinDisplayOutputWrapper*>(reinterpret_cast<IDisplayOutput*>(ptr))->frames.Clear();
}
