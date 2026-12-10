# bRunner

bRunner runs BLACK (2006, original Xbox) natively by translating its code at run time with [bJIT](vendor/bJIT), on the Xbox kernel exports of [bKRNL](vendor/bKRNL).

It is built for Linux, Windows and Android, and renders with Vulkan. It replaces the XDK's Direct3D, DirectSound and XInput libraries inside the game, and runs the rest of the game's own code.

Fixes to the game and mods come from the [runtime](packages/bFoundry): a mod bRunner loads from its mods folder and hands its `runner::Context`, with the recompiler, the kernel and bRunner's other parts.

The previous static recompiler, with its Direct3D 12 renderer, is [Blackout Legacy](https://github.com/raonygamer/blackout-legacy).

> [!NOTE]
> bRunner was named Blackout until December 2026. On its first run it moves the data Blackout kept to the user data folder where bRunner keeps its shader caches.
>
> The console's hard disk is now `storage` beside the executable. Saves from before are in that data folder's `storage` folder (`~/.local/share/brunner/storage` on Linux): name it with `--hdd`, or move it beside the executable.

## Status

bRunner is incomplete, but BLACK plays: its videos and menus at full speed, and its gameplay with its render targets and post-processing, sound and controllers.

### Measured

| System | Hardware | Build | Result |
| --- | --- | --- | --- |
| Linux | AMD Ryzen 5 9600X, 16 GB, Radeon RX 7600 | Release | About 1400 frames a second at 1080p |
| Windows | Intel Core i7-3770, 16 GB DDR3-1333, Radeon RX 580 | Release | About 270 frames a second on average at 1080p, without stutters |
| Android | Snapdragon 8 Elite phone | Release | About 120 frames a second at 720p and 110 at 1440p; held 120 for 15 minutes at 720p once the phone's heat had throttled its GPU |

### Platforms

- **Linux** is where bRunner is developed and tested.
- **Windows** builds are cross-compiled from Linux. Their tests run under Wine, which serves only as a test harness; the game itself has run on Windows.
- **Android** builds run on aarch64, through bJIT's aarch64 backend. That translation is a first one, direct and unoptimized, and is to be replaced. Other phones are untested.

### Known gaps

- **Depth read as color.** Z24S8 depth the title reads as A8R8G8B8 colors, or colors it reuses as depth, are converted on the GPU without the stencil, which reads as zero. 16-bit depth is not shared with color.
- **No OpenGL backend yet.** A system without Vulkan 1.1 and the extensions under [Building](#building) runs the game without rendering.
- **Android storage.** Saves copied over USB into the app's shared files folder belong to the shell, which the app may not write, so a hard disk in the app's own folder is used for now.
- **Android rotation.** The picture is rotated by the system's compositor rather than by bRunner.

### How it works

- **Uploads.** Vertex arrays and textures are copied to the GPU again only when bJIT reports writes to their pages, and vertex arrays that stay unchanged are kept in GPU buffers. bJIT marks the pages each of the game's stores writes, so asking costs no system call, on any system.
- **Pipelines.** Pipelines no earlier run used are built in the background. Meanwhile their draws use general shaders, which interpret the NV2A state at run time, linked from graphics pipeline libraries. On drivers without fast-linking graphics pipeline libraries, those draws wait for their pipelines instead. Pipelines of earlier runs are built before their draws.
- **Releases.** bRunner runs both releases of BLACK, the USA's and the European one, which it tells apart by their headers. It names the game's functions and data by their addresses in the USA release. The European release has the same code, moved by a fixed amount past a point in each section, so each address maps to it by rule.
- **Timing.** The game counts its time in console frames. The runtime gives its timer a step of real time, capped at the console's, and adjusts what the game counts per frame. Physics, debris, sounds, weapons, movement, the menus and the films then keep the console's speed at any frame rate, and bRunner's frames wait for the display rather than the console's interval. `--console-timing` keeps the console's timing. Without a runtime, the game runs unfixed at the console's 30 frames a second.

## Requirements

For about 60 frames a second:

| | Minimum |
| --- | --- |
| Processor | amd64, with 2 cores and 4 threads, as fast as an Intel Core i5 or i7 of the third generation (2012) or faster |
| Memory | 1 GB of free RAM |
| Graphics | Vulkan 1.1 with the extensions under [Building](#building), and 512 MB of video memory |
| System | Linux or Windows; the Android build has run only on a recent flagship phone |

Some measurements behind these, in a level of the first mission:

- BLACK ran at 134 frames a second on one thread of a Zen 5 core limited to 1.2 GHz, and at 351 on two of its cores and four threads at that clock.
- Processors with BMI2 (Intel from 2013, AMD from 2015) track the game's writes with fewer instructions.
- bRunner used 330 MB of RAM, and 130 MB of video memory at a render scale of 0.3. It uses more video memory at higher scales and resolutions.

## Building

Linux:

```sh
git submodule update --init --recursive
cmake --preset linux-release
cmake --build --preset linux-release
```

Release builds are what goes beside the game, so only debug builds have the tests. `-DBRUNNER_BUILD_TESTS=ON` adds them to any build:

```sh
cmake --preset linux-debug
cmake --build --preset linux-debug
ctest --preset linux-debug
```

### Needs

- CMake 3.25, Ninja and GCC 14 or newer.
- SDL3, the Khronos headers, nlohmann/json and the runtime, as submodules. On Linux, SDL3 needs the X11 or Wayland development headers to open a window.
- At run time, not the SDK: a Vulkan 1.1 driver with dynamic rendering, synchronization2, timeline semaphores and extended dynamic state 1 and 2, the extensions Vulkan 1.2 and 1.3 made core. bRunner uses graphics pipeline libraries with fast linking where the driver has them.

### Windows

Windows builds are cross-compiled from Linux, with clang-cl, lld-link and the Windows SDK and CRT that [xwin](https://github.com/Jake-Shadle/xwin) splats. `ctest` runs their tests under Wine when it is installed and they are built.

```sh
XWIN_ROOT=<xwin splat output> cmake --preset windows-cross
cmake --build --preset windows-cross
```

### Android

The Android app is built for aarch64, with:

- the NDK, named by `ANDROID_NDK_HOME`;
- for the APK, the SDK's build tools and a platform, named by `ANDROID_HOME`, with Java and `zip`. It is signed with the debug key in `~/.android/debug.keystore`.

```sh
ANDROID_NDK_HOME=<ndk> ANDROID_HOME=<sdk> cmake --preset android-aarch64-debug
cmake --build --preset android-aarch64-debug
adb install -r out/build/android-aarch64-debug/bRunner.apk
```

`android-aarch64-release` builds it with `-O3` and without debug information, through the NDK's toolchain on CMake's own Android support.

Only debug builds' APKs are debuggable by default. `-DBRUNNER_ANDROID_DEBUGGABLE=ON` makes a release one debuggable too, so that `run-as` reaches the app's files and profilers attach; the native code is the same.

On the phone:

- The app, `dev.raony.brunner`, runs `game.iso` from its shared files folder, `Android/data/dev.raony.brunner/files`.
- It loads mods from its own files folder, as Android loads code only from there. The build puts its runtime in `out/build/android-aarch64-debug/mods`, to copy there with `adb` and `run-as`.
- Options are passed as a launch's `args`, separated by commas: `adb shell am start -n dev.raony.brunner/.RunnerActivity --esa args --hdd=<folder>,--perf-map`.
- Its log goes to logcat, under the tag `bRunner`.

### What to copy

bJIT and bKRNL are built as shared libraries, which bRunner loads from its own folder: copy them with it.

| | Linux | Windows |
| --- | --- | --- |
| bRunner | `brunner`, `libbRunnerCore.so` | `bRunner.exe`, `bRunnerCore.dll` |
| bJIT and bKRNL | `libbJIT.so`, `libbKRNL.so` | `bJIT.dll`, `bKRNL.dll` |

The runtime is built into `mods/bundled/bfoundry` beside the executable: copy the `mods` folder too.

## Running

```sh
out/build/linux-release/bin/brunner [--option=value ...] [game]
```

On Windows the executable is `bRunner.exe`.

### The game

Use your own copy of the game: an image of its disc, as an `.iso` made by extract-xiso or a whole disc's dump, or its disc's files extracted.

By default, all beside the executable, bRunner:

- runs `game.iso`, or where there is none, the files in `game`;
- keeps the console's hard disk, with the game's saves, in `storage`;
- loads mods from `mods`.

An image is read where it is, a file at a time as the game asks, as the console reads its disc.

### What to expect

- It opens a window, titled with the release once the game boots, or renders offscreen where there is no display.
- The console reports a widescreen TV, so the game draws its picture for 16:9, as BLACK does on a console set to widescreen. bRunner shows it at 16:9, fitted to the window.
- It plays the title's sound on the default audio device. While the game shows no frames, paused or stalled, its sound pauses too, rather than its streams running dry and repeating.
- If the game reaches something not implemented yet, it stops and reports where.

### Options

Options are written `--name=value`, and switches also as `--name` alone. `--help` lists them.

**Where things are**

- `--game=<disc image, folder or default.xbe>`, `--hdd=<folder>` and `--mods=<folder>` put the game, the hard disk and the mods elsewhere. A bare argument is the game too.
- `RUNNER_MODS_DIR` names the mods folder where `--mods` does not. Where it is not set, builds set it to the repository's `run/mods`, which they share with the runtime's settings. They build the runtime there, as they do mods built against it, so the last build's runtime is the one there.
- `tools/package-mods.sh` builds the runtime for Linux, through `linux-debug`, and for Windows, through `windows-cross`, into the same folder, as a package carries each system's library.
- A build's `bin` folder also has `brunner.sh` (`brunner.cmd` on Windows). It runs bRunner on the repository's `run` folder: the game's image as `run/game.iso`, the hard disk in `run/storage` and the mods in `run/mods`, through `RUNNER_MODS_DIR`. Other arguments are passed on. Only the image, the runtime and the mods built there stay out of Git.

**Timing**

- `--console-timing` keeps the console's 30 frames a second and steps of a thirtieth, for comparing.
- `--uncapped` lets the game's frames go without waiting for vertical blanks, and presents without vertical sync where the driver can, whatever vertical sync and frame rate limit the runtime sets. It is for measuring how fast the game runs: the game's own timing is left as it is, so it runs faster than it should.

**Performance**

- `--gpu-threads=<0, 1 or 2>` sets the threads the graphics work on apart from the game's:
  - `2` gives the NV2A layer and the renderer one each;
  - `1` gives them one for both;
  - `0` gives them none, decoding and rendering on the game's own thread as each draw is made.

  By default it is `2` on processors that run six threads or more at once, and `1` below.
- `--write-tracking=off` turns off write tracking, so that textures are hashed and vertices streamed as they are without it.
- `--title-addressing=based` places the game's memory in a 4 GB block of its own, as bJIT does where the game's own addresses are taken, such as under Wine. `identity` requires its own addresses. Based addressing costs some speed, so it is used only where needed.
- `--magnum=<off, translation or background>` sets how Magnum, bJIT's optimizer, rewrites the game's code: not at all; as blocks are first translated, the default; or only the hot ones, on a thread of its own while the game runs. The last two report at exit what they rewrote.
- `--interpreted` has bJIT lift the game's code to bIL and interpret it instead of translating it. It is much slower, and is there to check bJIT's lifter on the whole game.
- `--lowered` has bJIT lift the game's code to bIL and lower it to host code rather than re-encode it, to check and measure the lowering on the whole game. `--lowering-without=forms` lowers without that optimization of the lowering, which leaves the slower code it stands on, to tell where a difference comes from, and `--lowering-with=<names>` lowers with ones bJIT does not start with. `--compare-blocks=direct:lowered` runs lowered and translates each block directly too, discarding that code, and logs where the lowered code covers other instructions or is larger as a warning, and where it is smaller as a notice.

**Diagnostics**

- `--log=<categories>` shows more of what bJIT and bKRNL do, on standard error and in color on a terminal, as a comma-separated list:

  | Category | Shows |
  | --- | --- |
  | `jit` | the blocks translated |
  | `magnum` | what bJIT's optimizer did to them |
  | `drops` | translations dropped |
  | `links` | exits linked, which are many |
  | `coherence` | where lowered blocks differ from the interpreter, with `--enforce-coherence` |
  | `lowering` | what each stage of the lowering made of each block, which are many |
  | `comparison` | where lowered blocks' code is larger or smaller than their direct translation's, with `--compare-blocks` |
  | `throughput` | what bJIT translated each second it translated, and the share of each stage of translation: decode, lift, magnum, the lowering's stages, encode, place |
  | `threads`, `memory`, `files`, `sections` | what the game asks the kernel for |
  | `bjit`, `bkrnl`, `all` | those groups |
  | `timings` | each line bRunner, the runtime and mods log starts with the seconds since bRunner started; debug builds only |

  The game's debug output, the kernel's warnings, and bJIT's drops, coherence, comparison and throughput lines are in every build. At exit bRunner reports how many blocks bJIT translated and how fast. The rest comes for every block or kernel call and costs a check there, so only debug builds have it by default: configure with `-DBJIT_LOGGING=ON` and `-DBKRNL_LOGGING=ON` to have `jit`, `magnum`, `links`, `lowering` and the kernel's categories in a release build.

  The same lines reach the runtime through its log feed (`runner::Context::Logs`), which keeps the last thousand or so, and asks bJIT and bKRNL for more categories only while a reader wants them. The runtime's F8 console and F9 toasts show it.
- `--perf-map` writes a map of the translated code, so that profilers can name the title's code: to `/tmp/perf-<pid>.map` on Linux, and to `perf-<pid>.map` in the app's cache folder on Android.
- `--dump-translation=<folder>` has bJIT write each block it translates to a folder of its own in the folder (`source.asm`, `lifted.bil`, `optimized.bil`, `target.asm`, linked to each other by line), and `linkings.json`, which lists what links to what. A thread of its own writes them, and drops blocks rather than make the game wait for the disk.

### Vulkan checks

The Vulkan backend's checks are environment variables:

| Variable | Effect |
| --- | --- |
| `RUNNER_VULKAN_VALIDATION=1` | Turns on the Vulkan validation layer, where it is installed |
| `RUNNER_FALLBACK_SHADERS=always` | Draws everything with the general shaders, to check them against the specialized ones |
| `RUNNER_FALLBACK_SHADERS=0` | Turns the general shaders off |
| `RUNNER_PUSH_DESCRIPTORS=0` | Has draws allocate descriptor sets, as on devices without `VK_KHR_push_descriptor` |

## Mods

### Packages

The mods folder holds packages, each a folder with a `mod.json` and its library.

- A package's library is named as each system names libraries, after the package's id in PascalCase: `libMyMod.so` on Linux and `MyMod.dll` on Windows for `my-mod`. A package may name its library otherwise, as the runtime's `libbFoundry.so` and `bFoundry.dll` are.
- A manifest's `executables` names the package's library for each system it is built for.
- bRunner's own library is `libbRunnerCore.so` on Linux and `bRunnerCore.dll` on Windows.

bRunner loads one package itself: the runtime, whose manifest has `is_runtime`. Of the runtimes installed in `mods` and `mods/bundled`, it loads the version `enabled.json` pins, else the newest. The runtime loads the rest; see its [README](packages/bFoundry/README.md).

### What the context hands them

Besides bRunner's parts, the context hands the runtime and mods:

- the **window**, which shows the system's dialog for choosing a file, as the MODS page imports packages;
- its **`Presentation`** ([include/runner/Presentation.hpp](include/runner/Presentation.hpp)), below;
- its **`Sound`** ([include/runner/Sound.hpp](include/runner/Sound.hpp)), which plays the title's 5.1 mix in 5.1, folded to stereo or to mono, or as the device's speakers are. The output's stream changes its channels as it plays.
- the **`Disc`** ([include/runner/Disc.hpp](include/runner/Disc.hpp)), which says which files the game's disc has, an image's or an extracted folder's alike, as the runtime asks for the languages the disc carries.

### Presentation

**Pausing.** Whether the game pauses while its window is in the background.

**Render resolution.** The resolution the game renders at, as a percent of the window's height. Every surface of the title is rendered scaled alike, and made anew when it changes.

**Interface.** Whether the game is drawing its interface now, as it begins and ends its HUD and menus in order with its drawing.

- While it is, what it draws into the back buffer without stencil is drawn into a target at the size the picture is shown at, so that text and icons stay sharp at any render scale, as Blackout Legacy drew its interface.
- That target has a depth of its own at that size, which takes the scene's depth, stretched, where the scene wrote it since, so that what the interface masks with depth stays sharp.
- The scene beneath is stretched into it, as presentation would have stretched it.

**Unshown frames.** A frame can be left unshown, the display keeping the one before, as the menus do between two pages.

**Sampling high-resolution targets.** A policy for draws that sample a target rendered above the title's resolution. The NV2A layer asks it whether each tap averages a box of the target. The step and tap count go in the fragment shader's uniforms, and the specialized shaders are keyed only on which stages take a box.

**Texture materials.** Draws that sample one of the title's textures can read a module's data texture instead:

- of one level, or a chain of them sampled linearly between levels;
- with fragment code the module writes through bRunner's public `ShaderWriter`, given the coordinates and the material's parameters;
- with the specialized shader keyed on the material's number, its key kept out of the shader cache's file, and no general shader standing in for it.

**Native drawing.** The runtime draws what it renders itself, such as text in its own fonts, with bRunner's renderer:

- images of its own, BGRA8, and triangles textured with them, coloured and cut to a rectangle;
- drawn into the title's pass in order with its draws, the title's push buffer executed first;
- at the interface's resolution while the title draws its interface.

**Colour matrix.** Each frame is shown through a colour matrix, applied on the renderer's thread as it presents.

**Displays and the window.** The displays and their modes, and the window's placement on one of them: fullscreen at a mode, borderless or windowed, made on the main thread.

**Vertical sync.** Changing it makes the swapchain anew in the other present mode, on the renderer's thread.

**Frame limit.** A limit on the frames the title shows a second, the display's refresh rate among them, which its swaps wait for.

**HDR output.** Where the renderer and the display have it, each frame, once pass observers have seen it, is:

- encoded as HDR10, PQ over BT.2020, at the display's SDR white and peak as SDL reports them;
- with its highlights lifted toward the peak where asked;
- into a swapchain in the HDR10 colour space.

**Frame rate.** The frames shown a second.

**Ending and restarting.** Requests to end the run or to restart it. A restart ends the run as quitting does, then starts bRunner again with the same command line, in the process a launcher such as Steam follows:

- on Linux, by replacing the process's image;
- on Windows, through the first process restarted, which waits for each next run.

## License

GPLv3, see [LICENSE](LICENSE).

| Component | License |
| --- | --- |
| bJIT, bKRNL, nlohmann/json | MIT |
| SDL3 | zlib |
| Khronos headers | Apache-2.0 or MIT |

Read [AGENTS.md](AGENTS.md) and [CONVENTIONS.md](CONVENTIONS.md) before contributing.
