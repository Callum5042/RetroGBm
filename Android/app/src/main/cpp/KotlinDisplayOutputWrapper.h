#pragma once

#include <jni.h>
#include <RetroGBm/IDisplayOutput.h>

class KotlinDisplayOutputWrapper : public IDisplayOutput
{
public:
    KotlinDisplayOutputWrapper(JNIEnv* env, jobject javaDisplayOutput);
    ~KotlinDisplayOutputWrapper() override;

    void Draw(void* pixel_buffer, int width, int height) override;

private:
    jobject javaDisplayOutput;
    jmethodID methodDraw;
};