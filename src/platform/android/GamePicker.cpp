#include "game/GameDisc.hpp"

#include <jni.h>

/// Validate the temporary media file before publishing the new disc.
/// @param env Calling Java environment.
/// @param path Absolute path in the application's media folder.
/// @return True for a supported BLACK Xbox disc image.
extern "C" JNIEXPORT jboolean JNICALL Java_dev_raony_brunner_LauncherActivity_isSupportedImage(JNIEnv* env, jclass, jstring path)
{
    const char* bytes = env->GetStringUTFChars(path, nullptr);
    if (!bytes)
        return JNI_FALSE;
    bool supported = false;
    try
    {
        supported = runner::game::GameDisc::IsSupportedImage(bytes);
    }
    catch (...)
    {
        // Do not let a failed read or parse unwind through Java.
    }
    env->ReleaseStringUTFChars(path, bytes);
    return supported;
}
