# bRunner

bRunner runs BLACK (2006, original Xbox) natively on PC by translating its code at run time with [bJIT](vendor/bJIT), on the Xbox kernel exports of [bKRNL](vendor/bKRNL).

bRunner is built for Windows and Linux and renders with Vulkan. It replaces the XDK's Direct3D, DirectSound and XInput libraries inside the game, and runs the rest of the game's own code. Fixes to the game and mods come from the [runtime](packages/bFoundry), a mod bRunner loads from its mods folder and hands its `runner::Context`: the recompiler, the kernel and bRunner's other parts. The previous static recompiler, with its Direct3D 12 renderer, is [Blackout Legacy](https://github.com/raonygamer/blackout-legacy).

bRunner was named Blackout until December 2026. On its first run it moves the data Blackout kept to the user data folder bRunner keeps its shader caches in. The console's hard disk is now `storage` beside the executable: saves from before are in that data folder's `storage` folder (`~/.local/share/brunner/storage` on Linux), which `--hdd` can name or which can be moved there.

## Status

bRunner is incomplete. On Linux, BLACK plays its videos and menus at full speed and renders its gameplay, with its render targets and post-processing, sound and controllers. Known gaps:

- Z24S8 depth the title reads as A8R8G8B8 colors, or colors it reuses as depth, are converted on the GPU without the stencil, which reads as zero; 16-bit depth is not shared with color.
- Vertex arrays and textures are copied to the GPU again only when bJIT reports writes to their pages, and vertex arrays that stay unchanged are kept in GPU buffers. bJIT marks the pages each of the game's stores writes, so asking costs no system call, the same on Windows and Linux.
- Pipelines no earlier run used are built in the background while their draws use general shaders, which interpret the NV2A state at run time, linked from graphics pipeline libraries. On drivers without fast-linking graphics pipeline libraries, those draws wait for their pipelines instead. Pipelines of earlier runs are built before their draws.
- bRunner runs both releases of BLACK, the USA's and the European one, which tells apart by its header. It names the game's functions and data by their addresses in the USA release; the European release has the same code, moved by a fixed amount past a point in each section, so each address maps to it by rule.
- The game counts its time in console frames. The runtime gives its timer a step of real time, capped at the console's, and adjusts what the game counts per frame so that physics, debris, sounds, weapons, movement, the menus and the films keep the console's speed at any frame rate; bRunner's frames then wait for the display rather than the console's interval (`--console-timing` keeps the console's timing). Without a runtime, the game runs unfixed at the console's 30 frames a second.
- There is no OpenGL backend yet, so a system without Vulkan 1.1 and the extensions below runs the game without rendering.
- The Windows build is cross-compiled from Linux, and its tests run under Wine, which serves only as a test harness. It has run the game on Windows: on an Intel Core i7-3770 with 16 GB of DDR3-1333 and a Radeon RX 580, at about 270 frames a second on average at 1080p, without stutters.
- The Android build runs BLACK on AArch64, through bJIT's AArch64 backend, with Vulkan, sound and controllers. On a Snapdragon 8 Elite phone, a release build plays at about 120 frames a second at 720p and about 110 at 1440p, and held 120 for 15 minutes at 720p once the phone's heat had throttled its GPU. bJIT's AArch64 translation is a first one, direct and unoptimized, and is to be replaced; other phones are untested. Saves copied over USB into the shared files folder belong to the shell, which the app may not write, so a hard disk in the app's own folder is used for now, and the picture is rotated by the system's compositor rather than by bRunner.

## Requirements

For about 60 frames a second:

- Processor: x86-64, with 2 cores and 4 threads, as fast as an Intel Core i5 or i7 of the third generation (2012) or faster. Processors with BMI2 (Intel from 2013, AMD from 2015) track the game's writes with fewer instructions. In a level of the first mission, BLACK ran at 134 frames a second on one thread of a Zen 5 core limited to 1.2 GHz, and at 351 on two of its cores and four threads at that clock.
- Memory: 1 GB of free RAM; bRunner used 330 MB in that level.
- Graphics: Vulkan 1.1 with the extensions under [Building](#building), and 512 MB of video memory; it used 130 MB in that level at a render scale of 0.3, and uses more at higher scales and resolutions.
- System: Linux or Windows. The Android build has run only on a recent flagship phone.

## Building

```sh
git submodule update --init --recursive
cmake --preset linux-release
cmake --build --preset linux-release
```

Release builds are what goes beside the game, so only debug builds have the tests; `-DBRUNNER_BUILD_TESTS=ON` adds them to any build:

```sh
cmake --preset linux-debug
cmake --build --preset linux-debug
ctest --preset linux-debug
```

To build for Windows from Linux, with clang-cl, lld-link and the Windows SDK and CRT that [xwin](https://github.com/Jake-Shadle/xwin) splats, where `ctest` runs the tests under Wine when it is installed and they are built:

```sh
XWIN_ROOT=<xwin splat output> cmake --preset windows-cross
cmake --build --preset windows-cross
```

To build the Android app for AArch64, with the NDK (`ANDROID_NDK_HOME`) and, for the APK, the SDK's build tools and a platform (`ANDROID_HOME`), Java and `zip`, signed with the debug key in `~/.android/debug.keystore`:

```sh
ANDROID_NDK_HOME=<ndk> ANDROID_HOME=<sdk> cmake --preset android-a64-debug
cmake --build --preset android-a64-debug
adb install -r out/build/android-a64-debug/bRunner.apk
```

`android-a64-release` builds it with `-O3` and without debug information, through the NDK's toolchain on CMake's own Android support. Only debug builds' APKs are debuggable by default; `-DBRUNNER_ANDROID_DEBUGGABLE=ON` makes a release one debuggable too, so that `run-as` reaches the app's files and profilers attach, with the same native code.

The app, `dev.raony.brunner`, runs `game.iso` from its shared files folder (`Android/data/dev.raony.brunner/files`) and loads mods from its own files folder, as Android loads code only from there; the build puts its runtime in `out/build/android-a64-debug/mods`, to copy there with `adb` and `run-as`. Options are passed as a launch's `args`, separated by commas: `adb shell am start -n dev.raony.brunner/.RunnerActivity --esa args --hdd=<folder>,--perf-map`. Its log goes to logcat, under the tag `bRunner`.

bJIT and bKRNL are built as shared libraries, `libbJIT.so` and `libbKRNL.so` on Linux and `bJIT.dll` and `bKRNL.dll` on Windows, which bRunner loads from its own folder: copy them with it. The runtime is built into `mods/bundled/blackout-runtime` beside the executable; copy the `mods` folder with it too.

Needs CMake 3.25, Ninja and GCC 14 or newer. SDL3, the Khronos headers, nlohmann/json and the runtime are submodules; on Linux, SDL3 needs the X11 or Wayland development headers to open a window. Vulkan needs, at run time and not the SDK, a Vulkan 1.1 driver with dynamic rendering, synchronization2, timeline semaphores and extended dynamic state 1 and 2, the extensions Vulkan 1.2 and 1.3 made core. It uses graphics pipeline libraries with fast linking where the driver has them.

## Running

```sh
out/build/linux-release/bin/brunner [--option=value ...] [game]
```

On Windows the executable is `bRunner.exe`.

Use your own copy of the game: an image of its disc, as an `.iso` made by extract-xiso or a whole disc's dump, or its disc's files extracted. By default bRunner runs `game.iso` beside the executable, or where there is none, the files in `game`; it keeps the console's hard disk, with the game's saves, in `storage`, and loads mods from `mods`, all beside the executable. An image is read where it is, a file at a time as the game asks, as the console reads its disc. It opens a window, titled with the release once the game boots, or renders offscreen where there is no display. The console reports a widescreen TV, so the game draws its picture for 16:9, as BLACK does on a console set to widescreen, and bRunner shows it at 16:9, fitted to the window. If the game reaches something not implemented yet, it stops and reports where. It plays the title's sound on the default audio device; while the game shows no frames, paused or stalled, its sound pauses too, rather than its streams running dry and repeating.

Options are written `--name=value`, and switches also as `--name` alone; `--help` lists them:
- `--game=<disc image, folder or default.xbe>`, `--hdd=<folder>` and `--mods=<folder>` put the game, the hard disk and the mods elsewhere. A bare argument is the game too.
- `RUNNER_MODS_DIR` names the mods folder where `--mods` does not. Where it is not set, builds set it to the repository's `run/mods`, which they share with the runtime's settings, and build the runtime there, as they do mods built against it; the last build's runtime is the one there. `tools/package-mods.sh` builds the runtime for Linux, through `linux-debug`, and for Windows, through `windows-cross`, into the same folder, as a package carries each system's library.
- A build's `bin` folder also has `brunner.sh` (`brunner.cmd` on Windows), which runs bRunner on the repository's `run` folder: the game's image as `run/game.iso`, the hard disk in `run/storage` and the mods in `run/mods`, through `RUNNER_MODS_DIR`. Only the image, the runtime and the mods built there stay out of Git. Other arguments are passed on.
- `--console-timing` keeps the console's 30 frames a second and steps of a thirtieth, for comparing.
- `--uncapped` lets the game's frames go without waiting for vertical blanks, and presents without vertical sync where the driver can, to measure how fast it runs, whatever vertical sync and frame rate limit the runtime sets. The game's own timing is left as it is, so it runs faster than it should.
- `--gpu-threads=<0, 1 or 2>` sets the threads the graphics work on apart from the game's: `2` gives the NV2A layer and the renderer one each, `1` one for both, and `0` none, decoding and rendering on the game's own thread as each draw is made. By default it is `2` on processors that run six threads or more at once, and `1` below.
- `--write-tracking=off` turns off write tracking, so that textures are hashed and vertices streamed as they are without it.
- `--title-addressing=based` places the game's memory in a 4 GB block of its own, as bJIT does where the game's own addresses are taken, such as under Wine; `identity` requires its own addresses. Based addressing costs some speed, so it is used only where needed.
- `--magnum=<off, translation or background>` sets how Magnum, bJIT's optimizer, rewrites the game's code: not at all; as blocks are first translated, the default; or only the hot ones, on a thread of its own while the game runs. The last two report at exit what they rewrote.
- `--log=<categories>` shows more of what bJIT and bKRNL do, on standard error and in color on a terminal, as a comma-separated list: `jit` for the blocks translated, `magnum` for what bJIT's optimizer did to them, `drops` for translations dropped, `links` for exits linked, which are many; `threads`, `memory`, `files` and `sections` for what the game asks the kernel for; or `bjit`, `bkrnl` and `all`. The game's debug output and the kernel's warnings always show. The rest costs a check where bJIT translates and links and where the game calls the kernel, so only debug builds have it by default: configure with `-DBJIT_LOGGING=ON` and `-DBKRNL_LOGGING=ON` to have it in a release build. `timings`, in debug builds only, starts each line bRunner, the runtime and mods log with the seconds since bRunner started; release builds leave it out. The same lines reach the runtime through its log feed (`runner::Context::Logs`), which keeps the last thousand or so and asks bJIT and bKRNL for more categories only while a reader wants them: the runtime's F8 console and F9 toasts show it.
- `--perf-map` writes a map of the translated code to `/tmp/perf-<pid>.map` on Linux, and to `perf-<pid>.map` in the app's cache folder on Android, so that profilers can name the title's code.

The Vulkan backend's checks stay environment variables: `RUNNER_VULKAN_VALIDATION=1` turns on the Vulkan validation layer where it is installed, `RUNNER_FALLBACK_SHADERS=always` draws everything with the general shaders, to check them against the specialized ones, and `0` turns them off, and `RUNNER_PUSH_DESCRIPTORS=0` has draws allocate descriptor sets, as on devices without `VK_KHR_push_descriptor`.

## Mods

The mods folder holds packages, each a folder with a `mod.json` and its library, named as each system names libraries after the package's id in PascalCase: `libMyMod.so` on Linux and `MyMod.dll` on Windows for `my-mod`, unless the package names its library otherwise, as the runtime's `libbFoundry.so` and `bFoundry.dll`. A manifest's `executables` names the package's library for each system it is built for. bRunner's own library is `libbRunnerCore.so` on Linux and `bRunnerCore.dll` on Windows. bRunner loads one of them itself, the runtime, whose manifest has `is_runtime`: of the runtimes installed in `mods` and `mods/bundled`, the version `enabled.json` pins, else the newest. The runtime loads the rest; see its [README](packages/bFoundry/README.md).

Besides bRunner's parts, the context hands the runtime and mods its `Presentation` (`include/runner/Presentation.hpp`): whether the game pauses while its window is in the background, the resolution it renders at, as a percent of the window's height, which renders every surface of the title scaled alike and makes them anew when it changes, whether the game draws its interface now, as it begins and ends its HUD and menus in order with its drawing, from which what it draws into the back buffer without stencil is drawn into a target at the size the picture is shown at, with a depth of that size of its own, which takes the scene's depth stretched where the scene wrote it since, so that what it masks with depth stays sharp, the scene beneath stretched into it as presentation would have, as Blackout Legacy drew its interface, so that text and icons stay sharp at any render scale, leaving a frame unshown, the display keeping the one before, as the menus do between two pages, and a policy for draws that sample a target rendered above the title's resolution, which the NV2A layer asks whether each tap averages a box of the target, a step and a tap count in the fragment shader's uniforms, the specialized shaders keyed only on which stages take a box; texture materials, through which draws that sample one of the title's textures read a module's data texture, of one level or a chain of them sampled linearly between levels, with fragment code the module writes through bRunner's public `ShaderWriter`, given the coordinates and the material's parameters (the specialized shader keyed on the material's number, its key kept out of the shader cache's file, and no general shader standing in for it); native drawing, through which the runtime draws what it renders itself, such as text in its own fonts, with bRunner's renderer: images of its own, BGRA8, and triangles textured with them, coloured and cut to a rectangle, drawn into the title's pass in order with its draws (the title's push buffer executed first), at the interface's resolution while the title draws its interface; a colour matrix each frame is shown through, applied on the renderer's thread as it presents, the displays and their modes, the window's placement on one of them (fullscreen at a mode, borderless or windowed, made on the main thread), vertical sync (the swapchain made anew in the other present mode on the renderer's thread), a limit on the frames the title shows a second, the display's refresh rate among them, which its swaps wait for, HDR output where the renderer and the display have it (each frame, once pass observers have seen it, encoded as HDR10, PQ over BT.2020, at the display's SDR white and peak as SDL reports them, its highlights lifted toward the peak where asked, into a swapchain in the HDR10 colour space), the frames shown a second, and requests to end the run or to restart it. A restart ends the run as quitting does, then starts bRunner again with the same command line in the process a launcher such as Steam follows: on Linux by replacing the process's image, on Windows through the first process restarted, which waits for each next run. The window, also in the context, shows the system's dialog for choosing a file, as the MODS page imports packages. It hands them its `Sound` (`include/runner/Sound.hpp`), which plays the title's 5.1 mix in 5.1, folded to stereo or to mono, or as the device's speakers are, the output's stream changing its channels as it plays, and the `Disc` (`include/runner/Disc.hpp`) as well, which says which files the game's disc has, an image's or an extracted folder's alike, as the runtime asks for the languages the disc carries.

## License

GPLv3, see [LICENSE](LICENSE). bJIT, bKRNL and nlohmann/json are MIT licensed, SDL3 is zlib licensed, and the Khronos headers are Apache-2.0 or MIT.

Read [AGENTS.md](AGENTS.md) and [CONVENTIONS.md](CONVENTIONS.md) before contributing.
