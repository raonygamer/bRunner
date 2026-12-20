package dev.raony.brunner;

import android.util.Log;

import java.io.File;
import java.io.IOException;
import java.nio.file.DirectoryStream;
import java.nio.file.Files;
import java.nio.file.Path;
import java.nio.file.StandardCopyOption;
import java.nio.file.attribute.BasicFileAttributes;

import static java.nio.file.LinkOption.NOFOLLOW_LINKS;

// Shared media is mounted noexec, and bFoundry requires assets inside the package.
// Mirror each media package in private storage, keeping settings and saves separate.
final class MediaMods {
    private static final String PREFIX = "media-";

    static void remove(Path path) throws IOException {
        if (Files.isDirectory(path, NOFOLLOW_LINKS)) {
            try (DirectoryStream<Path> children = Files.newDirectoryStream(path)) {
                for (Path child : children) {
                    remove(child);
                }
            }
        }
        Files.deleteIfExists(path);
    }

    private static void copy(Path source, Path target) throws IOException {
        BasicFileAttributes file = Files.readAttributes(source, BasicFileAttributes.class, NOFOLLOW_LINKS);
        if (file.isDirectory()) {
            if (!Files.isDirectory(target, NOFOLLOW_LINKS)) {
                Files.deleteIfExists(target);
                Files.createDirectory(target);
            }
            try (DirectoryStream<Path> children = Files.newDirectoryStream(source)) {
                for (Path child : children) {
                    copy(child, target.resolve(child.getFileName()));
                }
            }
            try (DirectoryStream<Path> cached = Files.newDirectoryStream(target)) {
                for (Path child : cached) {
                    if (Files.notExists(source.resolve(child.getFileName()), NOFOLLOW_LINKS)) {
                        remove(child);
                    }
                }
            }
            return;
        }
        if (!file.isRegularFile()) {
            throw new IOException("Unsupported package entry " + source);
        }
        if (Files.isRegularFile(target, NOFOLLOW_LINKS) && Files.size(target) == file.size()
                && Files.getLastModifiedTime(target).equals(file.lastModifiedTime())) {
            return;
        }
        if (Files.isDirectory(target, NOFOLLOW_LINKS)) {
            remove(target);
        }
        Path stage = Files.createTempFile(target.getParent(), "copy-", ".tmp");
        try {
            Files.copy(source, stage, StandardCopyOption.REPLACE_EXISTING);
            Files.setLastModifiedTime(stage, file.lastModifiedTime());
            if (!stage.toFile().setReadOnly()) {
                throw new IOException("Cannot protect " + stage);
            }
            Files.move(stage, target, StandardCopyOption.ATOMIC_MOVE, StandardCopyOption.REPLACE_EXISTING);
        } finally {
            Files.deleteIfExists(stage);
        }
    }

    static void sync(File media, Path mods) throws IOException {
        Path root = Files.createDirectories(media.toPath().resolve("mods"));
        Path cache = Files.createDirectories(mods.resolveSibling("media-packages"));
        Files.createDirectories(mods);
        MediaArchives.sync(root, mods);
        // Discovery follows only links published after a complete sync. A missing
        // package, including a removed runtime override, stops participating.
        try (DirectoryStream<Path> links = Files.newDirectoryStream(mods, PREFIX + "*")) {
            for (Path link : links) {
                Path target = cache.resolve(link.getFileName().toString().substring(PREFIX.length()));
                if (Files.isSymbolicLink(link) && Files.readSymbolicLink(link).equals(target)) {
                    Files.delete(link);
                } else if (Files.isDirectory(link, NOFOLLOW_LINKS) && Files.isSymbolicLink(link.resolve("mod.json"))
                        && Files.readSymbolicLink(link.resolve("mod.json")).equals(root.resolve(target.getFileName()).resolve("mod.json"))) {
                    remove(link);
                }
            }
        }
        try (DirectoryStream<Path> entries = Files.newDirectoryStream(cache)) {
            for (Path entry : entries) {
                if (Files.notExists(root.resolve(entry.getFileName()).resolve("mod.json"))) {
                    remove(entry);
                }
            }
        }
        try (DirectoryStream<Path> packages = Files.newDirectoryStream(root)) {
            for (Path dir : packages) {
                if (!Files.isDirectory(dir, NOFOLLOW_LINKS) || !Files.isRegularFile(dir.resolve("mod.json"), NOFOLLOW_LINKS)) {
                    continue;
                }
                Path target = cache.resolve(dir.getFileName());
                Path link = mods.resolve(PREFIX + dir.getFileName());
                try {
                    copy(dir, target);
                    Files.createSymbolicLink(link, target);
                } catch (IOException error) {
                    Log.w("bRunner", "mods: could not prepare " + dir, error);
                }
            }
        }
    }
}
