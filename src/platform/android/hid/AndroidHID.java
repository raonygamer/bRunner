package dev.raony.brunner;

import android.content.Context;
import android.hardware.hid.HidDevice;
import android.hardware.hid.HidDeviceListener;
import android.hardware.hid.HidManager;
import android.hardware.hid.Report;
import android.os.Build;
import android.os.OutcomeReceiver;
import android.util.Log;

import java.util.HashSet;
import java.util.concurrent.Executor;

// The outer class can load on older Android versions. Only resolve HID classes
// after the full SDK check, when SDL could not deliver a PS5 effect.
final class AndroidHID {
    private Channel channel;
    private boolean closed;
    private boolean missing;

    static boolean supported() {
        return Build.VERSION.SDK_INT >= 37 && Build.VERSION.SDK_INT_FULL >= Build.VERSION_CODES_FULL.CINNAMON_BUN_1;
    }

    // Some builds include the SDK classes without the HID service or the
    // app-level capability to enumerate controllers. No pad was opened yet.
    synchronized boolean unavailable() {
        return missing || (channel != null && channel.unavailable);
    }

    synchronized boolean send(Context context, int product, byte[] effect) {
        if (closed) {
            return false;
        }
        if (channel == null) {
            // Avoid a permission dialog just to tell an idle pad to release.
            if (DualSenseReport.isNeutral(effect)) {
                return false;
            }
            try {
                channel = new Channel(context.getApplicationContext());
            } catch (LinkageError | RuntimeException error) {
                closed = true;
                missing = true;
                Log.w("bRunner", "Android HID service unavailable", error);
                return false;
            }
        }
        return channel.send(product, effect);
    }

    synchronized void setPaused(boolean paused) {
        if (channel != null && !closed) {
            channel.setPaused(paused);
        }
    }

    synchronized void close() {
        closed = true;
        if (channel != null) {
            channel.executor.execute(channel::close);
        }
    }

    // The main executor serializes connection changes and report submission.
    // Android performs the permission request and HID writes asynchronously.
    private static final class Channel implements HidDeviceListener {
        final Executor executor;
        private final HidManager manager;
        private final HashSet<HidDevice> controllers = new HashSet<>();
        private HidDevice selected;
        private volatile HidDevice ready;
        private byte[] current;
        private boolean paused;
        private int sequence;
        private volatile boolean closed;
        private volatile boolean unavailable;

        Channel(Context context) {
            executor = context.getMainExecutor();
            manager = context.getSystemService(HidManager.class);
            executor.execute(() -> {
                try {
                    if (manager != null && manager.canEnumerateDevices()) {
                        manager.registerListener(this, executor);
                    } else {
                        closed = true;
                        unavailable = true;
                    }
                } catch (RuntimeException error) {
                    closed = true;
                    unavailable = true;
                    Log.w("bRunner", "Cannot watch Bluetooth controllers", error);
                }
            });
        }

        boolean send(int product, byte[] effect) {
            // TriggerMotor retries until permission and open have completed.
            HidDevice device = ready;
            if (closed) {
                return false;
            }
            if (device == null || device.getProductId() != product) {
                if (!DualSenseReport.isNeutral(effect)) {
                    executor.execute(() -> {
                        if (!closed && !paused && selected == null) {
                            open(product);
                        }
                    });
                }
                return false;
            }
            executor.execute(() -> {
                if (!closed && device == ready) {
                    current = effect;
                    if (!paused) {
                        write(device, effect, false);
                    }
                }
            });
            return true;
        }

        void setPaused(boolean value) {
            paused = value;
            if (ready != null && current != null) {
                write(ready, paused ? DualSenseReport.neutral() : current, false);
            }
        }

        @Override
        public void onHidDeviceAdded(HidDevice device) {
            if (closed || device.getVendorId() != 0x054C || (device.getProductId() != 0x0CE6 && device.getProductId() != 0x0DF2)) {
                return;
            }
            controllers.add(device);
            // SDL's Android input driver has no device path. Never guess
            // between identical pads, even if one of them uses USB.
            if (selected != null && !selected.equals(device) && selected.getProductId() == device.getProductId()) {
                release();
            }
        }

        @Override
        public void onHidDeviceRemoved(HidDevice device) {
            controllers.remove(device);
            if (device.equals(selected)) {
                ready = null;
                selected = null;
                disconnect(device);
            }
        }

        private void open(int product) {
            HidDevice match = null;
            for (HidDevice device : controllers) {
                if (device.getProductId() == product) {
                    if (match != null || device.getTransport() != HidDevice.TRANSPORT_BLUETOOTH) {
                        return;
                    }
                    match = device;
                }
            }
            if (match == null) {
                return;
            }
            final HidDevice candidate = match;
            selected = candidate;
            try {
                candidate.open(executor, new OutcomeReceiver<HidDevice, Exception>() {
                    public void onResult(HidDevice device) {
                        if (closed || selected != candidate) {
                            disconnect(device);
                        } else {
                            sequence = 0;
                            current = null;
                            ready = device;
                        }
                    }
                    public void onError(Exception error) {
                        failed(candidate, error);
                    }
                });
            } catch (RuntimeException error) {
                failed(candidate, error);
            }
        }

        private void write(HidDevice device, byte[] effect, boolean last) {
            Report packet = new Report(DualSenseReport.ID, DualSenseReport.encode(effect, sequence++));
            try {
                device.sendOutputReport(packet, executor, new OutcomeReceiver<Void, Exception>() {
                    public void onResult(Void unused) {
                        if (last) {
                            disconnect(device);
                        }
                    }
                    public void onError(Exception error) {
                        failed(device, error);
                    }
                });
            } catch (RuntimeException error) {
                failed(device, error);
            }
        }

        private void failed(HidDevice device, Exception error) {
            if (selected == device) {
                ready = null;
                // A denial must not reopen the prompt every 250 ms.
                selected = null;
                controllers.remove(device);
            }
            disconnect(device);
            Log.w("bRunner", "DualSense Bluetooth output failed", error);
        }

        private static void disconnect(HidDevice device) {
            try {
                device.close();
            } catch (RuntimeException error) {
                Log.w("bRunner", "Cannot close DualSense", error);
            }
        }

        private void release() {
            HidDevice device = selected;
            selected = null;
            ready = null;
            if (device != null && device.isOpen()) {
                write(device, DualSenseReport.neutral(), true);
            } else if (device != null) {
                disconnect(device);
            }
        }

        void close() {
            if (!closed) {
                closed = true;
                release();
                try {
                    manager.unregisterListener(this);
                } catch (RuntimeException error) {
                    Log.w("bRunner", "Cannot stop Bluetooth controller listener", error);
                }
            }
        }
    }
}
