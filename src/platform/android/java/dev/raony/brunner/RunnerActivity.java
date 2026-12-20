package dev.raony.brunner;

import android.content.Intent;
import android.database.Cursor;
import android.net.Uri;
import android.provider.OpenableColumns;
import android.util.Log;
import android.widget.Toast;

import java.io.File;
import java.io.IOException;
import java.io.InputStream;
import java.nio.file.DirectoryStream;
import java.nio.file.Files;
import java.nio.file.Path;
import java.nio.file.StandardCopyOption;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;

import org.libsdl.app.SDLActivity;

// bRunner's activity: SDL's, which runs main from libmain.so on a thread of its own, with
// SDL linked into libbRunnerCore.so rather than a libSDL3.so of its own.
public class RunnerActivity extends SDLActivity {
    private final BluetoothTriggers triggers = new BluetoothTriggers();

    @Override
    public void onRequestPermissionsResult(int code, String[] permissions, int[] results) {
        if (code == BluetoothTriggers.REQUEST_CONNECT) {
            triggers.permissionResult(results);
            return;
        }
        super.onRequestPermissionsResult(code, permissions, results);
    }

    // Called by Gamepads after SDL declines a DualSense effect.
    public boolean sendBluetoothEffect(int product, byte[] effect) {
        return triggers.send(this, product, effect);
    }

    @Override
    protected void onPause() {
        triggers.setPaused(true);
        super.onPause();
    }

    @Override
    protected void onResume() {
        super.onResume();
        triggers.setPaused(false);
    }

    @Override
    protected void onDestroy() {
        triggers.close();
        super.onDestroy();
    }

    private volatile int documentRequest = -1;

    @Override
    public void startActivityForResult(Intent intent, int requestCode) {
        if (Intent.ACTION_OPEN_DOCUMENT.equals(intent.getAction())) {
            documentRequest = requestCode;
        }
        super.startActivityForResult(intent, requestCode);
    }

    private String displayName(Uri uri) {
        try (Cursor cursor = getContentResolver().query(uri, new String[] { OpenableColumns.DISPLAY_NAME }, null, null, null)) {
            if (cursor != null && cursor.moveToFirst() && !cursor.isNull(0)) {
                return cursor.getString(0);
            }
        }
        return uri.getLastPathSegment() == null ? "" : uri.getLastPathSegment();
    }

    @Override
    protected void onActivityResult(int request, int result, Intent data) {
        if (request != documentRequest) {
            super.onActivityResult(request, result, data);
            return;
        }
        documentRequest = -1;
        Uri uri = data == null ? null : data.getData();
        if (uri == null && data != null && data.getClipData() != null && data.getClipData().getItemCount() == 1) {
            uri = data.getClipData().getItemAt(0).getUri();
        }
        if (result != RESULT_OK || uri == null || !"content".equals(uri.getScheme())) {
            super.onActivityResult(request, RESULT_CANCELED, null);
            return;
        }
        final Uri document = uri;
        Toast.makeText(this, "Reading archive…", Toast.LENGTH_SHORT).show();
        new Thread(() -> {
            Intent selected;
            try (InputStream stream = getContentResolver().openInputStream(document)) {
                Path archive = PickedArchive.copy(getCacheDir().toPath().resolve("picked-archives"), displayName(document), stream);
                // SDL passes Uri.toString() to the game. Supply the private
                // absolute path directly, without a file:// scheme.
                selected = new Intent().setData(Uri.parse(archive.toString()));
            } catch (IOException | RuntimeException error) {
                Log.w("bRunner", "Could not read selected archive", error);
                selected = null;
            }
            Intent selection = selected;
            runOnUiThread(() -> finishSelection(request, selection));
        }, "Archive import").start();
    }

    private void finishSelection(int request, Intent selected) {
        if (isDestroyed() || isFinishing()) {
            return;
        }
        if (selected == null) {
            Toast.makeText(this, "Could not read archive. Check the file and free space.", Toast.LENGTH_LONG).show();
        }
        super.onActivityResult(request, selected == null ? RESULT_CANCELED : RESULT_OK, selected);
    }

