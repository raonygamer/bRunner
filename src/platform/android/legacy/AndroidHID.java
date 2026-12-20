package dev.raony.brunner;

import android.content.Context;

// APK builds made with a compile SDK predating Android's HID host API.
final class AndroidHID {
    static boolean supported() {
        return false;
    }

    boolean unavailable() {
        return true;
    }

    boolean send(Context context, int product, byte[] effect) {
        return false;
    }

    void setPaused(boolean paused) {}

    void close() {}
}
