package dev.raony.brunner;

import android.util.Log;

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
