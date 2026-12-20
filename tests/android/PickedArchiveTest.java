package dev.raony.brunner;

import java.io.ByteArrayInputStream;
import java.io.IOException;
import java.io.InputStream;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.Arrays;

// Host-side tests for non-seekable Android document providers.
public final class PickedArchiveTest {
    private static void reject(Path directory, String name, InputStream input) throws IOException {
        try {
            PickedArchive.copy(directory, name, input);
            throw new AssertionError("Accepted invalid document " + name);
        } catch (IOException expected) {
            try (var files = Files.list(directory)) {
                if (files.findAny().isPresent()) {
                    throw new AssertionError("Partial archive left in cache");
                }
            }
        }
    }

    public static void main(String[] args) throws IOException {
        Path directory = Files.createTempDirectory("brunner-picker");
        byte[] data = new byte[524301];
        data[data.length - 1] = 42;
        for (String extension : new String[] { ".bmod", ".bpack", ".zip" }) {
            Path result = PickedArchive.copy(directory, "../../name" + extension.toUpperCase(java.util.Locale.ROOT),
                new ByteArrayInputStream(data));
            if (!result.getParent().equals(directory) || !result.toString().endsWith(extension)
                || !Arrays.equals(data, Files.readAllBytes(result))) {
                throw new AssertionError("Invalid copy of " + extension);
            }
            Files.delete(result);
        }
        reject(directory, "bad.zip.exe", new ByteArrayInputStream(data));
        reject(directory, "missing.bpack", null);
        reject(directory, "partial.bmod", new InputStream() {
            int remaining = 64;
            @Override
            public int read() throws IOException {
                if (remaining-- <= 0) {
                    throw new IOException("Disconnected");
                }
                return 1;
            }
        });
        for (String arg : args) {
            Path source = Path.of(arg);
            try (InputStream input = Files.newInputStream(source)) {
                Path result = PickedArchive.copy(directory, source.getFileName().toString(), input);
                if (Files.mismatch(source, result) != -1) {
                    throw new AssertionError("Corrupt copy of " + arg);
                }
                Files.delete(result);
            }
        }
        Files.delete(directory);
    }
}
