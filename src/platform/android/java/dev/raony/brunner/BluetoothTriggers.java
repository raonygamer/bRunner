package dev.raony.brunner;

import android.Manifest;
import android.app.Activity;
import android.content.pm.PackageManager;
import android.util.Log;

// SDL has already tried USB. Prefer the public service where available and
// never ask for a second permission after the user denies a controller.
final class BluetoothTriggers {
    static final int REQUEST_CONNECT = 0x4254;
    private AndroidHID hid = AndroidHID.supported() ? new AndroidHID() : null;
    private BluetoothHIDHost host;
    private boolean requested;
    private boolean paused;
    private boolean closed;

    synchronized boolean send(Activity activity, int product, byte[] effect) {
        if (closed) {
            return false;
        }
        if (hid != null && hid.unavailable()) {
            hid.close();
            hid = null;
        }
        if (hid != null) {
            return hid.send(activity, product, effect);
        }
        if (host == null && !paused && !DualSenseReport.isNeutral(effect)) {
            host = new BluetoothHIDHost(activity.getApplicationContext());
            activity.getMainExecutor().execute(() -> connect(activity));
        }
        return host != null && host.send(product, effect);
    }

    private synchronized void connect(Activity activity) {
        if (closed || activity.isFinishing() || activity.isDestroyed()) {
            return;
        }
        try {
            if (activity.checkSelfPermission(Manifest.permission.BLUETOOTH_CONNECT) == PackageManager.PERMISSION_GRANTED) {
                host.connect();
            } else if (!requested) {
                requested = true;
                activity.requestPermissions(new String[] {Manifest.permission.BLUETOOTH_CONNECT}, REQUEST_CONNECT);
            }
        } catch (RuntimeException error) {
            Log.w("bRunner", "Cannot request DualSense access", error);
        }
    }

    synchronized void permissionResult(int[] results) {
        if (!closed && requested && host != null && results.length == 1 && results[0] == PackageManager.PERMISSION_GRANTED) {
            host.connect();
        }
    }

    synchronized void setPaused(boolean value) {
        paused = value;
        if (hid != null) {
            hid.setPaused(value);
        } else if (host != null) {
            host.setPaused(value);
        }
    }

    synchronized void close() {
        closed = true;
        if (hid != null) {
            hid.close();
        } else if (host != null) {
            host.close();
        }
    }
}
