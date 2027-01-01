#include "KotlinDisplayOutputWrapper.h"
#include "JniLoader.h"

namespace
{
    DisplayFrames& ToFrames(jlong ptr)
    {
        return static_cast<KotlinDisplayOutputWrapper*>(reinterpret_cast<IDisplayOutput*>(ptr))->frames;
    }
}

KotlinDisplayOutputWrapper::KotlinDisplayOutputWrapper(JNIEnv* env, jobject javaDisplayOutput) {
    this->javaDisplayOutput = env->NewGlobalRef(javaDisplayOutput);
    jclass cls = env->GetObjectClass(javaDisplayOutput);

    methodFrameAvailable = env->GetMethodID(cls, "onFrameAvailable", "()V");
    env->DeleteLocalRef(cls);
}

KotlinDisplayOutputWrapper::~KotlinDisplayOutputWrapper() {
    JNIEnv* env = GetJNIEnv();
    env->DeleteGlobalRef(javaDisplayOutput);
}

void KotlinDisplayOutputWrapper::Draw(void* pixels, int width, int height) {
    if (frames.Publish(pixels, width, height))
        GetJNIEnv()->CallVoidMethod(javaDisplayOutput, methodFrameAvailable);
}

extern "C" JNIEXPORT void JNICALL Java_com_retrogbm_DisplayOutput_nativeCopy(
        JNIEnv* env, jobject, jlong ptr, jobject target, jintArray dimensions) {
    const auto size = ToFrames(ptr).Copy(env->GetDirectBufferAddress(target), env->GetDirectBufferCapacity(target));
    const jint dimensionsOut[] = {size.width, size.height};
    env->SetIntArrayRegion(dimensions, 0, 2, dimensionsOut);
}

extern "C" JNIEXPORT void JNICALL Java_com_retrogbm_DisplayOutput_nativeClear(
        JNIEnv*, jobject, jlong ptr) {
    ToFrames(ptr).Clear();
}
