package dev.raony.brunner;

import android.util.Log;

import org.json.JSONException;
import org.json.JSONObject;

import java.io.BufferedInputStream;
import java.io.File;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.nio.charset.StandardCharsets;
import java.nio.file.DirectoryStream;
import java.nio.file.Files;
import java.nio.file.Path;
import java.nio.file.StandardCopyOption;
import java.nio.file.StandardOpenOption;
import java.util.HashSet;
import java.util.Set;
import java.util.UUID;
import java.util.zip.ZipEntry;
import java.util.zip.ZipFile;
import java.util.zip.ZipInputStream;

import static java.nio.file.LinkOption.NOFOLLOW_LINKS;

// Unpack trusted media packages once in private storage. Link only complete
// packages into discovery and drop the links when the source is removed.
final class MediaArchives {
    private final byte[] buffer = new byte[65536];
    private long remaining = 2L << 30;
    private int entries = 100000;

    private static JSONObject manifest(Path folder) throws IOException, JSONException {
        Path file = folder.resolve("mod.json");
        if (Files.size(file) > 1024 * 1024) {
            throw new IOException("Manifest too large");
        }
        return new JSONObject(new String(Files.readAllBytes(file), StandardCharsets.UTF_8));
    }

    private JSONObject unpack(InputStream stream, Path folder) throws IOException, JSONException {
        Files.createDirectory(folder);
        try (ZipInputStream zip = new ZipInputStream(new BufferedInputStream(stream))) {
            ZipEntry entry;
            while ((entry = zip.getNextEntry()) != null) {
                String name = entry.getName();
                Path target = folder.resolve(name).normalize();
                if (--entries < 0 || !target.startsWith(folder) || name.startsWith("/") || name.contains("\\")
                        || !folder.relativize(target).toString().equals(entry.isDirectory() ?
                                name.substring(0, name.length() - 1) : name)) {
                    throw new IOException("Invalid package entry");
                }
                boolean skip = entry.isDirectory() || (name.startsWith("lib/") && !name.startsWith("lib/android/aarch64/"));
                if (!skip) {
                    Files.createDirectories(target.getParent());
                }
                try (OutputStream output = skip ? null : Files.newOutputStream(target, StandardOpenOption.CREATE_NEW)) {
                    int size;
                    while ((size = zip.read(buffer)) != -1) {
                        remaining -= size;
                        if (remaining < 0) {
                            throw new IOException("Package too large");
                        }
                        if (output != null) {
                            output.write(buffer, 0, size);
                        }
                    }
                }
                if (!skip && !target.toFile().setReadOnly()) {
                    throw new IOException("Cannot protect " + name);
                }
            }
        }
        return manifest(folder);
    }

    private void extract(File source, Path stage, Path bundled) throws IOException, JSONException {
        if (source.getName().endsWith(".bmod")) {
            unpack(Files.newInputStream(source.toPath()), stage.resolve("0"));
            return;
        }
        try (ZipFile pack = new ZipFile(source)) {
            if (pack.size() > 128) {
                throw new IOException("Too many mods");
            }
            int index = 0;
            boolean hasRuntime = false;
            for (var files = pack.entries(); files.hasMoreElements();) {
                ZipEntry entry = files.nextElement();
                if (entry.isDirectory()) {
                    continue;
                }
                if (!entry.getName().endsWith(".bmod")) {
                    throw new IOException("Expected a .bmod");
                }
                JSONObject info = unpack(pack.getInputStream(entry), stage.resolve(Integer.toString(index++)));
                if (info.optBoolean("is_runtime")) {
                    // Match the runtime shipped in this APK. The native loader chooses the newest working copy.
                    JSONObject runtime = manifest(bundled);
                    if (hasRuntime || !runtime.optBoolean("is_runtime")
                            || !runtime.getString("id").equals(info.getString("id"))
                            || !runtime.getString("uuid").equals(info.getString("uuid"))) {
                        throw new IOException("Conflicting runtime in mod pack");
                    }
                    hasRuntime = true;
                }
            }
        }
    }

    static void sync(Path root, Path mods) throws IOException {
        Path cache = Files.createDirectories(mods.resolveSibling("archive-packages"));
        Set<Path> installed = new HashSet<>();
        try (DirectoryStream<Path> links = Files.newDirectoryStream(mods, "archive-*")) {
            for (Path link : links) {
                if (Files.isSymbolicLink(link) && Files.readSymbolicLink(link).startsWith(cache)) {
                    Files.delete(link);
                }
            }
        }
        try (DirectoryStream<Path> sources = Files.newDirectoryStream(root, "*.{bpack,bmod}")) {
            for (Path source : sources) {
                if (!Files.isRegularFile(source, NOFOLLOW_LINKS)) {
                    continue;
                }
                try {
                    String key = source.getFileName() + ":" + Files.size(source) + ":" + Files.getLastModifiedTime(source);
                    Path folder = cache.resolve(UUID.nameUUIDFromBytes(key.getBytes(StandardCharsets.UTF_8)).toString());
                    if (!Files.isDirectory(folder, NOFOLLOW_LINKS)) {
                        Path stage = Files.createTempDirectory(cache, "install-");
                        try {
                            new MediaArchives().extract(source.toFile(), stage, mods.resolve("bundled/bfoundry-apk"));
                            Files.move(stage, folder, StandardCopyOption.ATOMIC_MOVE);
                        } finally {
                            MediaMods.remove(stage);
                        }
                    }
                    installed.add(folder);
                    try (DirectoryStream<Path> packages = Files.newDirectoryStream(folder)) {
                        for (Path dir : packages) {
                            Files.createSymbolicLink(mods.resolve("archive-" + folder.getFileName() + "-" + dir.getFileName()), dir);
                        }
                    }
                } catch (IOException | JSONException | IllegalArgumentException error) {
                    Log.w("bRunner", "mods: could not install " + source, error);
                }
            }
        }
        try (DirectoryStream<Path> entries = Files.newDirectoryStream(cache)) {
            for (Path entry : entries) {
                if (!installed.contains(entry)) {
                    MediaMods.remove(entry);
                }
            }
        }
    }
}
