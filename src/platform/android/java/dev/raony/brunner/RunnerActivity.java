package dev.raony.brunner;

import android.util.Log;

import java.io.File;
import java.io.IOException;
import java.io.InputStream;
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
        Path link = target.resolve(name);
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
            Files.createSymbolicLink(link, library);
        }
    }

    @Override
    protected String[] getArguments() {
        // The game and the hard disk are in the app's shared files folder, where they can be
        // copied to over USB. Mods are in its own files folder, since code loads only from
        // there.
        File shared = getExternalFilesDir(null);
        File mods = new File(getFilesDir(), "mods");
        try {
            for (String id : getAssets().list("bundled")) {
                try {
                    installPackage(mods.toPath().resolve("bundled"), id);
                } catch (IOException error) {
                    Log.w("bRunner", "mods: could not install " + id, error);
                }
            }
        } catch (IOException error) {
            Log.w("bRunner", "mods: could not list bundled packages", error);
        }
        List<String> arguments = new ArrayList<>(Arrays.asList(
            "--game=" + new File(shared, "game.iso").getPath(),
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
