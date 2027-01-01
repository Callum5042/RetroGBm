#pragma once

#include <jni.h>
#include "DisplayFrames.h"
#include <RetroGBm/IDisplayOutput.h>

class KotlinDisplayOutputWrapper : public IDisplayOutput
{
public:
    KotlinDisplayOutputWrapper(JNIEnv* env, jobject javaDisplayOutput);
    ~KotlinDisplayOutputWrapper() override;

    void Draw(void* pixel_buffer, int width, int height) override;

    DisplayFrames frames;

private:
    jobject javaDisplayOutput;
    jmethodID methodFrameAvailable;
};
