#include "KotlinDisplayOutputWrapper.h"
#include "JniLoader.h"

KotlinDisplayOutputWrapper::KotlinDisplayOutputWrapper(JNIEnv* env, jobject javaDisplayOutput) {
    this->javaDisplayOutput = env->NewGlobalRef(javaDisplayOutput);
    jclass cls = env->GetObjectClass(javaDisplayOutput);

    methodDraw = env->GetMethodID(cls, "draw", "([III)V");
}

KotlinDisplayOutputWrapper::~KotlinDisplayOutputWrapper() {
    JNIEnv* env = GetJNIEnv();
    env->DeleteGlobalRef(javaDisplayOutput);
}

void KotlinDisplayOutputWrapper::Draw(void* pixel_buffer, int width, int height) {
    JNIEnv* env = GetJNIEnv();

    jintArray jbuffer = env->NewIntArray(width * height);

    env->SetIntArrayRegion(jbuffer, 0, width * height, reinterpret_cast<jint*>(pixel_buffer));
    env->CallVoidMethod(javaDisplayOutput, methodDraw, jbuffer, width, height);
    env->DeleteLocalRef(jbuffer);
}