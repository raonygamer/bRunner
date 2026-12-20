package dev.raony.brunner;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.Intent;
import android.net.Uri;
import android.os.Bundle;

import java.io.File;
import java.io.IOException;
import java.io.InputStream;
import java.nio.file.Files;
import java.nio.file.Path;
import java.nio.file.StandardCopyOption;

// Complete disc setup before SDL starts its native thread.
public final class LauncherActivity extends Activity {
    private static final int PICK_DISC = 1;
    private static native boolean isSupportedImage(String path);
    private AlertDialog progress;

    static File game(Activity activity) {
        File[] media = activity.getExternalMediaDirs();
        File legacy = new File(activity.getExternalFilesDir(null), "game.iso");
        if (media.length == 0 || media[0] == null) {
            return legacy;
        }
        File disc = new File(media[0], "game.iso");
        return disc.isFile() || !legacy.isFile() ? disc : legacy;
    }

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        if (game(this).isFile()) {
            launch();
        } else if (state == null || !state.getBoolean("picking")) {
            prompt("Select your BLACK Xbox ISO (USA or Europe). bRunner will copy it into Android/media/" +
                    getPackageName() + "/game.iso. Keep enough free space for the copy.");
        }
    }

    private boolean picking;

    @Override
    protected void onSaveInstanceState(Bundle state) {
        state.putBoolean("picking", picking);
        super.onSaveInstanceState(state);
    }

    private void prompt(String message) {
        new AlertDialog.Builder(this).setTitle("Set up BLACK").setMessage(message)
                .setPositiveButton("Choose ISO", (dialog, which) -> {
                    Intent open = new Intent(Intent.ACTION_OPEN_DOCUMENT).addCategory(Intent.CATEGORY_OPENABLE)
                            .setType("*/*").addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION);
                    picking = true;
                    startActivityForResult(open, PICK_DISC);
                })
                .setNegativeButton("Cancel", (dialog, which) -> finish())
                .setOnCancelListener(dialog -> finish()).show();
    }

    private void launch() {
        startActivity(new Intent(this, RunnerActivity.class));
        finish();
    }

    @Override
    protected void onActivityResult(int request, int result, Intent data) {
        super.onActivityResult(request, result, data);
        if (request != PICK_DISC) {
            return;
        }
        picking = false;
        if (result != RESULT_OK || data == null || data.getData() == null) {
            finish();
            return;
        }
        progress = new AlertDialog.Builder(this).setTitle("Setting up BLACK")
                .setMessage("Copying and checking the disc image…").setCancelable(false).show();
        new Thread(() -> {
            try {
                install(data.getData());
                runOnUiThread(() -> complete(null));
            } catch (IOException | SecurityException error) {
                runOnUiThread(() -> complete("Could not install this image. " + error.getMessage()));
            }
        }, "Disc import").start();
    }

    private void complete(String error) {
        if (!isFinishing() && !isDestroyed()) {
            progress.dismiss();
            if (error == null) {
                launch();
            } else {
                prompt(error);
            }
        }
    }

    private void install(Uri uri) throws IOException {
        Path target = game(this).toPath();
        Files.createDirectories(target.getParent());
        Path part = target.resolveSibling(".game.iso.part");
        try (InputStream input = getContentResolver().openInputStream(uri)) {
            if (input == null) {
                throw new IOException("Try another file provider.");
            }
            Files.copy(input, part, StandardCopyOption.REPLACE_EXISTING);
            System.loadLibrary("bRunnerCore");
            if (!isSupportedImage(part.toString())) {
                throw new IOException("Choose a BLACK Xbox ISO (USA or Europe).");
            }
            Files.move(part, target, StandardCopyOption.ATOMIC_MOVE);
        } finally {
            Files.deleteIfExists(part);
        }
    }
}
