package dev.raony.brunner;

import android.bluetooth.BluetoothAdapter;
import android.bluetooth.BluetoothDevice;
import android.bluetooth.BluetoothManager;
import android.bluetooth.BluetoothProfile;
import android.content.Context;
import android.hardware.input.InputManager;
import android.os.Handler;
import android.os.HandlerThread;
import android.util.Log;
import android.view.InputDevice;

import org.lsposed.hiddenapibypass.HiddenApiBypass;

import java.lang.reflect.Method;
import java.util.Locale;

// Android 12 through 17.0 has a Bluetooth HID host but no public output
// report API. Only resolve the host's sendData method, after user consent.
final class BluetoothHIDHost implements BluetoothProfile.ServiceListener, InputManager.InputDeviceListener {
    private static final int HID_HOST = 4;
    private final Context context;
    private final HandlerThread thread = new HandlerThread("DualSense");
    private Handler worker;
    private BluetoothAdapter adapter;
    private volatile BluetoothProfile proxy;
    private volatile boolean closed;
    private volatile boolean paused;
    private volatile int ready;

    // Only touched on the output thread.
    private InputManager inputs;
    private BluetoothProfile profile;
    private Method output;
    private BluetoothDevice pad;
    private int product;
    private int sequence;
    private byte[] current;

    BluetoothHIDHost(Context application) {
        context = application;
    }

    void connect() {
        if (worker != null || closed) {
            return;
        }
        thread.start();
        worker = new Handler(thread.getLooper());
        worker.post(() -> {
            try {
                BluetoothManager manager = context.getSystemService(BluetoothManager.class);
                adapter = manager == null ? null : manager.getAdapter();
                InputManager input = context.getSystemService(InputManager.class);
                if (adapter != null && input != null && adapter.getProfileProxy(context, this, HID_HOST)) {
                    input.registerInputDeviceListener(this, worker);
                    inputs = input;
                }
            } catch (RuntimeException error) {
                Log.w("bRunner", "Bluetooth HID host unavailable", error);
            }
        });
    }

    @Override
    public void onServiceConnected(int id, BluetoothProfile service) {
        if (id != HID_HOST) {
            return;
        }
        if (closed) {
            detach(service);
            return;
        }
        proxy = service;
        worker.post(() -> {
            if (closed) {
                return;
            }
            try {
                output = HiddenApiBypass.getDeclaredMethod(service.getClass(), "sendData", BluetoothDevice.class, String.class);
                profile = service;
                select();
            } catch (ReflectiveOperationException | LinkageError | RuntimeException error) {
                Log.w("bRunner", "No Bluetooth HID output on this Android build", error);
            }
        });
    }

    @Override
    public void onServiceDisconnected(int id) {
        if (id == HID_HOST && !closed) {
            worker.post(() -> {
                profile = null;
                clear();
            });
        }
    }

    private void clear() {
        ready = 0;
        pad = null;
        current = null;
        sequence = 0;
    }

    private BluetoothDevice match() {
        // A single pad also exposes a touchpad and a motion sensor. Count
        // only gamepad interfaces and reject ambiguous USB/BT pairs.
        int count = 0;
        for (int id : inputs.getInputDeviceIds()) {
            InputDevice input = inputs.getInputDevice(id);
            if (input != null && input.supportsSource(InputDevice.SOURCE_GAMEPAD)
                    && input.getVendorId() == 0x054C && input.getProductId() == product) {
                ++count;
            }
        }
        if (count != 1) {
            return null;
        }
        BluetoothDevice match = null;
        for (BluetoothDevice device : profile.getConnectedDevices()) {
            String name = device.getName();
            if (name == null) {
                continue;
            }
            name = name.toLowerCase(Locale.ROOT);
            if (name.contains("dualsense") && name.contains("edge") == (product == 0x0DF2)) {
                if (match != null) {
                    return null;
                }
                match = device;
            }
        }
        return match;
    }

    private void select() {
        if (closed || profile == null || inputs == null || product == 0) {
            return;
        }
        BluetoothDevice next = null;
        try {
            next = match();
        } catch (RuntimeException error) {
            profile = null;
            Log.w("bRunner", "Cannot identify Bluetooth controller", error);
        }
        if (next != null && next.equals(pad) && ready == product) {
            return;
        }
        release();
        if (next != null) {
            pad = next;
            ready = product;
        }
    }

    @Override
    public void onInputDeviceAdded(int id) { select(); }
    @Override
    public void onInputDeviceRemoved(int id) { select(); }
    @Override
    public void onInputDeviceChanged(int id) { select(); }

    boolean send(int model, byte[] effect) {
        if (worker == null || closed) {
            return false;
        }
        if (ready != model) {
            // TriggerMotor retries after permission and discovery complete.
            if (!DualSenseReport.isNeutral(effect)) {
                worker.post(() -> {
                    product = model;
                    select();
                });
            }
            return false;
        }
        return worker.post(() -> {
            if (ready == model) {
                current = effect;
                if (!paused) {
                    write(effect);
                }
            }
        });
    }

    private void write(byte[] effect) {
        if (profile == null || pad == null) {
            return;
        }
        try {
            if (!Boolean.TRUE.equals(output.invoke(profile, pad, DualSenseReport.encodeHost(effect, sequence++)))) {
                clear();
            }
        } catch (ReflectiveOperationException | RuntimeException error) {
            profile = null;
            clear();
            Log.w("bRunner", "Bluetooth trigger output failed", error);
        }
    }

    private void release() {
        if (current != null && !DualSenseReport.isNeutral(current)) {
            write(DualSenseReport.neutral());
        }
        clear();
    }

    void setPaused(boolean value) {
        paused = value;
        if (worker != null && !closed) {
            worker.post(() -> {
                if (current != null) {
                    write(value ? DualSenseReport.neutral() : current);
                }
            });
        }
    }

    private void detach(BluetoothProfile service) {
        try {
            adapter.closeProfileProxy(HID_HOST, service);
        } catch (RuntimeException error) {
            Log.w("bRunner", "Cannot close Bluetooth controller profile", error);
        }
    }

    void close() {
        closed = true;
        if (worker != null) {
            worker.post(() -> {
                release();
                if (inputs != null) {
                    inputs.unregisterInputDeviceListener(this);
                }
                if (proxy != null) {
                    detach(proxy);
                }
            });
            thread.quitSafely();
        }
    }
}
