#include "platform/android/BluetoothTriggers.hpp"

#include <SDL3/SDL.h>
#include <jni.h>

namespace runner::platform::android
{
    bool SendBluetoothEffect(SDL_Gamepad* gamepad, std::span<const std::uint8_t> report)
    {
        constexpr Uint16 Sony = 0x054C;
        constexpr Uint16 DualSense = 0x0CE6;
        constexpr Uint16 Edge = 0x0DF2;
        const auto product = SDL_GetGamepadProduct(gamepad);
        if (report.size() != 47 || SDL_GetGamepadVendor(gamepad) != Sony || (product != DualSense && product != Edge) || SDL_GetAndroidSDKVersion() < 37)
            return false;

        auto* env = static_cast<JNIEnv*>(SDL_GetAndroidJNIEnv());
        if (!env)
            return false;
        if (env->PushLocalFrame(4) < 0)
        {
            env->ExceptionClear();
            return false;
        }
        bool sent = false;
        auto activity = static_cast<jobject>(SDL_GetAndroidActivity());
        if (activity)
        {
            const auto type = env->GetObjectClass(activity);
            const auto send = type ? env->GetMethodID(type, "sendBluetoothEffect", "(I[B)Z") : nullptr;
            const auto bytes = send ? env->NewByteArray(static_cast<jsize>(report.size())) : nullptr;
            if (bytes)
            {
                env->SetByteArrayRegion(bytes, 0, static_cast<jsize>(report.size()), reinterpret_cast<const jbyte*>(report.data()));
                if (!env->ExceptionCheck())
                    sent = env->CallBooleanMethod(activity, send, static_cast<jint>(product), bytes);
            }
        }
        if (env->ExceptionCheck())
        {
            env->ExceptionClear();
            sent = false;
        }
        env->PopLocalFrame(nullptr);
        return sent;
    }
}
