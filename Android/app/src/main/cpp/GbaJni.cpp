// JNI functions for GBA games. EmulatorWrapper calls these instead of the Game
// Boy ones in native-lib.cpp when the loaded ROM is a GBA game.

#include <jni.h>

#include <stdexcept>
#include <string>
#include <vector>

#include <RetroGBm/IDisplayOutput.h>

#include "GbaSession.h"

namespace
{
    GbaSession* ToSession(jlong ptr)
    {
        return reinterpret_cast<GbaSession*>(ptr);
    }

    std::string ToString(JNIEnv* env, jstring text)
    {
        const char* chars = env->GetStringUTFChars(text, nullptr);
        std::string result(chars);
        env->ReleaseStringUTFChars(text, chars);
        return result;
    }

    // Kotlin catches this and shows the message, rather than the app aborting
    // on a C++ exception.
    void ThrowRuntimeException(JNIEnv* env, const char* message)
    {
        env->ThrowNew(env->FindClass("java/lang/RuntimeException"), message);
    }
}

extern "C"
{
    JNIEXPORT jlong JNICALL
    Java_com_retrogbm_EmulatorWrapper_gbaCreate(JNIEnv*, jobject, jlong display_output_ptr)
    {
        auto* display_output = reinterpret_cast<IDisplayOutput*>(display_output_ptr);
        return reinterpret_cast<jlong>(new GbaSession(display_output));
    }

    JNIEXPORT jboolean JNICALL
    Java_com_retrogbm_EmulatorWrapper_gbaLoadRom(JNIEnv* env, jobject, jlong ptr, jbyteArray data, jstring save_path)
    {
        GbaSession* session = ToSession(ptr);
        if (session == nullptr) return false;

        const jsize length = env->GetArrayLength(data);
        std::vector<uint8_t> rom(static_cast<size_t>(length));
        env->GetByteArrayRegion(data, 0, length, reinterpret_cast<jbyte*>(rom.data()));

        return session->LoadRom(std::move(rom), ToString(env, save_path));
    }

    JNIEXPORT void JNICALL
    Java_com_retrogbm_EmulatorWrapper_gbaTick(JNIEnv*, jobject, jlong ptr)
    {
        if (GbaSession* session = ToSession(ptr)) session->Tick();
    }

    JNIEXPORT void JNICALL
    Java_com_retrogbm_EmulatorWrapper_gbaStop(JNIEnv*, jobject, jlong ptr)
    {
        if (GbaSession* session = ToSession(ptr)) session->Stop();
    }

    JNIEXPORT jboolean JNICALL
    Java_com_retrogbm_EmulatorWrapper_gbaIsRunning(JNIEnv*, jobject, jlong ptr)
    {
        GbaSession* session = ToSession(ptr);
        return session != nullptr && session->IsRunning();
    }

    JNIEXPORT void JNICALL
    Java_com_retrogbm_EmulatorWrapper_gbaPause(JNIEnv*, jobject, jlong ptr, jboolean paused)
    {
        if (GbaSession* session = ToSession(ptr)) session->Pause(paused);
    }

    JNIEXPORT void JNICALL
    Java_com_retrogbm_EmulatorWrapper_gbaSetRewinding(JNIEnv*, jobject, jlong ptr, jboolean rewinding)
    {
        if (GbaSession* session = ToSession(ptr)) session->SetRewinding(rewinding);
    }

    JNIEXPORT void JNICALL
    Java_com_retrogbm_EmulatorWrapper_gbaRestart(JNIEnv*, jobject, jlong ptr)
    {
        if (GbaSession* session = ToSession(ptr)) session->Restart();
    }

    JNIEXPORT void JNICALL
    Java_com_retrogbm_EmulatorWrapper_gbaSaveState(JNIEnv* env, jobject, jlong ptr, jstring path)
    {
        GbaSession* session = ToSession(ptr);
        if (session == nullptr) return;

        if (!session->SaveState(ToString(env, path)))
        {
            ThrowRuntimeException(env, "Unable to write the save state");
        }
    }

    JNIEXPORT void JNICALL
    Java_com_retrogbm_EmulatorWrapper_gbaLoadState(JNIEnv* env, jobject, jlong ptr, jstring path)
    {
        GbaSession* session = ToSession(ptr);
        if (session == nullptr) return;

        try
        {
            session->LoadState(ToString(env, path));
        }
        catch (const std::exception& ex)
        {
            ThrowRuntimeException(env, ex.what());
        }
    }

    JNIEXPORT void JNICALL
    Java_com_retrogbm_EmulatorWrapper_gbaSetAudioEnabled(JNIEnv*, jobject, jlong ptr, jboolean enabled)
    {
        if (GbaSession* session = ToSession(ptr)) session->SetAudioEnabled(enabled);
    }

    JNIEXPORT void JNICALL
    Java_com_retrogbm_EmulatorWrapper_gbaPressButton(JNIEnv*, jobject, jlong ptr, jint button, jboolean pressed)
    {
        if (GbaSession* session = ToSession(ptr)) session->SetButton(button, pressed);
    }

    JNIEXPORT void JNICALL
    Java_com_retrogbm_EmulatorWrapper_gbaSetFrameTimeMultiplier(JNIEnv*, jobject, jlong ptr, jfloat multiplier)
    {
        if (GbaSession* session = ToSession(ptr)) session->SetFrameTimeMultiplier(multiplier);
    }

    JNIEXPORT jstring JNICALL
    Java_com_retrogbm_EmulatorWrapper_gbaGetTitle(JNIEnv* env, jobject, jlong ptr)
    {
        GbaSession* session = ToSession(ptr);
        return env->NewStringUTF(session != nullptr ? session->Title().c_str() : "");
    }

    JNIEXPORT jintArray JNICALL
    Java_com_retrogbm_EmulatorWrapper_gbaGetVideoBuffer(JNIEnv* env, jobject, jlong ptr)
    {
        GbaSession* session = ToSession(ptr);
        const std::vector<uint32_t> pixels = session != nullptr ? session->Pixels() : std::vector<uint32_t>();

        jintArray result = env->NewIntArray(static_cast<jsize>(pixels.size()));
        env->SetIntArrayRegion(result, 0, static_cast<jsize>(pixels.size()), reinterpret_cast<const jint*>(pixels.data()));
        return result;
    }
}