    @Override
    protected String[] getLibraries() {
        // libbRunnerCore.so registers SDL's Java natives as it loads; the libraries it links
        // load with it.
        return new String[] { "bRunnerCore", "main" };
    }

    // The native library stays in Android's read-only install directory. Only
    // its manifest and resources need to be materialized for package discovery.
    private void copyAssets(String folder, Path target) throws IOException {
        Files.createDirectories(target);
        for (String entry : getAssets().list(folder)) {
            String source = folder + "/" + entry;
            Path destination = target.resolve(entry);
            if (getAssets().list(source).length != 0) {
                copyAssets(source, destination);
            } else {
                try (InputStream stream = getAssets().open(source)) {
                    Files.copy(stream, destination, StandardCopyOption.REPLACE_EXISTING);
                }
            }
        }
    }

    private void installPackage(Path bundled, String id) throws IOException {
        String folder = "bundled/" + id;
        String name = getAssets().list(folder)[0];
        Path target = bundled.resolve(id + "-apk");
        Path link = target.resolve("lib/android/aarch64").resolve(name);
        Path library = new File(getApplicationInfo().nativeLibraryDir, name).toPath();
        // Android changes the native install path on every update. Publish the
        // link last so an interrupted copy can be retried on the next launch.
        if (Files.isSymbolicLink(link)) {
            if (Files.readSymbolicLink(link).equals(library) && Files.isRegularFile(library)) {
                return;
            }
            Files.delete(link);
        }
        if (Files.isRegularFile(library)) {
            copyAssets(folder + "/" + name, target);
            Files.createDirectories(link.getParent());
            Files.createSymbolicLink(link, library);
        }
    }

    @Override
    protected String[] getArguments() {
        try {
            Path directory = getCacheDir().toPath().resolve("picked-archives");
            MediaMods.remove(directory);
            android.system.Os.setenv("BRUNNER_PICKED_ARCHIVES", directory.toString(), true);
        } catch (IOException | android.system.ErrnoException error) {
            Log.w("bRunner", "Could not clear the archive cache", error);
        }
        File shared = getExternalFilesDir(null);
        File mods = new File(getFilesDir(), "mods");
        try {
            Path bundled = Files.createDirectories(mods.toPath().resolve("bundled"));
            List<String> included = Arrays.asList(getAssets().list("bundled"));
            // Retire packages shipped by a previous APK, never user installs.
            try (DirectoryStream<Path> old = Files.newDirectoryStream(bundled, "*-apk")) {
                for (Path dir : old) {
                    String name = dir.getFileName().toString();
                    if (!included.contains(name.substring(0, name.length() - 4)) && !Files.isSymbolicLink(dir)) {
                        try (DirectoryStream<Path> libs = Files.newDirectoryStream(dir, "lib*.so")) {
                            for (Path lib : libs) {
                                if (Files.isSymbolicLink(lib) && Files.notExists(lib)) {
                                    MediaMods.remove(dir);
                                    break;
                                }
                            }
                        }
                    }
                }
            }
            if (included.contains("bfoundry")) {
                installPackage(bundled, "bfoundry");
            }
        } catch (IOException error) {
            Log.w("bRunner", "mods: could not prepare bundled runtime", error);
        }
        try {
            File[] media = getExternalMediaDirs();
            if (media.length != 0 && media[0] != null) {
                android.system.Os.setenv("BRUNNER_MEDIA_DIR", media[0].getAbsolutePath(), true);
                MediaMods.sync(media[0], mods.toPath());
            }
        } catch (IOException | android.system.ErrnoException error) {
            Log.w("bRunner", "mods: could not read shared media", error);
        }
        List<String> arguments = new ArrayList<>(Arrays.asList(
            "--game=" + LauncherActivity.game(this).getPath(),
            "--hdd=" + new File(shared, "storage").getPath(),
            "--mods=" + mods.getPath()));
        // Then the launch's own, as in: am start -n dev.raony.brunner/.RunnerActivity
        // --esa args --log=files
        String[] extra = getIntent().getStringArrayExtra("args");
        if (extra != null) {
            arguments.addAll(Arrays.asList(extra));
        }
        return arguments.toArray(new String[0]);
    }
}
