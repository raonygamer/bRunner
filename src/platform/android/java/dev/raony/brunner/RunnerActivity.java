package dev.raony.brunner;

import java.io.File;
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

    @Override
    protected String[] getArguments() {
        // The game and the hard disk are in the app's shared files folder, where they can be
        // copied to over USB. Mods are in its own files folder, since code loads only from
        // there.
        File shared = getExternalFilesDir(null);
        File own = getFilesDir();
        List<String> arguments = new ArrayList<>(Arrays.asList(
            "--game=" + new File(shared, "game.iso").getPath(),
            "--hdd=" + new File(shared, "storage").getPath(),
            "--mods=" + new File(own, "mods").getPath()));
        // Then the launch's own, as in: am start -n dev.raony.brunner/.RunnerActivity
        // --esa args --log=files
        String[] extra = getIntent().getStringArrayExtra("args");
        if (extra != null) {
            arguments.addAll(Arrays.asList(extra));
        }
        return arguments.toArray(new String[0]);
    }
}
