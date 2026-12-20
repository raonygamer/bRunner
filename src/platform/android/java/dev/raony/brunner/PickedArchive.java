package dev.raony.brunner;

import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.Locale;

// Document providers can return a pipe. miniz needs a seekable file and the
// package importer uses the suffix to distinguish a pack from a single mod.
final class PickedArchive {
    static Path copy(Path directory, String name, InputStream input) throws IOException {
        String lower = name.toLowerCase(Locale.ROOT);
        if (!lower.endsWith(".bmod") && !lower.endsWith(".bpack") && !lower.endsWith(".zip")) {
            throw new IOException("Choose a .bmod, .bpack or preset .zip file.");
        }
        if (input == null) {
            throw new IOException("The document provider could not open this file.");
        }
        Path file = Files.createTempFile(Files.createDirectories(directory), "selected-", lower.substring(lower.lastIndexOf('.')));
        try (OutputStream output = Files.newOutputStream(file)) {
            long remaining = Math.min(64L << 30, file.toFile().getUsableSpace());
            byte[] buffer = new byte[256 * 1024];
            int size;
            while ((size = input.read(buffer)) != -1) {
                remaining -= size;
                if (remaining < 0) {
                    throw new IOException("Not enough space to import this archive.");
                }
                output.write(buffer, 0, size);
            }
        } catch (IOException | RuntimeException error) {
            Files.deleteIfExists(file);
            throw error;
        }
        return file;
    }
}
