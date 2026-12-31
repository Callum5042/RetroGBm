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

    std::vector<Gba::Cheat> ToCheats(JNIEnv* env, jobjectArray cheat_codes)
    {
        jclass cheat_class = env->FindClass("com/retrogbm/CheatCode");
        jfieldID name_field = env->GetFieldID(cheat_class, "name", "Ljava/lang/String;");
        jfieldID code_field = env->GetFieldID(cheat_class, "code", "[Ljava/lang/String;");
        jfieldID enabled_field = env->GetFieldID(cheat_class, "enabled", "Z");

        std::vector<Gba::Cheat> cheats;
        const jsize count = env->GetArrayLength(cheat_codes);
        for (jsize i = 0; i < count; ++i)
        {
            jobject object = env->GetObjectArrayElement(cheat_codes, i);
            Gba::Cheat cheat;

            auto name = static_cast<jstring>(env->GetObjectField(object, name_field));
            cheat.name = ToString(env, name);
            env->DeleteLocalRef(name);

            auto codes = static_cast<jobjectArray>(env->GetObjectField(object, code_field));
            const jsize code_count = env->GetArrayLength(codes);
            for (jsize j = 0; j < code_count; ++j)
            {
                auto code = static_cast<jstring>(env->GetObjectArrayElement(codes, j));
                cheat.codes.push_back(ToString(env, code));
                env->DeleteLocalRef(code);
            }
            env->DeleteLocalRef(codes);

            cheat.enabled = env->GetBooleanField(object, enabled_field);
            env->DeleteLocalRef(object);
            cheats.push_back(std::move(cheat));
        }

        env->DeleteLocalRef(cheat_class);
        return cheats;
    }

    jobjectArray ToCheatCodes(JNIEnv* env, const std::vector<Gba::Cheat>& cheats)
    {
        jclass cheat_class = env->FindClass("com/retrogbm/CheatCode");
        jclass string_class = env->FindClass("java/lang/String");
        jmethodID constructor = env->GetMethodID(cheat_class, "<init>", "(Ljava/lang/String;[Ljava/lang/String;Z)V");

        jobjectArray result = env->NewObjectArray(static_cast<jsize>(cheats.size()), cheat_class, nullptr);
        for (jsize i = 0; i < static_cast<jsize>(cheats.size()); ++i)
        {
            const Gba::Cheat& cheat = cheats[i];
            jstring name = env->NewStringUTF(cheat.name.c_str());

            jobjectArray codes = env->NewObjectArray(static_cast<jsize>(cheat.codes.size()), string_class, nullptr);
            for (jsize j = 0; j < static_cast<jsize>(cheat.codes.size()); ++j)
            {
                jstring code = env->NewStringUTF(cheat.codes[j].c_str());
                env->SetObjectArrayElement(codes, j, code);
                env->DeleteLocalRef(code);
            }

            jobject object = env->NewObject(cheat_class, constructor, name, codes, static_cast<jboolean>(cheat.enabled));
            env->SetObjectArrayElement(result, i, object);
            env->DeleteLocalRef(name);
            env->DeleteLocalRef(codes);
            env->DeleteLocalRef(object);
        }

        env->DeleteLocalRef(cheat_class);
        env->DeleteLocalRef(string_class);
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

    JNIEXPORT jboolean JNICALL
    Java_com_retrogbm_EmulatorWrapper_gbaTick(JNIEnv*, jobject, jlong ptr)
    {
        if (GbaSession* session = ToSession(ptr))
        {
            session->Tick();
            return session->BatteryWriteFailed();
        }
        return false;
    }

    JNIEXPORT jboolean JNICALL
    Java_com_retrogbm_EmulatorWrapper_gbaStop(JNIEnv*, jobject, jlong ptr)
    {
        if (GbaSession* session = ToSession(ptr))
        {
            session->Stop();
            return session->BatteryWriteFailed();
        }
        return false;
    }

    JNIEXPORT jboolean JNICALL
    Java_com_retrogbm_EmulatorWrapper_gbaIsRunning(JNIEnv*, jobject, jlong ptr)
    {
        GbaSession* session = ToSession(ptr);
        return session != nullptr && session->IsRunning();
    }

    JNIEXPORT jboolean JNICALL
    Java_com_retrogbm_EmulatorWrapper_gbaPause(JNIEnv*, jobject, jlong ptr, jboolean paused)
    {
        if (GbaSession* session = ToSession(ptr))
        {
            session->Pause(paused);
            return session->BatteryWriteFailed();
        }
        return false;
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
        if (!session) { ThrowRuntimeException(env, "No game loaded"); return; }

        if (!session->SaveState(ToString(env, path)))
        {
            ThrowRuntimeException(env, "Unable to write the save state");
        }
    }

    JNIEXPORT void JNICALL
    Java_com_retrogbm_EmulatorWrapper_gbaLoadState(JNIEnv* env, jobject, jlong ptr, jstring path)
    {
        GbaSession* session = ToSession(ptr);
        if (!session) { ThrowRuntimeException(env, "No game loaded"); return; }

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

    JNIEXPORT jobjectArray JNICALL
    Java_com_retrogbm_EmulatorWrapper_gbaGetCheatCodes(JNIEnv* env, jobject, jlong ptr)
    {
        GbaSession* session = ToSession(ptr);
        return ToCheatCodes(env, session != nullptr ? session->Cheats().GetCheats() : std::vector<Gba::Cheat>());
    }

    JNIEXPORT void JNICALL
    Java_com_retrogbm_EmulatorWrapper_gbaSetCheatCodes(JNIEnv* env, jobject, jlong ptr, jobjectArray cheat_codes)
    {
        GbaSession* session = ToSession(ptr);
        if (session != nullptr) session->Cheats().SetCheats(ToCheats(env, cheat_codes));
    }

    // Why the codes, one per line, can't be used, or "" when they can. index
    // is where the cheat sits in the list, as the cheats before it can change
    // how its codes decode.
    JNIEXPORT jstring JNICALL
    Java_com_retrogbm_EmulatorWrapper_gbaValidateCheatCodes(JNIEnv* env, jobject, jlong ptr, jstring text, jint index)
    {
        GbaSession* session = ToSession(ptr);
        Gba::CheatSeeds seeds = session != nullptr ? session->Cheats().SeedsBefore(static_cast<size_t>(index)) : Gba::CheatSeeds{};
        const Gba::CheatValidation validation = Gba::ValidateCheatCodes(ToString(env, text), seeds);

        std::string message;
        if (!validation.valid)
        {
            message = validation.error_line > 0
                ? "Line " + std::to_string(validation.error_line) + ": \u201C" + validation.error_text + "\u201D " + validation.error
                : "Enter at least one code";
        }
        return env->NewStringUTF(message.c_str());
    }
}
