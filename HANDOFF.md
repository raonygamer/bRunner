# bRunner engineering handoff

**Snapshot • 17 December 2026, approximately 03:00 in São Paulo • RT work paused**

> **FIXED RAY BUDGET — DON'T INCREASE UNLESS EXTREMELY NECESSARY AND ASK FIRST**
>
> Use the committed **bGraphics 0.26.19** as the ceiling for each path. A paired fluorescent fixture has **two direct shadow queries total per eligible surface evaluation**, including Ultra. The local 0.26.20 experiment can issue eight. That change was rejected. **Do not ship it, treat it as a new baseline, or run a higher-budget experiment without prior approval.** See the [ray budget](#ray-budget) and [Tivliz tube investigation](#tivliz-tube-investigation).

## Read this first

This is a transfer of the state of the work. The longer rendering task was paused by request. Leave it paused until the user explicitly resumes it. The procedures below are for the next authorized test session. No new gameplay run was needed to prepare this document.

The goal when work resumes is lighting that follows the actual game world. A light can illuminate a visible wall even when its bulb is behind the camera. A building outside the frustum can shadow that wall. A moving object can receive reflections and also appear in them. Material, occlusion, light transport through the air, lens bloom and display exposure have different jobs. Test these separately, then test the final image in motion.

**The most important distinctions at this stop**

- **Tracing decision.** Use **FULL** as the requested default. Leave **CACHED** selectable. The local release already selects FULL. See [tracing modes](#tracing-modes) for the shipped default and exactly what FULL bypasses.
- **Running release.** The locally installed graphics package checked on disk is 0.26.19. Confirm what each new process actually loaded. A settings screen, a source version, an older process and a staged binary can all tell different stories.
- **Unfinished experiment.** The adjacent bGraphics checkout has a dirty 0.26.20 tube prototype, including an untracked shader. Preserve it. The geometry measurements and analytic integration are useful. The higher query count and visible striping disqualify this build.
- **Evidence.** There are 42 campaign unit profiles. The committed lighting suite at this point covers **six** units, Veblensk U1 and Treneska U1–5. There are additional probes, videos and older captures elsewhere. Those do not certify the other 36 units or every camera in the first six.
- **Rendering is still under review.** The volumetric noise reduction and extended fire work are in 0.26.19. Tube shape, cover shadows, some off-camera sources, thin geometry, material separation, weapon texture reconstruction, and the rest of the campaign still need work. A stable image can be stably wrong.
- **User data.** The normal release holds real settings, saves, light edits and a link to a shared audio cache. Use isolated profiles. Keep test windows on a separate headless display for their entire lifetime. Never commandeer a running game or the user's desktop.

### Jump to the work

| Need | Go to |
| --- | --- |
| Establish exactly which source and package apply | [Snapshot and provenance](#snapshot-and-provenance) · [Build and package checks](#build-and-package-checks) |
| Recover the sequence since the previous handoff | [History by phase](#history-by-phase) · [Commit index](#commit-index) |
| Find the responsible layer | [Runtime and platform](#runtime-and-platform) · [Game runtime and tools](#game-runtime-and-tools) |
| Understand the graphics pipeline | [Rendering path](#rendering-path) · [Ray budget](#ray-budget) · [Materials and reflections](#materials-and-reflections) |
| Work on light sources and visibility | [Light data and live state](#light-data-and-live-state) · [Air and fire](#air-and-fire) · [Tivliz tube investigation](#tivliz-tube-investigation) |
| Start a protected session, move the player, manage AI or step the CPU | [Runner debugger and protected gameplay](#runner-debugger-and-protected-gameplay) |
| Reproduce and measure | [Headless testing](#headless-testing) · [Debug views and motion](#debug-views-and-motion) · [Off-camera tests](#off-camera-tests) · [Evidence and performance](#evidence-and-performance) |
| Continue the campaign in order | [Campaign ledger](#campaign-ledger) · [Open work and acceptance](#open-work-and-acceptance) |
| Work on sound, texture restoration or presets | [Audio and offline generation](#audio-and-offline-generation) |

## Snapshot and provenance

Read [AGENTS.md](AGENTS.md) and [CONVENTIONS.md](CONVENTIONS.md) in this checkout and the applicable instructions of each other repo before editing. The paths below assume sibling checkouts under the same Git directory. Commands start at the bRunner root unless the section says otherwise.

The previous Claude handoff text was unavailable in this checkout. The reproducible start used here is the last revision before the first Codex-credited changes on 13 December in each existing repo, plus the histories of the two new mods. The [index](#commit-index) records **392 commits** through the code snapshot, including integrations, joint credits, reversals and updates to submodule pointers. This is a count of history entries, not 392 independent features. It excludes this handoff and uncommitted experiments. Dates use the development machine's São Paulo calendar. Git and package contents establish implementation. Reports and pictures establish symptoms. A diagnosis awaiting a controlled replay is marked accordingly.

| Repository and location | Prior revision excluded | Last revision included | Commits | Role at the stop |
| --- | --- | --- | ---: | --- |
| [bRunner](https://github.com/raonygamer/bRunner/tree/46d704727600638ed4bf85c1b2f7e943322e0507) · `.` | `8f4e277` | `46d7047` | 125 | Native host 1.0.439, core, renderer and mod integration |
| [bFoundry](packages/bFoundry) | `361a07a` | `4e78053` | 99 | Bundled runtime 1.1.285, game-specific behavior, SDK |
| [bJIT](vendor/bJIT) | `4a3e6cf` | `d8ec705` | 27 | CPU translation, guest execution and debug support |
| [bKRNL](vendor/bKRNL) | `4a61091` | `f1e2985` | 6 | Kernel exports, title services and disc index |
| [bGraphics](https://github.com/raonygamer/bGraphics/tree/21a0749db91d58f62af47e6cb9122ef51cd85166) · `../bGraphics` | Start at `ac7ceca` inclusive | `21a0749` | 129 | Graphics mod 0.26.19, last committed reference |
| [bAudio](https://github.com/raonygamer/bAudio/tree/c361df9f674d8a59d887e9dd6de582d32df4266c) · `../bAudio` | Start at `daf6d94` inclusive | `c361df9` | 6 | Audio mod 0.3.2 |

Use the submodule paths above when checking the dependencies actually selected by bRunner. Standalone sibling clones of bJIT and bKRNL can be at other revisions. bGraphics and bAudio are independent repos. A bRunner checkout alone cannot recreate their worktrees, installed packages, media or generated caches.

### Interfaces and on-disk identities

| Interface or package | Value at this snapshot | Why it matters |
| --- | --- | --- |
| [Core context](include/runner/Context.hpp) | `runner::Context::CurrentVersion = 32` | Shared host layout. Update the version when the layout changes. |
| Runtime entry ABI | `RuntimeABIVersion = 1` | The host loads bFoundry through this contract. |
| bFoundry mod API | `61` | The runtime and native mods must agree, independently of semantic version ranges. |
| bFoundry | `7c37cc81-34cb-4d7f-a735-c9ff2c4ae7fd` | `run/mods/bundled/bfoundry`, always active runtime |
| bGraphics | `6a1afe38-933e-4aa2-9efd-1cf263771839` | `@0.26.19`, requires bFoundry `^1.1.285` |
| bAudio | `92aa7562-44bf-432a-aaba-dac55a70bcc8` | `@0.3.2`, requires bFoundry `^1.1.283` |

The requested renumbering moved bRunner from 0.1.0 to 1.0.439 and bFoundry from 5.0.0 to 1.1.280. The request at that time was to use the 1.1 line for bGraphics. Later SDK work advanced the runtime to 1.1.285 and raised the actual minimums. Do not relax those minimums to make a loader warning disappear. Compare the API, exported symbols, context and submodule revisions. A matching human-readable bRunner version alone is insufficient.

Both optional packages are enabled by default and require a fresh process to change native code. In this installation `run/mods/enabled.json` had bGraphics enabled and no version pin in `versions`. Multiple versions are present. Look for the line `runtime: mods: started bGraphics 0.26.19` and the equivalent lines for other enabled mods, plus the backend and capability messages. Check for duplicate UUIDs, unsatisfied ranges and stale data overrides before attributing differences to shaders.

### Preserve the working state

- In bRunner the existing changes were `run/mods/data/bfoundry/settings.json` and `run/storage/Partition1/UDATA/45410083/1AAF1A0557B7/Profile`. The untracked bGraphics data and bAudio link also predate this document. Leave all of these alone.
- `run/mods/data/baudio` points to `$HOME/.local/share/bAudio` here. Recursively copying the mods tree can leave a test writing into that shared cache. Hard-linking mutable files has the same isolation problem. Copy only needed regular files into a new profile.
- `run/mods/data/bgraphics/lighting` contained 36 unit files at inspection. There is also a local `lighting-0.26.13` archive for the six earlier matching Veblensk and Treneska overrides. The old local `out/grass/retire.py` procedure belongs to that migration. Do not rerun it blindly. Compare files against the selected package and preserve genuine edits. Record whether a capture used packaged data or an override.
- In bGraphics, `git diff` alone misses `assets/shaders/rt/Tubes.hlsli`. Check `git status --short --untracked-files=all`. The full dirty set is listed [below](#tivliz-tube-investigation). Never clean the whole tree to obtain a baseline. Use the existing isolated 0.26.19 package or read the committed tree with `git show`.
- The game disc, per-user profile, exported textures, generated audio, native libraries, private recordings, access tokens and local test artifacts stay out of commits. Paths under `out/grass` are local recovery aids. Their presence is not guaranteed on a fresh clone.

```bash
for repo in . packages/bFoundry vendor/bJIT vendor/bKRNL ../bGraphics ../bAudio
do
    printf '\n%s\n' "$repo"
    git -C "$repo" status --short --branch
    git -C "$repo" log -1 --format='%H %ai %s'
done
git submodule status
git -C ../bGraphics diff --stat
git -C ../bGraphics ls-files --others --exclude-standard
```

## Tracing modes

**Use FULL as the requested default across RT. Keep CACHED available.** The user reported persistent artifacts with CACHED. This is a handoff decision only. The checked-in 0.26.19 menu still initializes fresh profiles to CACHED. Existing explicit selections should survive any future default change.

Under **Graphics → Ray Tracing → Tracing**, [Settings.cpp](https://github.com/raonygamer/bGraphics/blob/21a0749/src/Settings.cpp#L96) registers `rt_trace_mode` as LEVEL = 0, FULL = 1, CACHED = 2 with initial index 2. The menu assigns the selected index to `rt::Options`. Its raw struct initializer is separate. The inspected local release already has `bgraphics.rt_trace_mode = 1`. The archived `nat19h`, `fsr19h` and `carNat19h` profiles contain 2. Verify the effective mode for each take using its actual settings and log.

| Mechanism | Eligibility in the reference | With FULL selected |
| --- | --- | --- |
| AO visibility table | CACHED, masked AO, AO denoising, working cache allocation | Trace AO without the table |
| Sharing AO rays with GI | Cached AO path and GI filter eligibility | Bypassed |
| Jitter-aware RT cache | Depends on tracing mode and upscaler | Bypassed. Upscaler jitter can still exist. |
| World-space GI probes | CACHED, diffuse lighting and probe support | Bypassed |
| Direct light reservoir resampling (ReSTIR DI) | Optional in CACHED with eligible shadows and resources | Bypassed |
| Static reflection-hit reuse | CACHED, specular pass and compatible samples and resources | Bypassed |
| Reuse of settled lighting | Lighting preparation tests for a mode other than FULL | Request fresh lighting evaluation |

Follow [Renderer.cpp](https://github.com/raonygamer/bGraphics/blob/21a0749/src/rt/Renderer.cpp#L217-L364) for AO and [Lighting.cpp](https://github.com/raonygamer/bGraphics/blob/21a0749/src/rt/Lighting.cpp#L216-L290) for lighting. The AO table serves only AO. The mode switch reaches several other systems. FULL leaves SVGF, air history, FSR reconstruction, shader caches and reuse of unchanged BLAS/TLAS available. It keeps the selected quality tier, masks, sample limits and effect toggles.

Compare the same package, camera movement, quality, filters and warm-up. Record the switch frame and steady sequence. If only CACHED shows the fault, examine invalidation as visibility, geometry and source state change. If FULL also shows it, isolate the source pass and its reconstruction. Report frame cost separately. FULL can do more work where a previous answer would have been reused. The ray budget stays fixed.

## Ray budget

> **DON'T INCREASE UNLESS EXTREMELY NECESSARY AND ASK FIRST**
>
> This is a hard user constraint. Show why the existing budget cannot solve the measured problem, what alternatives were tried, the affected pass, quality tiers, worst-case query delta, actual scene cost and fallback. **Wait for explicit permission before increasing it**, even for an experiment. A faster average in a different scene does not grant permission.

Use the reference code at [21a0749](https://github.com/raonygamer/bGraphics/tree/21a0749db91d58f62af47e6cb9122ef51cd85166). The relevant paths below are relative to bGraphics. `Trace.z` is zero-based quality. Count actual calls to `TraceRayInline`, including callees. A cosine evaluation, a filter tap, an alpha candidate inside `Proceed()` and a fresh traversal are different costs. Record all four where relevant.

| Reference quantity | Low 0 | Medium 1 | High 2 | Ultra 3 |
| --- | ---: | ---: | ---: | ---: |
| AO guide spacing in pixels per axis | 2 | 2 | 1 | 1 |
| Preset AO hemisphere samples per guide texel | 1 | 2 | 1 | 3 |
| AO wavelet iterations | 3 | 4 | 4 | 5 |
| AO preset reach parameter | 1 | 1 | 2 | 2 |
| Surface lighting grid stride in pixels | 4 | 3 | 2 | 2 |
| Volumetric grid stride in pixels | 8 | 6 | 5 | 4 |
| Sky visibility queries per active air cell | 1 | 2 | 2 | 3 |
| Directional visibility queries per active air cell | 2 | 4 | 6 | 8 |
| Local air visibility per intersecting source, maximum | 2 | 2 | 2 | 2 |
| Local point with no measured radius per direct evaluation | 1 | 1 | 1 | 1 |
| Finite disk or sphere per direct evaluation, maximum | 2 | 4 | 6 | 8 |
| Extended flame per direct evaluation, maximum | 2 | 4 | 6 | 8 |
| **Twin strip per direct evaluation, both tubes combined** | **2** | **2** | **2** | **2** |
| Rejected 0.26.20 prototype, twin strip | 2 | 4 | 6 | 8 |

At 1920×1080 with Ultra and an unscaled scene, the guide can be 1920×1080, the surface grid 960×540 and the air grid 480×270. A 2×2 footprint means a quarter as many grid cells. The receiver depth, scene color, AO, local lighting, air, resolution of a diagnostic and final UI can all differ. Obtain the actual extent of each pass before explaining jagged edges. The grid is a sampling policy, not permission to quadruple the work in the shader.

### The multiplication that stopped the experiment

For **24** paired fixtures that all contribute at a receiver, the reference upper bound for that part of direct light is `24 × 2 = 48` shadow queries. The prototype at Ultra uses `24 × 2 × (3 + 1) = 192`, a fourfold increase. These counts describe one evaluation under full overlap. They are neither a global per-frame total nor a claim that 24 lights touch every pixel. Range, cone, normal, contribution threshold, BVH rejection and cache validity all matter. The same helper can also be reached by foreground and reflected-hit shaders. Replacing one light with many point lights, increasing grid density, repeating dispatches, or refreshing an otherwise reusable cache can raise total cost just as surely as increasing a loop bound.

### Read the source in this order

1. `src/rt/Renderer.cpp`, `Presets` and `Renderer::Record`. Honor the existing explicit AO sample and pass overrides. The adaptive preset can skip work for converged, stationary, low-variance visibility with periodic refresh. An explicit sample count must remain meaningful. High has one hemisphere ray on a denser grid than Medium. A simple comparison of the two sample numbers misses the spatial cost.
2. `assets/shaders/rt/Occlusion.hlsl`, `Rays.hlsli` and `Refine.hlsl`. A low-confidence receiver can need a short normal recovery query. The existing half-resolution refine shader takes the supported upsample when possible. Its exceptional unsupported pixels use eight initial samples, then two with usable history, capped at 16 frames and the configured limit. This is a pre-existing exception specific to that resolve. Keep its activation narrow. AO debug counters include details specific to the instrumented path.
3. `src/rt/Lighting.cpp` sets `SurfaceSteps`, `AirSteps`, history, optional probe and reservoir resources. `assets/shaders/rt/Lighting.hlsl` issues a directional blocker query when required. For a finite solar disk, `Hit.hlsli::solidShadow` already has four additional opaque probes for a qualifying near-edge hit on static unit triangles. It checks projected edge distance, blocker gap and grazing angle first. An interior sample can exit immediately. Keep that conditional path bounded.
4. `Hit.hlsli`, `local`, `transmission`, `flameIrradiance`, `tubes`. A disk uses opposing pairs. `diskVisibility` can infer circular-segment coverage when a single measured triangle edge agrees with every visibility sample. A corner or ambiguous silhouette retains sampled coverage. A flame uses a fitted vertical profile. A fluorescent pair has a **different two-query contract**. The per-light budget for disks does not transfer to strips.
5. `Lighting.hlsl`, `bounce` and `indirectLights`. One cosine-weighted bounce per refreshed eligible cell can hit the scene, evaluate a sun visibility term and choose a single weighted local-light visibility query within reach. A miss can sample the sky. A GI ray can supply one AO result only when the receiver, validity and sample agree. The host requires sharing enabled, cached tracing, filtered GI, GI reach at least the AO radius, and a full-resolution AO grid. The shader also limits sharing by depth. Never count all rays in both passes as saved.
6. `Lighting.hlsl::scattering` uses `1 + ((1 + q) >> 1)` sky samples and `2 + 2*q` directional samples when those terms contribute. Local integration clips the camera segment and splits at closest approach. Four quadrature positions per nonempty side estimate energy and a distribution. Only the selected site needs a visibility query on that side. The sides refer to distance along the camera ray, independently of the number of physical tubes. Preserve the two-query maximum across the whole fixture on that path.
7. `Reservoirs.hlsli`. Importance evaluation is arithmetic. It must not start a visibility query for every candidate. The optional cached resampling path handles overlapping dim static contributors, with an importance cutoff near `.001` and upper bound `.04`. Fewer than three eligible candidates fall back to exact evaluation. Strong and live sources retain exact treatment. A reprojection requires matching support and valid frame tags. A stationary receiver after a pan resolves exactly so a single random choice cannot become permanent. The host can fall back when storage or feature support is insufficient.
8. `Specular.hlsl` and `Foreground.hlsl`. The base reflected intersection is one ray on an eligible receiver without a retained hit. The pane search is a separate mask-2 traversal. Hit lighting can invoke `nearby` and a directional visibility query. Foreground diffuse can do the same. Filtered roughness does not authorize tracing a glossy fan. Inspect actual shader variants, including multisample and deferred paths.

### Budget review before any new run

```bash
git -C ../bGraphics show 21a0749:assets/shaders/rt/Hit.hlsli | grep -nE 'tubes\(|transmission\(|visible\(|Trace.z'
git -C ../bGraphics grep -nE 'TraceRayInline|Trace\.z|SurfaceSteps|AirSteps|s_FirstRays' 21a0749 -- assets/shaders/rt src/rt
git -C ../bGraphics diff -- assets/shaders/rt src/rt
git -C ../bGraphics status --short --untracked-files=all
```

Trace callers as well as loop bodies. Count candidate evaluations, active cells, accepted emitters, rays per accepted light, and extra work due to refresh and disocclusion. Compare worst-case and typical cost for a single fixture, a cluster, stationary and moving views. Check the fallback and shaded reflection paths even if the main resolve looks unchanged. Keep existing debug metrics separate from frame timings. There is no general whole-frame ray counter in the AO heatmap. A test that only greps for one loop or measures idle FPS cannot prove the budget held.

## Tivliz tube investigation

**Last engineering stop, level ID 4, unit 5.** The request is for fluorescent emission to span the luminous geometry. From below, at either end and while walking past, the nearby surfaces and air should respond to an extended source. A bright spot at the pivot and a blurred cone around it are insufficient. Keep one logical fixture tied to its actual transform and destructible state.

### Known inputs

- `src/scene/Mesh.cpp`, `FindFaces` and `Bind` read local triangles, account for the joint chain and place the measured shape. At this revision a 24-byte stream with material class 0 or 2 can provide the emitter mesh. `WhiteLight` is a tube candidate. `LobbyStripLight` needs corroborating glow. The class-10 glow supplies evidence such as tint. A shared texture by itself is insufficient proof of emission.
- `src/scene/Fixture.cpp`, `Fixture::FitTubes` sorts the local extents. It requires positive thickness, a width more than twice the depth, a length longer than the width and below 8 m. Measurement happens before world rotation. The half-length follows the long dimension. The short dimension defines a frame. A backed fitting starts 2 mm beyond the open face. Bare tubes use their centers, with no forced one-sided reflector. The half-spacing is `0.5 × (width − 2 × depth / √3)`.
- The local instrumented export `out/grass/probe20a/probes/level_04_unit_05.json` contains **27** records, **23 paired strips and four point-like records**. Representative measured center `(-330.388275, 12.719698, -1.516565)`, axis of emission `(0,-1,0)`, tube half-vector `(0,0,0.785553)` m, source radius `0.026621` m, half-spacing `0.062095` m, range `10` m. That is about **1.5711 m long, 5.32 cm diameter and 12.42 cm between axes**. Representative RGB is `(0.6863, 0.9333, 0.9333)`. The observed object `90cd98e796453c40` has parts mask `0000000000000001`. Keep identifiers lossless.
- Model evidence from the geometry investigation groups 13 along local Z, model `5b408baf07a36000`, 64 triangles, and 10 along local X, model `5b408baf07a36005`, 80 triangles. Treat the four `5b408ba85d61ee0e` cap-like cases separately. Inspect the `RubberRail` cap near local zero and the glow near `(0,-0.109,0)` before changing their shape. A cap is not proof that the object is a strip.
- Treat the data versions as different observations. The older local `out/grass/verified/level_04_unit_05.json` has 17 lights. The packaged 0.26.19 profile has `"lights": null`. The release data override has 27 records with two different backed-strip cosines, roughly .741 and .83. The experimental probe has 23 strips at .5 plus four other records. An explicit saved list bypasses automatic fitting. This alone can hide the effect of a fitting change in the release. Test a fresh data directory and a separate copy of the override.

### What the renderer does

`src/scene/Emitter.cpp` packs the two cylinders into one leaf. Negative `Colour.w` encodes half-spacing. `Shape.xyz` holds a half-span. For measured tubes `Shape.w = -8hr / (π × 0.08²)` where `h` is half-length and `r` is the measured radius. The area is two projected diameters times two half-lengths. `Cone.w` carries the beam cosine, including zero for bare tubes. The convention is shared by shader variants in `assets/shaders/Emitters.hlsli`. Do not silently change the non-RT fallback when changing the lighting decode.

**Committed 0.26.19.** The backed fixture still evaluates much of its falloff and receiver cosine about the center. The direct visibility helper samples two diagonal positions across the pair, with half the visibility coming from each. Bare cylinders have an additional shape approximation and shell treatment. Local scattering samples the aperture for visibility but its radiance weighting still has a central approximation. Geometry-based size metadata by itself did not solve the point-like appearance. A sampled grille can toggle a large fraction of light.

**Dirty 0.26.20, local tag 20a.** The experiment decodes radius for enclosed tubes too. `tubeAt` projects each span into the plane transverse to its axis, clips against the receiver hemisphere, and uses `v = x / sqrt(d² + x²)` with `d²` including squared radius. A finite width and the difference between endpoint values describe projected extent. `tubeRay` maps a selected quantile back to a real point, with a shell adjustment on bare cylinders. `tubeFocus` moves integration toward closest approach on the actual finite segment. The draft uses a backed cosine of .5 (half power at 60°), integrates both spans for local air, and changes the GI and reservoir weight paths. These are experimental choices.

The problem is in `tubeIrradiance`. Its outer loop walks two tubes and the inner loop uses `shadows ? Trace.z + 1 : 1`. With shadows enabled at Ultra, each of four positions per tube can call `visible`. This is the rejected eight-query path. The unshadowed importance variant is intended to evaluate weights only. Verify generated code and all direct callers when revisiting it. The prototype compiled and had local comparisons. The floor/direct view still showed objectionable bands. A passing build did not make this a release candidate.

| Dirty path under bGraphics | What to preserve or inspect |
| --- | --- |
| `CMakeLists.txt` and `README.md` | Draft version, shader dependencies and experimental description |
| `assets/shaders/Emitters.hlsli` | Tube area and radius decode, reflector representation, fallback branches |
| `assets/shaders/rt/Tubes.hlsli` | **Untracked** definitions for span integration, inverse projection, range and focus |
| `assets/shaders/rt/Hit.hlsli` | Direct integral and rejected nested visibility loop |
| `assets/shaders/rt/Lighting.hlsl` | Local air and bounce source sampling |
| `assets/shaders/rt/Reservoirs.hlsli` | Unoccluded importance evaluation |
| `src/scene/Fixture.cpp` | Inferred half-power angle for backed fixtures |

### Geometry lead still to investigate

The `Light_panel` cover over these fixtures contains narrow real crossbars. The initial local analysis placed them near local Y −0.0149 m, with approximately 11 bars, 0.15 m pitch, 0.0145 m width and 0.329 m span. The first grouping found 11 in 21 cases, 22 in one and none in one. A slight rotation around 0.1° can split two triangles of a single bar in axis-aligned comparisons. Recheck the anomalous pair in fixture-local coordinates and weld seams before treating these numbers as authoritative. This is evidence for the next experiment, **not implemented cover integration**.

A possible fixed-budget approach when authorized is to derive actual occluded intervals on each projected tube from the verified cover edges. Merge overlapping intervals in the tube frame, integrate the remaining measure, and use at most one representative visibility query per tube for the rest of the world. A representative point must lie on an open portion. Test grazing cases, the finite diameter, partially visible ends, a receiver exactly below a bar, disjoint open intervals, a covered fixture and intervening external geometry. Do not count a cover twice or remove the housing from unrelated rays. An uncertain fit should retain the existing bounded path. Any CPU extraction belongs with immutable mesh data. Bound GPU arithmetic, storage and register pressure as well as query count. Preserve the existing GI selection and air visibility limits. Do not draw a synthetic grille, split the source into a chain of points or use a screen-space blur to hide the bands.

### Reproduction coordinates

These are the requested player positions and look angles from `out/grass/tivTube19.job`. Y is the player position. The recorded standing camera is typically about 1.45 m higher. Angles are in radians. Scene slots are zero-based **within the route**. Keep the whole list if referring to P numbers. The camera can settle elsewhere due to a collision or fall.

| View | Player XYZ in m | Yaw | Tilt | Use or caveat |
| --- | --- | ---: | ---: | --- |
| P0 | -320.075, 10.203, -12.21 | -1.571 | 0.105 | Room overview, baseline timing |
| P1 | -330.05, 10.2, -5 | -0.09 | 0.31 | Pillar can obscure the fixture |
| P2 | -332.37, 10.2, -1.87 | 1.41 | 0.46 | Close oblique view, still, pan and timing |
| P3 | -330.3, 10.21, -2.84 | -0.06 | 0.681 | Look up near the housing, small collision shift |
| P4 | -333.92, 10.21, -1.78 | 1.57 | -0.35 | Floor and grille striping, timing |
| P5 | -342, 10.22, -4.34 | -0.1 | 0.22 | Other fixture from below |
| P6 | -345.3, 14, -11.7 | 0.94 | 0.44 | Upper route, check actual eye height |
| P7 | -342.34, 14, -12 | 0 | 0.55 | Elevated row of lights, pan and timing |
| P8 | -344, 14, -9.74 | 1.57 | 0.55 | Drops below requested position in the existing run |
| P9 | -326.7, 10.21, -11.7 | -1.56 | 0.36 | Side view |
| P10 | -349.6, 10.25, -22 | 0.84 | 0.31 | Far side of the room |
| P11 | -342, 10.2, -17.75 | -0.27 | 0.781 | Collision moved the player, reject for exact matching |

Start with **P2, P4 and P7**. Compare `tivStripRefu5d0p2.png`, `tivTube19u5d0p2.png` and `tivTube20au5d0p2.png` under `../bGraphics/out/grass`. For the floor compare `tivTube19u5d12p4.png` with `tivTube20au5d12p4.png`. The d0 and d14 videos for P2 and P7 on both RT variants are available locally with `.track` sidecars. Some modes have fewer views. Check the actual filenames and the successful JSON, and exclude `.rejected.*` frames. For P2 the .19 camera read back approximately `(-332.370,11.652,-1.870)` with heading `1.40957`. P6 read back eye Y 14.51 rather than 15.45. P8 and P11 moved substantially. Compare actual camera transforms for every pair.

## Headless testing

There are two separate requirements. Every graphical test must run **on a private headless display** without taking focus, moving desktop windows, capturing another application or changing the user's settings. Inside that display, deliberately put emitters, casters and reflected subjects **outside the camera frustum**. The second is a rendering test, described under [off-camera tests](#off-camera-tests). A headless run does not exercise it automatically.

### The local path that produced the recordings

These private helpers live under `../bGraphics/out/grass`. Git tracks none of them. Run from the **bGraphics root**. Read the helpers first if they have changed. The last successful route used the following chain.

| Item | Job and constraints |
| --- | --- |
| `tint.sh` | Reads `PROFILE` under `out/grass`, edits the private debug-view setting back to zero, sets campaign mode, launches the display wrapper, copies the shared log and checks for `DONE <tag>`. Never point it at the normal release. |
| `headless.sh` | Clears inherited display variables, creates a unique `runtime.XXXXXX`, uses private XDG state, PipeWire runtime and isolated D-Bus address. Starts PipeWire, WirePlumber policy and Gamescope in separate sessions. Gamescope uses `--backend headless -W 1920 -H 1080 -w 1920 -h 1080 -r 60`. The wrapper traps exit and terminates its owned groups in reverse order. |
| `playtint.py` | Starts `../bRunner/out/build/linux-release/bin/brunner` in the profile with explicit game, mods, HDD, loopback debug endpoint and write grant. It generates a fresh private token, uses X11 inside Gamescope, dummy SDL audio, restricted controller discovery and no MangoHud. Waits for Press Start, advances to a ready mission, starts the selected level and skips the film as needed. Its `finally` terminates and waits for its own child. |
| `seriesTint.py` | Waits for active, resident and settled state, travels to units, moves the player, checks debug labels, records PNG, JSON, optional grade, MP4 and camera track. Reads `refs/orig<level>u<unit>.json` **even when SCENES overrides the camera list**. A manual `SCENES` alone cannot replace a missing ref file in this helper. |
| `rlook.py` | Checks private X11 and runtime path, uses XTest only inside that display, calibrates mouse rotation from readback, corrects yaw and tilt, and discovers the debug row by label. Loads `cap.py`. |
| `cap.py` | Finds the Gamescope node in the **private** PipeWire graph. GStreamer converts BGRx to NV12 with a bounded queue. FFmpeg uploads frames to the local VAAPI render node and encodes H.264 at QP 13. This path does a system-memory transfer. Recording affects throughput. |
| `refs/`, `verified/`, `*.job`, `*.track`, `*.out`, `*.log`, `*.run` | Inputs and evidence, not part of the game. A historical job is a recipe to inspect. Reusing its tag can overwrite earlier results. |

The desktop recorder is unnecessary for this path. Use only an explicitly isolated source if a different recorder is required. Never fall back to the current monitor, current Wayland socket or current X server. The private setup still shares the physical GPU. Avoid concurrent heavy runs, including a comparison against another running game, and record competing load if unavoidable. Use low settings by default for non-graphics tests. The graphics comparisons below intentionally use their reference quality.

### Preflight and isolated profile

The following Bash block is a **future run recipe**, intended as one script in the bGraphics root after the pause is lifted. Use a unique directory and a unique capture tag. It copies disposable storage and the known-good mod package without its old caches. It excludes bAudio and personal lighting overrides. Use `fsr19h` instead of `nat19h` for the FSR comparison, with a new tag. Existing captures used the same bRunner binary plus the private profile's bundled runtime. Check both binaries if the host has changed since then.

```bash
set -euo pipefail
umask 077
test -d out/grass
test -r ../bRunner/run/game.iso
test -x ../bRunner/out/build/linux-release/bin/brunner
test -r ../bRunner/tools/debug-client.py
for tool in gamescope gamescopectl pipewire wireplumber pw-dump gst-launch-1.0 ffmpeg ffprobe setsid python3
do
    command -v "$tool" >/dev/null
done
for file in headless.sh tint.sh playtint.py seriesTint.py rlook.py cap.py refs/orig4u5.json
do
    test -r "out/grass/$file"
done
test -r /dev/dri/renderD128 && test -w /dev/dri/renderD128 || exit 1
python3 - <<'PY'
import ctypes, socket
for lib in ('libX11.so.6', 'libXtst.so.6'):
    ctypes.CDLL(lib)
with socket.socket() as s:
    s.bind(('127.0.0.1', 19673))
PY
ps -eo pid,ppid,pgid,sid,etime,comm | grep -E 'brunner|gamescope|Xwayland|pipewire|wireplumber|bAudioWorker|ffmpeg|gst-launch' || true
df -h out/grass

src=out/grass/nat19h
pkg=6a1afe38-933e-4aa2-9efd-1cf263771839@0.26.19
test -f "$src/mods/$pkg/mod.json"
test -f "$src/mods/bundled/bfoundry/mod.json"
printf '%s  %s\n' 1631e4a46e9ebd49074889c46e9cd2f310f223a2cb42a9502a678566bc4898e2 "$src/mods/$pkg/libbGraphics.so" | sha256sum -c -
test -z "$(find "$src/storage" "$src/mods/bundled/bfoundry" "$src/mods/$pkg" -type l -print -quit)"
dst=$(mktemp -d out/grass/replay.XXXXXXXX)
profile=$(basename "$dst")
tag="U5-$profile"
mkdir -p "$dst/mods/bundled" "$dst/mods/data/bfoundry" "$dst/mods/data/bgraphics"
cp -R "$src/storage" "$dst/"
cp -R "$src/mods/bundled/bfoundry" "$dst/mods/bundled/"
cp -R "$src/mods/$pkg" "$dst/mods/"
cp "$src/mods/enabled.json" "$dst/mods/"
for mod in bfoundry bgraphics
do
    cp "$src/mods/data/$mod/settings.json" "$dst/mods/data/$mod/"
done
# For exact historical replay omit this FULL override and record the seed mode.
python3 - "$dst/mods/data/bgraphics/settings.json" <<'PY'
import json, pathlib, sys
p = pathlib.Path(sys.argv[1])
data = json.loads(p.read_text())
data["bgraphics"]["rt_trace_mode"] = 1
p.write_text(json.dumps(data, indent=2) + "\n")
assert json.loads(p.read_text())["bgraphics"]["rt_trace_mode"] == 1
PY
printf 'Private profile %s, capture tag %s\n' "$dst" "$tag"
```

The render node above is a local recording dependency of `cap.py`. Confirm hardware capability and permissions on the machine in use. A different node or missing VAAPI encoder requires a private capture adapter or a still-only run. Changing the renderer, modifying a driver or using the user's monitor would be inappropriate. For a still-only run, skip the recording-specific prerequisites and set `RECORD=''` and `RECMODES=''`. The wrapper still expects its private audio services. It never needs the normal audio presets.

**Serialize these jobs.** The local helper uses fixed port 19673 and `out/grass/log`. Distinct tags alone do not isolate two simultaneous helpers. When a port is busy, identify the owner and leave unrelated processes alone. Use an independent port and log only in a separate private copy of the harness, or wait until free. Do not kill by process name.

### Replay a small U5 selection

Continue in the same Bash script. The reduced request below keeps P0–P7 indices, covers local light, indirect light and scattering, and records two moving views. For the original 12-point mapping see the [coordinates](#reproduction-coordinates). This is for the **reference** package. Do not substitute the 20a prototype.

```bash
export PROFILE="$profile" LEVEL=4 UNITS=5 WARM1=11 WARMU=8 CLEAN=1 SETTLE=.88 LIMIT=1320
export SCENES='{"5":[[-320.075,10.203,-12.21,-1.571,0.105],[-330.05,10.2,-5,-0.09,0.31],[-332.37,10.2,-1.87,1.41,0.46],[-330.3,10.21,-2.84,-0.06,0.681],[-333.92,10.21,-1.78,1.57,-0.35],[-342,10.22,-4.34,-0.1,0.22],[-345.3,14,-11.7,0.94,0.44],[-342.34,14,-12,0,0.55]]}'
export ONLY='{"5":{"0":[0,2,4,7],"12":[2,4,7],"14":[2,7],"13":[2,4,7]}}'
export MODES='0 12 14 13' RECORD='2 7' RECMODES='0 14'
unset BENCH BOOT F2 TAB SKY SEQ COUNTER PROBE SWEEP MOVE DY
bash out/grass/tint.sh "$tag" >"out/grass/$tag.trace" 2>&1 &
job=$!
printf 'Wrapper PID %s\n' "$job"
rc=0
wait "$job" || rc=$?
printf 'Wrapper exit %s\n' "$rc"
tail -n 16 "out/grass/$tag.run"
grep -E '^(CONFIG|SPAWN|AIMFAIL|CAMERA REJECT|SHOW|REC|LANE|DONE)' "out/grass/$tag.out"
test "$rc" -eq 0
grep -Fx "DONE $tag" "out/grass/$tag.out"
grep -F 'started bGraphics 0.26.19' "out/grass/$tag.log"
grep -F 'graphics: Vulkan' "out/grass/$tag.log"
```

A supervisor should monitor the running command from a separate shell or tool session. The launcher returns a child PID, the owned compositor and audio groups are separate sessions, and the helper prints a before/after process list. Record the PID, PGID, SID, start time and child tree while the job is live. Use `ps -eo pid,ppid,pgid,sid,lstart,etime,pcpu,pmem,comm` and the job's `.run`, `.out`, `.trace`, `.pw` and `.wp`. The game log is `out/grass/log` until the copy to `<tag>.log`. Check progress beyond boot, growing media, available disk, driver errors and steady memory. The recorded limit is a failsafe, not a reason to wait through a stall.

If a run stalls, identify **that run's** `bash out/grass/headless.sh <tag> ...` PID below the launcher, send TERM to the headless wrapper so its EXIT trap runs, and wait for cleanup. Killing only the outer shell can strand independent process groups. If a group remains, verify the group leader, start time, command and private runtime directory again before terminating only that owned group. Check descendants that started their own session too. Verify the Gamescope, Xwayland, game, launcher, PipeWire, WirePlumber, encoder, GStreamer, workers and private runtime directory are gone. Compare to the preflight inventory before retrying. Preserve any preexisting Xwayland, desktop audio daemon, game and recording. Never use broad `killall` or `pkill` cleanup.

Historical launches sometimes wrapped this in a separate `.job` that wrote `.pid` and `.done` and redirected to `.trace`. A manual `tint.sh` launch does not create those job markers by itself. Validate the exact tag, exit status, expected frames, `REC 0 0` for each recording, final log, JSON, MP4 decode and track, even if the wrapper printed DONE. `AIMFAIL` can be logged without aborting. A third failed position attempt can still save a capture. Reject mismatches explicitly.

### If the local helpers are missing

A fresh clone includes [the client](tools/debug-client.py), [the HTTP contract](packages/bFoundry/docs/debug-http.md), [the overlay guide](packages/bFoundry/docs/debug-overlay.md), [the debugger guide](docs/Debugger.md) and, separately, [the bGraphics lighting tools](https://github.com/raonygamer/bGraphics/tree/21a0749db91d58f62af47e6cb9122ef51cd85166/tools/lighting). It does not include a disc image, the user's private camera recordings, a ready game profile, or a universal video launcher. There are three distinct test modes.

1. **No display.** The host can run without a visible window. This is useful for nonvisual boot, API, logic and solver checks. It cannot on its own demonstrate a presented Vulkan RT image, control X11 input or supply the Gamescope video node.
2. **Private composited display.** For graphics use an isolated Gamescope session or another genuinely separate headless display with hardware acceleration. The private display and actual presentation are essential for matching these captures. Confirm the renderer in the log. A no-render fallback or software adapter invalidates an RT comparison.
3. **Instruction debugging.** Add `--debugger` only when original instruction boundaries and stepping are needed. It changes CPU optimization behavior. Regular release runs with `--debug-http` and a scoped write grant suffice for scene changes, settings, motion tests and measurements.

Here is a portable **Linux still-capture starting point** assembled from the working harness. It is a recipe, not a recorded run of this self-contained snippet. Start in bRunner. Supply `TEST_SEED` as an absolute path to a *disposable*, self-contained directory with `storage` and `mods`, one bundled bFoundry, one compatible bGraphics, the corresponding settings and enabled file. The copy prepared above is one example. On a fresh machine stage these from the same revisions and use a separate initialized test save. Do not use `run` as the seed. For the reference take verify RT enabled, FULL (1) and debug view zero on the private seed. Confirm the effective TRACING row in the live settings before attributing a result to FULL. Set `GAME_ISO` if the authorized local image is elsewhere.

```bash
set -euo pipefail
umask 077
export ROOT="$PWD"
export GAME_ISO="${GAME_ISO:-$ROOT/run/game.iso}"
: "${TEST_SEED:?Set TEST_SEED to an isolated profile directory}"
test -r "$GAME_ISO"
test -x "$ROOT/out/build/linux-release/bin/brunner"
test -f "$TEST_SEED/mods/bundled/bfoundry/mod.json"
test -f "$TEST_SEED/mods/data/bgraphics/settings.json"
test -d "$TEST_SEED/storage"
test "$(realpath "$TEST_SEED")" != "$(realpath "$ROOT/run")"
test -z "$(find "$TEST_SEED/mods" "$TEST_SEED/storage" -type l -print -quit)"
TAKE="$(mktemp -d)"
export TAKE
cp -R "$TEST_SEED/mods" "$TEST_SEED/storage" "$TAKE/"
printf 'Capture directory %s\n' "$TAKE"
unset DISPLAY WAYLAND_DISPLAY PIPEWIRE_REMOTE
export XDG_RUNTIME_DIR="$TAKE/runtime" XDG_STATE_HOME="$TAKE/state"
mkdir -m 700 "$XDG_RUNTIME_DIR" "$XDG_STATE_HOME"
export DBUS_SESSION_BUS_ADDRESS="unix:path=$XDG_RUNTIME_DIR/null"
export PIPEWIRE_RUNTIME_DIR="$XDG_RUNTIME_DIR"
export SDL_VIDEO_DRIVER=x11 SDL_AUDIO_DRIVER=dummy SDL_JOYSTICK_HIDAPI=0
export SDL_GAMECONTROLLER_IGNORE_DEVICES_EXCEPT=0xFFFF/0xFFFF MANGOHUD=0
BRUNNER_DEBUG_TOKEN="$(python3 -c 'import secrets; print(secrets.token_hex(32))')"
export BRUNNER_DEBUG_TOKEN
export PORT=19673
cat >"$TAKE/inside.py" <<'PY'
import ctypes as c, json, os, pathlib, runpy, socket, subprocess as sp, time
root = pathlib.Path(os.environ["ROOT"])
out = pathlib.Path(os.environ["TAKE"])
port = int(os.environ["PORT"])
if os.environ["XDG_RUNTIME_DIR"] != str(out / "runtime") or not os.getenv("DISPLAY","").startswith(":"):
    raise RuntimeError("Private X11 display missing")
with socket.socket() as check:
    check.bind(("127.0.0.1", port))
request = runpy.run_path(str(root / "tools/debug-client.py"))["request"]
log = (out / "game.log").open("w")
flags = ["--game=" + os.environ["GAME_ISO"], "--mods=" + str(out / "mods"),
         "--hdd=" + str(out / "storage"), "--debug-http=" + str(port), "--debug-write"]
if os.getenv("INSPECT_INSTRUCTIONS") == "1":
    flags += ["--debugger", "--gpu-threads=2"]
game = sp.Popen([str(root / "out/build/linux-release/bin/brunner"), *flags],
                cwd=out, stdout=log, stderr=sp.STDOUT)
def get(name, **args):
    code, body = request(port, name, args)
    if code != 200 or isinstance(body, dict) and ("error" in body or body.get("ok") is False):
        raise RuntimeError((name, code, body))
    return body
def wait(test, seconds=30):
    until = time.monotonic() + seconds
    while time.monotonic() < until:
        if game.poll() is not None:
            raise RuntimeError(("game exited", game.returncode))
        try:
            if test():
                return
        except (OSError, RuntimeError):
            pass
        time.sleep(.2)
    raise TimeoutError("Inspect game.log and the last successful stage")
def enter():
    x = c.CDLL("libX11.so.6")
    x.XOpenDisplay.restype = c.c_void_p
    d = c.c_void_p(x.XOpenDisplay(None))
    if not d:
        raise RuntimeError("No private display")
    try:
        xt = c.CDLL("libXtst.so.6")
        for down in (1, 0):
            xt.XTestFakeKeyEvent(d, 36, down, 0)
            x.XFlush(d)
            time.sleep(.08)
    finally:
        x.XCloseDisplay(d)
def selectable():
    return any(item["level"] == 4 and item["ready"] for item in get("missions"))
def settled(unit):
    scene = get("scene")
    m = get("mission")
    return (m.get("ready") and m.get("level") == 4 and "camera" in m and "player" in m
            and scene.get("unit") == unit and any(s.get("active") and s.get("settled")
            and s.get("resident") == unit for s in scene.get("slots", [])))
try:
    wait(lambda: "PressStart: listening" in (out / "game.log").read_text(errors="replace"))
    wait(lambda: get("status").get("write") is True)
    print(get("status"), flush=True)
    if not selectable():
        enter()
    wait(selectable)
    get("start", level=4)
    wait(lambda: get("mission").get("mission") or any(f["playing"] for f in get("films")), 60)
    if not get("mission").get("mission") and any(f["playing"] for f in get("films")):
        get("film", action="skip")
    wait(lambda: settled(1), 100)
    get("player", action="invulnerable", enabled=True)
    get("experiment", action="travel", unit=5)
    wait(lambda: settled(5))
    get("enemy", action="ignore", enabled=True)
    get("player", action="invulnerable", enabled=True)
    wait(lambda: get("mission").get("player", {}).get("invulnerable") and get("enemies").get("ignore_player"))
    time.sleep(8)
    if os.getenv("CONTROL_SCRIPT"):
        sp.run(["bash", os.environ["CONTROL_SCRIPT"]], cwd=root, check=True, timeout=60)
    get("player", action="move", position=[-332.37,10.2,-1.87], heading=1.41)
    time.sleep(1.5)
    state = {"mission":get("mission"), "scene":get("scene"), "settings":get("settings"),
             "enemies":get("enemies"), "status":get("status")}
    (out / "state.json").write_text(json.dumps(state, indent=2))
    os.environ["WAYLAND_DISPLAY"] = os.getenv("GAMESCOPE_WAYLAND_DISPLAY","gamescope-0")
    path = out / "view.png"
    sp.run(["gamescopectl","screenshot",str(path)], timeout=4, check=True)
    wait(lambda: path.is_file() and path.stat().st_size > 22000 and path.read_bytes()[-8:-4] == b"IEND", 5)
finally:
    if game.poll() is None:
        game.terminate()
        try:
            game.wait(4)
        except sp.TimeoutExpired:
            game.kill()
            game.wait()
    log.close()
PY
owners=()
finish_capture() {
    local i pid attempt
    for ((i=${#owners[@]}-1; i>=0; i--))
    do
        pid=${owners[i]}
        kill -TERM -- "-$pid" 2>/dev/null || true
        for attempt in {1..20}
        do
            kill -0 -- "-$pid" 2>/dev/null || break
            sleep .1
        done
        if kill -0 -- "-$pid" 2>/dev/null; then
            kill -KILL -- "-$pid" 2>/dev/null || true
        fi
        wait "$pid" 2>/dev/null || true
    done
    unset BRUNNER_DEBUG_TOKEN
}
trap finish_capture EXIT
trap 'exit 143' TERM HUP INT
setsid pipewire >"$TAKE/pipewire.log" 2>&1 &
owners+=("$!")
for attempt in {1..80}
do
    test -S "$XDG_RUNTIME_DIR/pipewire-0" && break
    sleep .05
done
test -S "$XDG_RUNTIME_DIR/pipewire-0"
setsid wireplumber -p policy >"$TAKE/wireplumber.log" 2>&1 &
owners+=("$!")
setsid gamescope --backend headless -W 1920 -H 1080 -w 1920 -h 1080 -r 60 -- python3 -u "$TAKE/inside.py" >"$TAKE/display.log" 2>&1 &
display_pid=$!
owners+=("$display_pid")
start=$SECONDS
while kill -0 "$display_pid" 2>/dev/null
do
    if ((SECONDS - start > 320)); then exit 1; fi
    sleep .5
done
wait "$display_pid"
test -s "$TAKE/view.png"
grep -E 'graphics: Vulkan|started bGraphics' "$TAKE/game.log"
```

Run that block as a separate noninteractive Bash script with job control off, in the background. This keeps the temporary environment and exit trap out of the user's shell and lets `setsid` own each new group. Inspect the before/after process inventory as above, then retire the disposable runtime and profile when the evidence is saved. Never publish the full directory. Its game profile is private. The sample uses the default tilt after travel, so it is a launch and positioning check. For an exact P2 match use mouse calibration and verify the forward vector as below. On a first boot the profile may still require setup. A transition or film can take longer than the waits. Inspect the logs and mission state before retrying a write. For a first failure check for a startup movie, wrong game revision, missing bundled assets, incompatible versions or an unavailable listener. Never issue input against the desktop to advance the game.

### Command sequence inside a disposable session

Use [tools/debug-client.py](tools/debug-client.py) in the same private environment as the game. The token in `playtint.py` belongs to that process and its child. These examples assume **your own private session** and the same `BRUNNER_DEBUG_TOKEN` in its controller. Do not try to extract a token from another process. The listener is opt-in, on IPv4 loopback. A local authenticated client with write permission can alter state. Omit `--debug-write` for read-only inspection.

```bash
python3 tools/debug-client.py --port "$PORT" status
python3 tools/debug-client.py --port "$PORT" missions
python3 tools/debug-client.py --port "$PORT" mission
# Only at ready mission selection, once
python3 tools/debug-client.py --port "$PORT" start level=4
# If a film is actually playing
python3 tools/debug-client.py --port "$PORT" film action=skip
# Once running, wait for a settled active slot
python3 tools/debug-client.py --port "$PORT" scene
python3 tools/debug-client.py --port "$PORT" experiment action=travel unit=5
# Poll scene and mission again until U5 is active, resident and settled
python3 tools/debug-client.py --port "$PORT" player action=move 'position=[-332.37,10.2,-1.87]' heading=1.41
python3 tools/debug-client.py --port "$PORT" mission
python3 tools/debug-client.py --port "$PORT" settings
python3 tools/debug-client.py --port "$PORT" settings 'path=[3,2]'
python3 tools/debug-client.py --port "$PORT" settings 'path=[3,2,4]'
```

- Logical level IDs can differ from campaign order and disc IDs. Units are one-based. `experiment action=travel` restarts at a unit. A load request can queue work without changing the current unit. A travel test alone does not reproduce a walk across a streaming boundary.
- Use labels and the returned availability/step fields. With the reference set of mods, `[3,2]` reached GRAPHICS and `[3,2,4]` the RT page. Other packages, language and feature support can alter the path. Find `DEBUG VIEW`, step the required **difference** from the current choice with `option`, then read it back. For example, if `row` was found dynamically, the argument is `"changes=[{\"row\":$row,\"direction\":1}]"`. Direction −1 steps left, +1 right and 0 confirms. Apply only where required. Opening and closing a page may persist changes in the test profile.
- Writes run on a title frame. A 202 response means an operation may already be in progress. Inspect the state before retrying. A 503 can indicate the request timed out before dispatch. A 409 calls for a state or launch-flag check. The CLI returns 3 for 202. Do not send a second toggle on an ambiguous result. Replace any stale runtime entity or hook IDs after a level change.
- Once in the right place, read `camera.heading` and `asin(camera.forward[1])`. The local method calibrates with a small relative mouse move, measures the actual change per axis, wraps yaw differences with `remainder(delta, 2π)` and repeats bounded motion until the error is small. Use camera position and forward vector from the shot, not the command payload, when deciding whether a comparison is valid.
- Check the recorded mission level, scene unit, slot state, camera, actual graphics node, resolution, debug label, RT enablement and package version. The checker requires a finite eye, horizontal miss under .2 m, height 0 to 2.5 m above target feet, forward-vector error under .008 and less than .12 m eye displacement from the matched original. The local aim target was roughly .004 rad. Even a pair inside those bounds may need a tighter registration for a one-pixel wire.

## Runner debugger and protected gameplay

**Fastest way to keep a gameplay test alive.** In a disposable game already in a mission, use **F7 → PLAYER → INVULNERABLE → ON**. Use **HEAL** once if the player is already hurt. Enable **ENDLESS AMMO** if needed for a repeatable action. Under **ENEMIES**, choose **AI IGNORES ME** when you need a steady camera. Use **F4** for WATCH so the game receives controls while the panels remain visible. Close or unpin the panels for clean video. For a scripted run use [the protected test below](#protected-test-from-the-local-client). These are bFoundry's title-thread tools. They work at normal translation speed and require no CPU stop.

| What you need | Launch choice in the isolated instance | Verify |
| --- | --- | --- |
| Manual gameplay and mod setup | bFoundry loaded, no special flags | F7 opens MISSIONS, PLAYER, ENEMIES, SCENE and SETTINGS. Mod tools appear when the relevant packages register. |
| Scripted observation | Fresh `BRUNNER_DEBUG_TOKEN` and `--debug-http=<port>` | `status` reports `write=false`. Reads work. Leave this as the default for observation. |
| Reproducible gameplay, travel, settings, camera controls | Add `--debug-write` on that instance | `status` reports `write=true`, `debugger=false`. This is the usual graphics test mode. |
| Instruction inspector in its own UI | `--debugger --gpu-threads=2` with bFoundry | F6 requests a stop. The separate renderer can still show the inspector. |
| Scripted CPU stepping | Combine both debugger flags with token, listener and write access | `status` reports `debugger=true` and `write=true`. `threads` enumerates guest IDs. Exclude this mode from timings. |

Start with [bRunner's debugger guide](docs/Debugger.md), [the client](tools/debug-client.py), [F7 controls](packages/bFoundry/docs/debug-overlay.md), [HTTP API](packages/bFoundry/docs/debug-http.md) and [the integration test](tests/DebugHTTP.py). The definitive implementations here are `packages/bFoundry/src/debug/http/{Host,Title,Server}.cpp`, `src/debug/{MissionTools,LevelRegistry,PlayerDirector,EnemyDirector,FreeCamera}.cpp` and `src/ui/debug/DebugOverlay.cpp` inside bFoundry. Some documentation uses a convenience launch script that selects the user's real `run` folder. For automated testing use [the isolated launch](#if-the-local-helpers-are-missing) with the actual binary and explicit paths instead.

### Manual workflow in the test instance

1. Start the game in the private display. Let PRESS START select a controller there. Use **F7 → MISSIONS**, select **DIFFICULTY** and the mission name. Starting or restarting discards current mission progress. Leave the real profile untouched. For a minimal scene pick **9 Checkerboard**. It shares resource level 0 with Veblensk but uses a stripped layout. It cannot establish campaign exposure, complete prop coverage or campaign streaming behavior.
2. Wait for an actual player and an active world. Open **PLAYER**. Note POSITION and HEALTH before changing them. Set **INVULNERABLE**. The director maintains the title's immunity flag on frame updates. It does not restore health already lost. **HEAL** restores the highest health observed for this living player. The HEALTH control permits a fraction of that high-water mark. The displayed maximum can change with a new player. An already ended run requires a restart.
3. Use **ENDLESS AMMO** only for the cases that need it. It maintains the highest observed count for the current primary mode. The director re-learns on change. Disable it for natural depletion and reload comparisons. **AI IGNORES ME** leaves the world running and changes attention. **FREEZE ALL** changes the actor workload. Use it for a paired static control, then unfreeze before measuring moving shadows, reflections, history, AI or frame times. None of these switches stops a script, a fall, a streaming event or an objective transition.
4. Under **PLAYER → POSITION**, mark the starting pose. Recall works only for the same level and unit while that area remains valid. A mark holds feet and heading. It does not restore camera pitch, elapsed time, solver state, destroyed objects or the random sequence. A fresh load is needed for an independent before/after breakage test.
5. Use **FREE CAMERA** to scout. Mouse turns, W/A/S/D move, Space and Ctrl raise and lower, Shift increases speed fourfold. CAMERA SPEED offers 2, 4, 8, 16, 32 or 64 m/s. Flying diverts controls and hides the first-person draw. F7 refocuses the workspace. **MOVE TO CAMERA** places feet 1.7 m below the camera and lands facing its heading. Pick solid ground with clearance. Return to the normal camera for hand materials, first-person depth, actor motion, final lighting and natural streaming.
6. In **SCENE → MAP UNIT**, distinguish CURRENT from RESIDENT. **LOAD SPARE** prepares a slot. **TELEPORT TO SPAWN** and **RESTART AT UNIT** have different effects. Use restart to reproduce a unit's initial state. Walk the real route to reproduce a transition. Check the current number again after the load. Red UNSAFE entries require a repeat confirmation in the UI and can disrupt scripts. The API can dispatch those actions directly.
7. **F4** alternates editing and WATCH while the tools stay open. **F7** returns to play with pinned items still visible. Unpin them before pixel comparisons. **F8** opens the log console and **F9** controls log toasts. **F2** changes and saves the FPS counter. Check for other overlays and turn the test counter back to its earlier value after a clean take. F7 alone does not pause the title.


### Protected test from the local client

The [portable headless recipe](#if-the-local-helpers-are-missing) uses this route and checks immunity after travel. Leave `INSPECT_INSTRUCTIONS` unset for this test. For an executable check save that recipe as `$LAB/capture.sh` and the next block as `$LAB/protect.sh` in a new private directory outside the repository. Set `LAB` and `TEST_SEED` to absolute paths. The optional `CONTROL_SCRIPT` hook runs in the private session from the bRunner root after Tivliz U5 has settled, with the same token and port. It has a 60 s timeout. In a different dedicated session the commands also work individually once the desired unit is active.

```bash
set -euo pipefail
: "${BRUNNER_DEBUG_TOKEN:?Must inherit the disposable game token}"
: "${PORT:?Must inherit the disposable listener port}"
: "${TAKE:?Set a private output directory}"
runner_test_client() {
    python3 -B tools/debug-client.py --port "$PORT" "$@"
}
runner_test_client status >"$TAKE/access.json"
runner_test_client mission >"$TAKE/before.json"
runner_test_client enemies >"$TAKE/actors-before.json"
runner_test_client scene >"$TAKE/slots.json"
python3 -B - "$TAKE" <<'PY'
import json, pathlib, sys
p = pathlib.Path(sys.argv[1])
status, state, scene = (json.loads((p / n).read_bytes())
                        for n in ("access.json", "before.json", "slots.json"))
if not (status.get("write") and not status.get("debugger")
        and state.get("mission") and state.get("ready") and state.get("level") == 4
        and state.get("player", {}).get("health", 0) > 0 and scene.get("unit") == 5
        and any(s["active"] and s["settled"] and s["resident"] == 5 for s in scene["slots"])):
    raise SystemExit("Wrong access mode, mission, unit or player state")
PY
runner_test_client player action=invulnerable enabled=true
runner_test_client player action=heal
runner_test_client player action=endless enabled=true
runner_test_client enemy action=ignore enabled=true
runner_test_client player action=mark
# Allow subsequent title frames to apply the flags. Inspect the actual response.
sleep .3
runner_test_client mission >"$TAKE/protected.json"
runner_test_client enemies >"$TAKE/actors-protected.json"
python3 -B - "$TAKE" <<'PY'
import json, pathlib, sys
p = pathlib.Path(sys.argv[1])
m = json.loads((p / "protected.json").read_bytes())
e = json.loads((p / "actors-protected.json").read_bytes())
print(m["player"], m["camera"], e["ignore_player"], e["frozen"])
if not (m["player"]["invulnerable"] and m["player"]["endless"]
        and m["player"]["health"] > 0 and e["ignore_player"]):
    raise SystemExit("Protection or AI state changed before the test")
PY
# The ordinary lighting capture needs immunity and AI ignore, with natural ammo.
runner_test_client player action=endless enabled=false
```

Run the combination from the bRunner root as a background job. The outer script owns the private processes and has the cleanup trap. Create a fresh log name every time. Use the preflight and process checks described above.

```bash
: "${LAB:?Set the absolute path to the private scripts}"
: "${TEST_SEED:?Set the absolute path to the disposable seed}"
export TEST_SEED
unset INSPECT_INSTRUCTIONS
control_log=$(mktemp "$LAB/control.XXXXXXXX")
CONTROL_SCRIPT="$LAB/protect.sh" bash "$LAB/capture.sh" >"$control_log" 2>&1 &
capture_pid=$!
printf 'Wrapper PID %s, log %s\n' "$capture_pid" "$control_log"
wait "$capture_pid"
```

Read `game.log` and `display.log` under the printed take directory, then inspect `protected.json`, `actors-protected.json`, `slots.json` and `state.json`. A clean exit alone does not prove protection. `mission.player.invulnerable` and `endless` are the director's requested states. On each title frame the director applies them to the current actor. For a behavioral check, compare health over several running frames in the original problem scene under equivalent conditions. Record whether AI ignore or freezing also prevented any change. A static scene with no health change proves very little on its own.

**Two different readiness checks.** At PRESS START, poll the plural `missions` for a row with the desired `level` and `ready=true`. Its readiness calls `MissionTools::CheckMission`. The singular `mission.ready` calls `LevelRegistry::Ready()` and requires an in-mission world, matched definition, active settled stage and valid resident unit. It cannot be the condition for starting a mission at the front end. The old local harness has a bounded retry around that field. Do not copy it into an unbounded wait. After travel read `mission`, `scene` and `enemies` again. Reapply the intended state explicitly and check it. The stock test helper sets ignore and immunity for each unit. It does not automatically supply every other developer toggle.

### Switches for controlled comparisons

Use the `runner_test_client` function above **inside the same controller**. These are independent examples to choose from. The order of a real test must leave time to capture and check each state. Never send camera operations to a desktop session by guessing its port.

| Experiment | Client arguments | Observe or undo |
| --- | --- | --- |
| Observe current state | `mission`, `scene`, `enemies`, `settings` separately | Check `level` vs `resource_level`, actual player and camera, active slot, `ignore_player`, `frozen` and per-actor slots. |
| Compare a health-dependent screen overlay | `player action=health fraction=0.75` on a live, initialized player | Read `mission`. Use `player action=heal` in this disposable run. A healing action cannot resurrect a dead character. |
| Save and return to a pose | `player action=mark` then `player action=recall` | Recheck camera forward and height. Re-mark after travel. |
| Repeat the bathroom lead | Once in Tivliz U3, `player action=move 'position=[-241.1,27.8,16.7]' heading=0` | Feet are from the report. Heading 0 is a starting guess. Align to the tiled doorway manually and store the measured pose. |
| Scout and land | `camera speed=8` then `camera flying=true`, move on private display, `player action=move_to_camera` | Alternatively `camera flying=false` returns to the player. Send speed and flying as separate calls. |
| Isolate moving casters | `enemy action=freeze_all enabled=true` | Wait for the still control. Set `enabled=false` and record moving casters again. Check `enemies`. |
| Keep one actor static | `enemy action=freeze slot=3 enabled=true` using a freshly listed occupied slot | Use the same slot with `enabled=false` while valid. A slot is reusable. Do not carry it to another unit. |
| Start minimal control | `start level=9` once selectable | `mission.level` should be 9, resource 0. Check the shot, geometry and solver before inferring anything about RT participation. |
| Compare stage load and restart | `experiment action=load unit=5` versus `experiment action=travel unit=5` in a suitable mission | First prepares a spare where possible. Travel restarts. Poll slots. Keep a separate continuous walk. |
| Capture solver state | `record enabled=true capture=true min_joints=12` then `physics capture=true` when available | `record enabled=false`. This is a 240-step physics recorder. Record video separately. |

For a longer-lived test instance, restore the **observed starting booleans**. With initial defaults, use the following at the end of the test, while the title is running. This block assumes all the changed defaults were initially false. For the short portable example the whole disposable process is terminated instead.

```bash
runner_test_client camera flying=false
runner_test_client enemy action=freeze_all enabled=false
runner_test_client enemy action=ignore enabled=false
runner_test_client player action=endless enabled=false
runner_test_client player action=invulnerable enabled=false
runner_test_client record enabled=false
runner_test_client mission
runner_test_client enemies
```

Also release individual freezes, return any changed settings, remove only your temporary scene objects and restore the measured camera. Reboot the private profile for a clean gameplay comparison if scripts or persistent changes ran. Never copy the altered save back into the normal profile.


### Instruction debugger when a frame-level check is insufficient

Use this when you need to establish, for example, whether a title function removed a placement, updated a level slot or skipped a render call. Start a **new** test process. The mode must be selected before translation begins. In the portable example, `INSPECT_INSTRUCTIONS=1` adds `--debugger --gpu-threads=2`. Leave out `protect.sh` in that run because it deliberately requires normal execution. A dedicated controller can run the following commands through the same hook. If title-screen inspection is the objective, move the call to the controller to just after listener startup, before the PRESS START sequence, and finish that dedicated run after it returns. Debugger startup and travel can need longer monitored timeouts. Never use a debugger-mode frame rate as the graphics baseline.

- **F6** requests a stop on all guest threads. **F7 → INSTRUCTION DEBUGGER** opens the live inspector when available. Select a thread, read EIP, code, register differences, flags, stack, SIMD and memory. **F11** steps into, **F10** steps over and **Shift+F11** steps out. **Space** hides or restores panels. **F5** resumes all. F7 or Escape leaves the inspector and resumes. **PACE** sets a guest instruction rate. A guest instruction can span many host instructions.
- The inspector is driven independently of the title thread. It can continue to display the last completed GPU image during a stop. That retained image is expected. A title-bound query can time out while the host endpoint still answers. Start by querying `status`, `threads` and `breakpoints`. The current `api` is 1. Inspect the guest ID, `state`, `sequence` and `binding`. Never substitute an OS TID, slot number or remembered ID for a current guest ID.
- A thread in a host binding or kernel wait can stay pending until it returns to an instrumented boundary. Resume a needed peer. The debugger does not remove Xbox wait or suspension state. The endpoint and on-screen inspector share the same stop. Use a single controller during a scripted experiment.

In the private controller, set `GUEST_ID` from the current `threads` result for a running title thread. A first discovery run can list IDs while you select a target. Reconfirm the ID on every run. The following snippet assumes a dedicated session with no preexisting stops or breakpoints and saves a before/after pair. It releases all stops on exit, even if a read fails.

```bash
set -euo pipefail
: "${TAKE:?Expected session output path}"
: "${PORT:?Expected session port}"
runner_step_client() {
    python3 -B tools/debug-client.py --port "$PORT" "$@"
}
runner_step_client status
runner_step_client threads
runner_step_client breakpoints
: "${GUEST_ID:?Choose a running title guest ID from this instance}"
[[ "$GUEST_ID" =~ ^[1-9][0-9]*$ ]]
trap 'runner_step_client resume || true' EXIT
runner_step_client --wait pause thread="$GUEST_ID" >"$TAKE/stopped.json"
runner_step_client snapshot thread="$GUEST_ID"
runner_step_client --wait step thread="$GUEST_ID" kind=into >"$TAKE/stepped.json"
runner_step_client threads
runner_step_client resume
trap - EXIT
```

Check a new stop sequence, reason and register state. A branch can return to the same EIP. If `--wait` reaches its three-second limit, inspect `threads` before deciding what happened. Do not repeat a step blindly. `resume` without a thread also dismisses the inspector. To isolate a code boundary, use `functions`, `function` and `code` to find a confirmed guest instruction in the correct title build. Use `breakpoint address="$GUEST_ADDRESS" thread="$GUEST_ID" enabled=true`, resume, inspect the new stop, then remove it with **the same address and thread** and `enabled=false`. Omit the thread in both operations for a global point. Remove only your own breakpoints. Keep screenshots, register dumps and guest memory local.

**Regression checks for the debugger itself.** On a dedicated, idle title screen with no other client, use `python3 -B tests/DebugHTTP.py --port "$PORT"` with a read-only listener. This covers access checks, request validation, catalogs and denial of writes. For the separate instrumented writable instance, supply `--exercise-thread "$GUEST_ID"` at the title screen. The test parks guest threads, checks a blocked title request, exercises a scoped breakpoint and a step, and resumes. Keep the host watchdog alive. A 401 usually calls for checking the session token, a 403 for the explicit write grant, and a connection refusal for the listener startup log, private port or token format. Never log the bearer value. Remove it from the parent environment when the run ends.


## Debug views and motion

The debug enum lives in `include/graphics/rt/Options.hpp` and the user-facing order in `src/Settings.cpp` of bGraphics. The d-number is the value used in private media filenames. Verify the effect supplying the diagnostic is enabled. Several views run a different subset of passes. Zero in a disabled channel is inconclusive.

| Index | Selected label | Inspect | Common misread |
| ---: | --- | --- | --- |
| 0 | OFF | Final composite with RT state recorded separately | OFF here disables the visualization. RT can be on. |
| 1 | GEOMETRY | Closest traced geometry and source tint, gaps in geometry, stale transforms | A correctly colored visible caster says little about its lifetime after a turn. |
| 2 | ALIGNMENT | Raster depth against primary ray hit | Foreground projection, glass and alpha coverage can legitimately differ. Inspect the underlying draw. |
| 3 | OCCLUSION | AO result under current filtering and cache options | Darkening can also originate in diffuse textures or direct shadows. |
| 4 | REFLECTIONS | Reflected contribution on eligible receivers | Black can be low material weight, a miss, a missing receiver or zero returned radiance. |
| 5 | AO TRAVERSAL | Instrumented AO queries and shader-visible traversal continuations | Does not measure GPU time or total acceleration-structure work. |
| 6 | AO ALPHA TESTS | AO non-opaque candidates, vegetation and thin patterns | Several candidates can be encountered by one ray. |
| 7 | AO CACHE HIT | Reused ambient visibility contribution | A high reuse ratio can coexist with wrong history. |
| 8 | AO REJECTION | Reprojection decisions with the appropriate AO filter enabled | Invalid after a reset until prior data exists. |
| 9 | AO RAYS | Query starts per signal texel in the instrumented AO path | Omits direct, bounce, volumetric and specular work. |
| 10 | RAW SHADOWS | Directional visibility at the lighting grid | Coarse samples here are expected. Compare reconstructed receiver edges. |
| 11 | SHADOWS | Resolved directional shadow including the penumbra path | Local lamp contribution lives in d12. |
| 12 | LOCAL LIGHTS | Local irradiance and occlusion, useful for lamps, moving fire and transients | Visible glow, bloom and a painted shaft do not establish local irradiance. |
| 13 | INDIRECT LIGHT | Diffuse bounce, convergence, temporal response | GI can remain darker than the original baked look while direct lighting is correct. |
| 14 | SCATTERING | In-scattered air radiance, noise, clipping and beam continuity | This is neither the original overlay nor a direct floor-light control. |
| 15 | SUNLIGHT | Directional source after visibility and incidence, including moon profiles | A dark back-facing plane is expected. Check a known exposed face. |

### Controlled comparisons

Use **the same camera and time window**, including a repeated trajectory. Keep field of view, aspect ratio, output size, scene render scale, quality, original-light flags, ambient profile, level state and other mods in the record. Record both a clean view and, separately, one with provenance if needed. Give each take its own prefix.

1. Capture the original game with RT disabled, original lightmaps and shafts enabled and the same grading. Then turn on RT with original lighting and reflections disabled, a fresh profile and frame generation off. Check the d0 label and the actual RT flag on both. Save both before changing individual effects.
2. Cover native 100% with upscaling off, then FSR 3 Quality with identical camera and output. Run an additional Native AA comparison if useful. FSR temporal integration can hide an artifact. A symptom stronger at native resolution is good reason to isolate the RT channel. Do not dismiss it as an upscaler defect.
3. Check d1 and d2 first. Then correlate d10 with d11, d3 with d7–9, d12 with d13, d14 with d15 and d4 with d0. If a bright patch appears only in the final image, check legacy draws, material response, bloom and grading. Validate that the chosen debug view did not re-enable the original overlays. A previous diagnostic bug did exactly that.
4. Compare LEVEL, FULL and CACHED with the existing settings. Keep AO and GI filtering documented. Change one relevant setting per comparison, for example jitter-aware reuse on/off with the same FSR mode. Include the first frame after invalidation, the settled frame, pan, forward movement, stop, reverse, a disocclusion and the next settled frame. A debug switch itself can invalidate history.
5. Record at least one real walk in addition to a camera spin. The default helper moves forward and back while turning, then reverses a horizontal sweep. Treneska U2 P6 has a special lateral traversal by the truck. Its X range should cover roughly −201 to −196. Check `.track` for actual displacement. Movement against a wall can satisfy an input log while leaving the camera stationary.
6. Repeat a troublesome scene on fresh launch, after an in-game restart, after a natural unit transition, after returning to the menu and entering another mission, then after a manual RT off/on cycle. If the last step restores the light, capture which source, instance, cache or history changed. A manual reset is a diagnostic, not the intended solution.

### Review video as video

Inspect the entire pass at speed, then step through transitions and matched views. Check that a recorded file has multiple valid frames and that motion is genuine. A tiled summary can help locate a bad interval. Return to native-size consecutive frames to judge flicker, aliasing and temporal smearing. Keep the source PNGs for texture and shadow detail. Lossy video and 320×180 measurements cannot establish pixel-level edge quality.

```bash
# From bGraphics, using an archived reference filename
base=out/grass/tivTube19u5d14p2
ffprobe -v error -select_streams v:0 -count_frames \
    -show_entries stream=codec_name,width,height,avg_frame_rate,nb_read_frames,duration "$base.mp4"
ffmpeg -v error -xerror -i "$base.mp4" -map 0:v:0 -f null -
python3 - "$base.track" <<'PY'
import json, math, sys
track = json.load(open(sys.argv[1]))
points = [sample["position"] for sample in track]
print("samples", len(points), "max displacement", max(math.dist(points[0], p) for p in points))
print("heading range", min(c["heading"] for c in track), max(c["heading"] for c in track))
PY
review=$(mktemp -d)
ffmpeg -v error -i "$base.mp4" -vf 'fps=3,scale=480:-2,tile=4x3' -frames:v 1 "$review/overview.png"
ffmpeg -v error -i "$base.mp4" -ss 1 -frames:v 8 "$review/frame-%02d.png"
```

The MP4 is encoded from a raw stream with a declared frame rate. The helper defaults to 30 and uses the lower positive cap in these profiles. The camera track is periodically sampled. Its entries do not map one-to-one to encoded frames. Neither stream is a calibrated GPU frametime trace. For stationary noise use a flat unobstructed patch. For moving comparisons choose a region that stays clear of silhouettes, or register matching world points and exclude disocclusions. A chimney passing through the crop is real structure. A diagonal lattice in open sky that swims with the camera is a separate failure.

## Off-camera tests

A recording can show a stable occluder while both it and its light are still in the frame. That only establishes the easy case. Use a recognizable world-space receiver and record its position, source identity, caster identity, distance and streaming slots. Move one condition at a time. Keep the receiving surface visible while the relevant object exits the frustum. The camera may change the specular angle and path length, so compare corresponding world points and the appropriate physical quantity.

| Case | Camera action and controls | Expected evidence | Investigate if it fails |
| --- | --- | --- | --- |
| Static opaque shadow | Pick a wall with a shadow from an upper beam or a pole. Rotate down and sideways until the blocker leaves frame. Keep the shadow in view. Turn back. | d10 and d11 preserve world attachment. A filtered edge can change partial pixel coverage. The entire shadow must not vanish. | Resident unit meshes, wrong LOD, BVH instance mask, missing adjacent unit, ownership on transition, stale cached visibility. |
| Off-camera lamp | Frame a lit floor under a lamp, tilt down until the fixture is over the camera, then strafe and return. Repeat with another light behind the player. | d12 retains the footprint. d14 changes with the actual camera segment through the medium. | Is the source a resolved fixture, a transient when drawn, a particle proxy or a title slot? Check presence bits, range, cone and duplicate merging. |
| Rigid prop | Find a stationary car, box or pillar casting onto a wall. Put it behind the near edge of the view while keeping the wall. Move a live prop and repeat. | Static shadows persist. Movement clears the old shadow and places the new one. | Resident prop pool and transform updates, model BLAS and TLAS placement, active part masks, draw-captured fallback and invalidation bounds. |
| Moving actor | Let a character cross between a light and the wall, leave frame and return. Keep the actor moving while looking only at the wall. | Compare d12, d11, d3 and d0. Shadow follows the actual pose without an afterimage. | Current-pose draw capture may stop when the title culls the actor. FULL uses the available geometry too. Missing input will affect both modes. |
| Reflected object | Keep a pane or reflective surface visible. Frame an object in the reflection only, then move the object. Repeat with the receiver itself moving. | d4 retains the offscreen hit, updates the moving subject and respects the surface roughness and Fresnel response. | Separate receiver classification from reflected-scene membership, ray termination, hit material lookup, dynamic instance data and cache validity. |
| Thin cutouts | Align wires or a fence with a bright receiver. Step sideways slowly, then pan one pixel at a time at increasing distance. Repeat with foliage moving independently. | Raw and filtered shadow views preserve gaps. d3 avoids isolated black dots. The finish softens edges slightly and retains solid interiors. | Coverage mip, alpha test and fade, normal recovery, wrong depth surface, caster undersampling or a stale reprojection. |
| Destruction | In a disposable save observe a confirmed destructible lamp or breakable pane before and after the game changes its state. Pan away, return, travel, restart. | Emission or reflection stops only for the removed part. An intact neighbor continues. A fresh mission restores authored state. | Wrong ID, bit interpretation, treating a missing draw as destruction, dim-but-intact art, invalidation of old radiance or duplicate sources. |
| Fire and foreground | Cross the lit volume both ways while looking at it. Repeat with a moving character crossing it, then hide the flame behind the camera while retaining the wall. | d12 and d14 respond continuously to new occlusion. No hard wedge that follows the camera, abrupt sphere boundary, frozen plume or lit silhouette over foreground. | Source shape, source lifetime, camera path clipping, local visibility sample, depth discontinuity, current versus old air and foreground resolve. |
| Unit boundary | Walk forward across the real streaming line, look back at the prior unit, then reverse. Compare with a direct restart at each side. | No bright legacy flash, one-frame blackout, doubled fixture, preexisting shadow lost on a camera turn or stale actor. | Slot identity and revision, async build completion, frame-in-flight ownership, neighbor deduplication, history tags, effective settings and fallback while the GPU resources arrive. |

For a useful fault report save the last good, first bad and first recovered frames, camera state, the uncut movement clip, effective profile and loaded versions. Include FULL and CACHED comparisons at the same pose. If FULL has the same defect, check source and geometry inclusion before changing history lengths. If d10 is stable and d11 fails, investigate reconstruction. If d12 is stable and only d14 fails, inspect air visibility and filtering. If d4 is correct but d0 has a second image, inspect the original reflection pass and blend order. If d0 is the only bad path, also test final grading and scene-to-UI composition.

## Evidence and performance

### What was checked again for this handoff

The following checks only read stored evidence. No new mission was launched.

- The archived native and FSR 3 datasets each passed **53/53** with `tools/lighting/check.py`. This is **48 matched camera scenes** (18 Veblensk, 30 Treneska) plus **five Treneska fixture inventories** per variant. The six covered units are the only ones with committed campaign scene manifests here.
- The private `out/grass/lighting-review.html` uses `review.json` and the original PNGs and movies beside it. The index covers 96 camera/variant combinations. All **69** indexed MP4s decoded without FFmpeg errors. Their container metadata totals **4,909 frames** at 1920×1080. Each had a nonempty camera track showing movement, with the smallest maximum displacement from the first track point about **1.00 m**. This verifies readable moving evidence. It cannot certify every pixel or the absence of a short local artifact.
- The indexed files have mixed time bases. Sixty-two are labeled 15 fps and seven 30 fps. The archived `tivTube19u5d14p2.mp4` outside that index is a separate 65-frame 15 fps example, about 4.33 seconds, with 18 camera samples and 2.75 m maximum displacement.
- A direct directory comparison matched installed bGraphics 0.26.19 and the private `nat19h` package. The Linux bGraphics library hash also matched `fsr19h`. The bundled bFoundry Linux library in both matched the release at SHA-256 `50220a4298dce351f8d7bb7ddf5b50152a4ece20e8bedea9042e3b0278465d92`. Profile data lives outside those packages.

```bash
# From bGraphics
python3 -B tools/lighting/check.py out/grass/natFinal19
python3 -B tools/lighting/check.py out/grass/fsrFinal19
python3 -B tools/lighting/check.py out/grass/natFinal19 --level 1 --unit 2
```

| Archive entry | Original prefix | RT prefix | Directory consumed by the checker |
| --- | --- | --- | --- |
| Veblensk native | `vebStock17u#` | `vNat19hu#` | `natFinal19` |
| Veblensk FSR 3 | `vebStockFsr17u#` | `vFsr19hu#` | `fsrFinal19` |
| Treneska native | `trenStocku#` | `trNat19hu#` | `natFinal19` |
| Treneska FSR 3 | `trenRefu#` | `trenFsr19u#` | `fsrFinal19` |

Replace `#` with the decimal unit number and append `d<mode>p<index>`. The separately recorded `trFsr19h` material should be checked by filename when comparing later revisions. The HTML inventory uses the exact prefixes above. Original captures include earlier RT-off builds. For a new comparison use matched current RT-off and RT-on packages to rule out unrelated rendering changes.

### How to add a repeatable camera

1. In bGraphics inspect `tools/lighting/scenes/level_00_unit_01.json` and `level_01_unit_02.json`. Each case has a unique name and `view = [playerX, playerY, playerZ, yaw, tilt]`. Reproduce under both paths. Choose regions in percentages `[left,top,right,bottom]`. Avoid HUD, foreground and irrelevant animated objects. Add a primary original and RT check, then diagnostics that isolate the defect. Preserve the original measurement before tuning a fix.
2. Create a separate evidence directory `<root>/level_LL_unit_UU/<name>/`. Each channel has `<channel>.json` containing actual `level`, `scene`, `camera`, `mode` and boolean `rt`, plus `<channel>.ppm` as binary P6 8-bit RGB, 16:9. Use the exact keys `original`, `rt`, `geometry`, `occlusion`, `reflections`, `raw`, `shadows`, `local`, `indirect`, `air` and `sun` from the checker. Other debug views remain useful for manual inspection. Save full-resolution originals elsewhere.
3. The local converter `out/grass/capture.py` takes positional `level unit RTprefix originalPrefix destinationName` under `out/grass`. Its prefixes include the unit and stop before the d-number. The special original prefix `orig` uses `refs`. It reads the manifest order, including the p-index, and can reuse a newer existing file by modification time. Always choose an empty destination and validate the source JSON before transfer. Historical metadata fallbacks in the helper do not establish the original RT state independently.
4. Use a 320×180 area average for standard stills. Keep d10 and d11 at the same native dimensions for grating comparisons, at least 1280 wide. Append consecutive P6 frames into `<channel>.motion.ppm` at 12 Hz. Use 128×72 for the ordinary motion check and 320×180 for a channel with a stability probe. Require at least 21 frames. Keep genuine motion and a clean patch in view.
5. If a manifest declares `fixtures`, put the **resolved** version-1 profile in `<root>/level_LL_unit_UU/lights.json`. In a disposable profile use the live editor to save the active resolved list, or inspect an existing instrumented probe. Check that it reflects the requested slot and geometry before copying it. `"lights": null` is an inference instruction, not a resolved list. The helper checks unit, version, normalized direction, positive light, nonzero IDs and parts, and counts disks, spheres, pairs, cones and points. Linked and masked counts overlap the shape counts. An empty expected dictionary is meaningful.
6. Check both folders with the same committed checker. A selection with no registered cases exits unsuccessfully. Add a failing or narrowly targeted pre-fix comparison, an independent positive control, motion and an adjacent unit before declaring the issue closed. Use the original game as an exposure and mood reference. A simple pixel match to a baked texture is insufficient to validate dynamic lighting.

### How the thresholds work

Luma is `(54R + 183G + 19B) >> 8` in displayed 8-bit units. Contrast is p95 minus p05. Clipping counts values ≥250. A ratio uses the same original region and refuses an essentially black reference. `blue-red` checks tint. The grating tests find alternating runs in the raw shadow view, then measure resolved peak-to-trough separation and partial coverage at their shared edges. A missing grid, a binary edge and a low-contrast smear are different failures.

For the 320×180 air measurements, the residual at a pixel is its luma minus the average of the four axial neighbors **two pixels away**. `grain` is mean absolute residual, `grain-p99` catches a localized step. `stability` measures mean spatial residual and mean absolute change of residual between successive frames. These values depend on the patch, sampling, resolution and movie encoding. They are not percentages or absolute renderer noise. Keep a positive brightness check so deleting the atmosphere cannot win.

The movement check requires sustained change, guards against dropping below one tenth of median exposure, applies any case-specific minimum, and bounds the middle frame's deviation from the average of its two neighbors. The limit is the larger of 5 luma units and 20% of the median. A defect smaller than the region can still be obvious to a viewer. Inspect the actual sequence.

| Stored measurement re-read from the final folders | Native | FSR 3 Quality | Interpretation |
| --- | ---: | ---: | --- |
| Treneska U1 forest d14 still grain | 0.3304 | 0.3581 | Region [20,34,47,56], upper bound 0.53 |
| Same patch in motion, spatial | 0.4041 | 0.3921 | 52 frames per variant, bound 0.50 |
| Same patch in motion, temporal | 0.5681 | 0.5455 | Bound 0.74 |
| Treneska U2 truck d14 minimum during crossing | 6.10 | 6.35 | Region [41,10,58,32], minimum 4.5, 39 and 67 converted frames respectively |
| Veblensk U1 tubes P10 d0 p95 | 229 | 225 | Highlight response in the authored probe |
| Same P10 clipped pixels | 0% | 0% | In the measured crop only |

Earlier exploratory noise figures around 0.16–0.18 were discussed for individual patches. They are not the current whole-scene or temporal result. Compare the exact same metric on the exact same crop before claiming a change.

### Tivliz timing reference

The private `out/grass/bench19a/Renderer.cpp` wrote one pair of 64-bit values at entry to `Renderer::Record`, steady-clock nanoseconds and frame ID. `bench19a/records.bin` contains 7,528 records. `bench19aRun.out` records monotonic CLOCK markers. The Linux native test used Ultra, 1920×1080, no FG, no vsync, cap zero and FPS overlay off. It sampled two still/pan cycles at each view. No movie was recorded during this run. These are **time intervals between renderer entries**, which can include CPU scheduling, game work, GPU waits and host pacing. They are not GPU durations for the tube shader.

| U5 view | Still median / p95 ms | Pan median / p95 ms |
| --- | ---: | ---: |
| P0 | 7.40 / 7.85 | 11.67 / 13.21 |
| P2 | 5.72 / 6.69 | 7.99 / 8.73 |
| P4 | 6.93 / 7.97 | 10.04 / 11.72 |
| P7 | 8.23 / 9.42 | 15.12 / 16.43 |

The 20a comparison directory was prepared, but there is no matching timing sample. **No measured 19 versus 20a performance claim is supported.** The fourfold budget violation follows directly from the shader. A new comparison should start with a corrected fixed-budget candidate once work resumes. Avoid per-frame file writes in shipping code.

Recompute the reference from bGraphics with the analysis environment's NumPy. The cuts omit 90 ms at the start and 35 ms at the end of each interval and combine the two repetitions. Check the monotonic clock domain and inspect frame IDs if reusing this analysis on another run.

```python
from pathlib import Path
import numpy as np

work = Path("out/grass")
records = np.fromfile(work / "bench19a/records.bin", dtype=np.uint64).reshape(-1, 2)
t = records[:, 0]
dt = np.diff(t) * 1e-6
markers = [line.split()[1:] for line in (work / "bench19aRun.out").read_text().splitlines()
           if line.startswith("CLOCK ")]
assert len(markers) == 24 and len(records) == 7528
for start in range(0, len(markers), 6):
    section = markers[start:start+6]
    assert [m[1] for m in section] == ["still","pan","over"] * 2
    for mode in (0, 1):
        windows = []
        for k in (mode, mode+3):
            valid = ((t[1:] > int(section[k][2]) + 90_000_000) &
                     (t[1:] < int(section[k+1][2]) - 35_000_000))
            windows.append(dt[valid])
        print(section[0][0], section[mode][1], np.percentile(np.concatenate(windows), [50,95]).round(2))
```

### Historical performance evidence and what to measure next

Read [Visibility.md at the reference revision](https://github.com/raonygamer/bGraphics/blob/21a0749db91d58f62af47e6cb9122ef51cd85166/docs/Visibility.md) for the original test conditions. These RX 7600 measurements span different builds. Preserve the denominator, the scene resolution and whether the measurement includes only RT, all drawing, presentation, or the CPU between frames.

| Historical comparison | Result and interpretation |
| --- | --- |
| Early Treneska spawn, 1440×1080 scene in 1920×1080, Ultra, 90 fps cap | AO query time 0.655 → 0.400 ms, entire AO pass 3.439 → 3.208 ms, FULL → CACHED before live foliage. The rest of the pass mattered. |
| Early Spetriniv close actor | 0.998 → 0.940 ms for queries, 3.848 → 3.797 ms for the whole pass. Short-range live geometry limits reuse. |
| Reuse of settled filtered visibility | Treneska LEVEL 2.69 → 1.18 ms, CACHED 3.37 → 1.21 ms in the documented held-angle test. New pixels and moving geometry cost more. |
| Forest misclassification, 0.23.14 → 0.23.15 | At 135° and +13.2° pitch, 100 live lights became 3 and RT median 5.54 → 4.43 ms. At 315° and −3.4°, 7.01 → 7.11 ms. No uniform speedup. |
| Recorded moving-camera RT medians / p95 across the earlier reflection optimization series | Treneska forest 23.40/24.70 → 13.88/14.93 ms, tunnel 12.92/13.70 → 7.93/8.62, hillside 9.83/11.52 → 6.38/7.40. Foundry sewer 6.88/7.14 → 6.72/7.05 used a different, later baseline with reflective surfaces. |
| Independent builds on the spare compute queue | Treneska camera sweep 13.95/15.27 → 13.74/15.06 ms from earliest work through end of drawing, 0.24 ms median overlap. 171/172 frames overlapped. GPU contention limits the net gain. |
| Optional ray sharing and reservoir sampling | Sharing added enough shader work to lose on this GPU. ReSTIR DI also cost more on the two documented moving views, 7.60 → 7.81 and 6.64 → 6.89 ms. Both remain opt-in. |

For timing, pair runs on the same camera path, bracket each change with the original, warm pipelines, separate cold and warm caches, report median, p95, p99 and outliers alongside refresh rate, temperatures and power state where known. Keep the recorder, debug heatmaps, validation and instruction debugger out of timed runs. Use actual GPU timestamps for pass attribution. A presentation overlay or frame generation count cannot tell how much work the RT pass did. `--uncapped` is a special host throughput option which can change game speed. Prefer the test profile's normal timing and explicit display cap for motion and lighting comparisons.

## Rendering path

Paths in this section are in [bGraphics at 0.26.19](https://github.com/raonygamer/bGraphics/tree/21a0749db91d58f62af47e6cb9122ef51cd85166). Use the [host renderer interfaces](include/runner/render) to understand what the mod may request. The mod replaces selected parts of a real-time raster pipeline. It uses Vulkan inline ray queries for visibility and intersections. Several effects reconstruct signals at lower spatial or temporal rates. This is a hybrid renderer with authored materials, measured and inferred light sources and one diffuse bounce. There is no basis for claiming a complete spectral or multi-bounce path tracer.

### What happens in a frame

1. `src/Mod.cpp` owns the graphics settings and texture provider for the mod lifetime. It hooks verified title sites where required and releases the sampling policy on shutdown. `src/Settings.cpp` translates menu choices into effective options. Inspect the effective state and the corresponding frame marker when a persisted choice appears to be ignored.
2. `src/scene/Effects.cpp` is the bridge. `Configure` and `UpdateCapture` determine needed capture paths. `CaptureLevel` asks `Level::Capture` for only the needed world data. `Capture` attaches the camera, settings and geometry snapshot ticket to the relevant draw boundary. `GeometryQueue::Push/Take` passes an owned snapshot between producer and consumer. It checks the ticket before moving the shared pointer out. Avoid using a pointer to mutable guest arrays after the title advances.
3. `src/scene/Camera.cpp` handles transforms and jitter. `src/scene/Materials.cpp` and `src/raster/Surfaces.cpp` distinguish world, cutout, pane and foreground draws. `src/scene/Poses.cpp` captures current transforms, skinning palettes, animation parameters, opacity and available diffuse material for appropriate draws. Late grass and effects mean the draw boundary matters. Check the pass at which depth actually includes a material.
4. `src/scene/Level.cpp` owns two streamed unit slots. `Mesh.cpp` extracts static surfaces, cutouts and fixture evidence. `PropTable.cpp` and `PropSet.cpp` track resident rigid parts. An active-unit change can change the selected environment even when neither BLAS changes. Mesh revision, placement/pose revision, current unit, source revision and lens settings have separate meanings.
5. `Effects::MarkedPass` consumes the ticket. `src/rt/Renderer.cpp` acquires the corresponding frame slot, level world and live geometry. `Acceleration.cpp` owns geometry structures, `LiveScene.cpp` updates changed live streams and instances, `ModelLibrary.cpp` handles reusable rigid geometry, `OpacityAtlas.cpp` handles cutouts, `Submission.cpp` retains resources required by the submitted frame.
6. `src/rt/Lighting.cpp` prepares the surface and air fields, temporal state, optional probes and direct reservoirs, reflections and foreground paths. `assets/shaders/rt/Lighting.hlsl` and `Hit.hlsli` perform lighting and visibility work. `Occlusion.hlsl`, `Temporal.hlsl`, `Variance.hlsl`, `Wavelet.hlsl` and `Refine.hlsl` handle ambient visibility. `FilterGI.hlsl`, `Penumbra.hlsl`, `FilterAir.hlsl`, `Specular.hlsl` and `Rough.hlsl` have distinct responsibilities. Check the compiled variants in `cmake/Effects.cmake` before assuming a source edit affected every dispatch.
7. `Relight.hlsl` and `Composite.hlsl` apply reconstructed terms on the proper receivers. `Foreground.hlsl` handles eligible unlit foreground separately. `Effects::BeforeInterface`, `ResolveScene`, `PassEnd` and `Present` coordinate scene effects, lens processing, temporal reconstruction and presentation. Keep HUD and menus separate from the world. Verify the pass order for MSAA, debug and fallback paths individually.

HLSL here is shader source. The build invokes DXC with `-spirv -fspv-target-env=vulkan1.1spirv1.4` for the RT shaders and shader model 6.5 entry points. The device executes SPIR-V on Vulkan. No Direct3D, DXVK or Windows compatibility layer is required by that choice of language. The RT capability check covers Vulkan 1.1 or later, compute, ray queries, acceleration structures, deferred host operations, buffer device address, descriptor indexing, shader float controls, SPIR-V 1.4 and extended storage image formats. See the required feature and extension checks on the selected device. GPU families in the menu such as GeForce RTX 20, Radeon RX 6000 and Adreno 740 are examples, not a guarantee about an OS, driver or mobile release.

### Why a built acceleration structure can still miss a caster

A BLAS describes triangle geometry. A TLAS indexes instances with transforms and masks. A ray can only hit an instance actually present in the structure used by the relevant dispatch. A light can also disappear before any query if its record never reaches the light search. The following distinctions are important when someone asks why a turn changes a shadow.

| Data | Source and persistence | Specific failure to look for |
| --- | --- | --- |
| Static world | Both streamed units, shared immutable structures for unchanged meshes | Missing neighboring unit, duplicated distant shell, wrong slot reused, stale asynchronous result |
| Static alpha-tested geometry | Resident masks and UVs, coverage evaluated at candidate hits | Solid rectangular cards, missing thin slats, opacity atlas seam, wrong mip |
| Rigid items | Verified resident parts with shared model BLAS and live transforms can remain after leaving frame | Unsupported material/stride or untracked part falls back to draw coverage. Verify inactive and destroyed parts disappear. |
| Dynamic skinned objects | Draw-driven posed triangles and current palettes, updated when geometry changes | Animation can be missing when the game stops submitting a culled model. A cached final image cannot reconstruct a new pose. |
| Near foliage | Visible draw data, strip count, offsets, clump fade, wind and current alpha threshold | Undrawn clumps cannot be assumed to persist. Stale grass or duplicate billboards produce black areas. |
| Breakable panes | Surviving pane geometry captured separately for reflective camera rays | Pane can be absent after its draw is culled or after a legitimate break. Distinguish both from a transparent part of the source texture. |
| First-person model and blended particles | Separate foreground receiver and live-emission paths | These are not general world shadow casters. A visible effect sprite should not automatically become a permanent world light. |

The reference `World::Instances` uses instance IDs 0 and 1 for the two opaque units, 2 for the live opaque stream, 3 and 4 for unit cutouts, 5 for live grass and 6 for glass. Ordinary world traversal uses mask 1. Static cutouts include bit 4 for the short raster-card normal query. Glass uses mask 2. Rigid placements add their own records. IDs, visibility mask bits, material records and game object IDs serve different purposes. Check both the build and shader-side lookup when changing any encoding.

`LiveScene::Build` returns early when the previous world, pose, actor revision, plant revision and pane vertices still match. A changed pose need not trigger a static unit upload. Animated position data can change while the topology and material layout stay the same. Changed live BLAS work can run on an available compute queue. The dependent TLAS waits for it. With no independent queue the work runs inline. The slot that owns buffers and scratch must have retired before host writes. Preserve prior worlds and descriptors through their last in-flight use. Check the empty case when the final live object, pane or unit disappears.

For the off-camera request, first establish whether a caster came from a resident pool, an immutable unit, or a draw captured only while visible. Check which TLAS was bound and which source list was searched. A full retrace cannot hit triangles absent from the input. Holding a last-seen pose forever creates stale shadows after movement, despawn or destruction. Fix ownership and invalidation at the source of each error. Never make all geometry rebuild on every camera turn.

### AO, shadows, jitter and cache lifetime

- **LEVEL (0)** keeps ambient visibility on the static level including cutouts. Lighting can still require live geometry. **FULL (1)** refreshes ray queries and is the control for a cache comparison. **CACHED (2)** reuses validated results and keeps moving contributors live. FULL does not disable all spatial or temporal filters or guarantee the title supplies a missing model.
- The visibility table has 4,194,304 single-word slots, 16 MiB, with quantized origin, normal and size fingerprints. Radius-limited cells reach 25 mm with a smaller scale for closer samples. Very close samples trace independently. Two six-bit counters track open and total rays, converging at 60. Hash collisions can evict entries. The value measures hemisphere openness within radius. Changing display brightness or the artistic AO multiplier need not change that quantity.
- Three 4 KiB proximity grids per slot cover nearby live geometry, solid/cutout changes and wind. Their 2 m cells wrap conservatively. Mark both old and new bounds. Visibility near actors traces the combined world and live scene, avoiding double counting. Keep contaminated answers out of the static cache. After convergence wind regions can refresh in phases. Preserve a complete rotation of swept wind bounds.
- Reuse of filtered visibility begins after sufficient history, historically 16 frames. Check depth, world normal, previous and current dynamic region, and accumulated subpixel drift. World-space GI probes are a separate optional table. Unchanged direct shadows can survive while indirect light converges. `LightField` validity also checks prior frame continuity, size, mode, sample count, camera depth mapping, source revision and sky identity.
- With jitter-aware caching and a temporal resolve, direct samples reproject to an unjittered lattice on the actual receiver plane. The resolve accounts for the current jitter. Depth rejection and bounce sampling still need the current surface. Retain real motion and disocclusion rejection. Disabling this option should leave FSR jitter itself intact. Compare an idle jitter cycle with a slow pan, stopping and reversing near a foreground edge.
- The AO filter uses temporal reprojection, variance estimates and edge-aware wavelet passes. GI uses separate history, spatial filtering and a moving-history cap. Reference test values were 32 AO frames, 32 GI frames and 12 GI frames in motion. SVGF is a master with separate AO and GI filters. A change in either filter can change another optional reuse path. The air pass has separate history.
- For shadow edges, distinguish raster receiver aliasing, actual alpha coverage, missed solid caster geometry, angular source extent, blocker distance and reconstruction. Positive distances carry blockers and negative encoded values can represent partial coverage. Verify the encoding consumed by the next stage. A receiver filter cannot recreate a thin caster absent from every sample. Preserve sharp contact and solid interiors. The user's preference is only subtle edge softening.
- A previous Treneska black wedge came from overlapping coarse class-15 terrain and detailed ground. The documented U3 exclusion removed 495 triangles while keeping the then-current 28 cutout batches and 82 fixtures. Alignment showed a nearer traced surface. This is a useful precedent for checking geometry before calling every dark speck AO noise.

## Materials and reflections

The complaint about glossy gloves, faceted lighting on the hand, bright reload poses, glass emitting light, glowing rock cards, dark vegetation and mirror-like brick identifies several different data paths. Avoid applying one global roughness, AO strength or exposure change to all of them. Look up the actual draw, material class, resource fingerprint, stage bindings, alpha meaning, vertex tint, coverage and foreground stencil.

### Material evidence in the source

| Disc material class | Roles in `src/assets/MaterialClasses.cpp` | Consequence |
| --- | --- | --- |
| 0, 2, 5, 12, 15 | Color at offset 4 | A color texture can already contain shadow or highlight detail. Verify the actual draw before treating it as lit, emissive or a cutout. |
| 1 | Lightmap at 4, color at 8 | The atlas has a separate role. Recovering neutral lighting on the color still depends on the original art. |
| 4 and 7 | Color and reflection mask at 4 plus shared `GunReflectMap` | Alpha modulates reflection strength. Grayscale alpha is not an authored roughness map. |
| 8 | Lightmap at 4, color and reflection mask at 8, environment at 12 | Combine texture alpha and vertex alpha. Treating the entire material as equally glossy caused conspicuous reflections on Vratska paving. |

- `src/assets/Catalog.cpp`, `MaterialUsage.cpp` and `MaterialClasses.cpp` index the mounted game. `src/Streaming.cpp::TextureSource::Flatten` averages only entries whose role is exclusively Lightmap into small constant replacements. `src/TextureSource.cpp::Resolve` checks the fingerprint and format, then applies the available replacement. A mod option that disables atlases cannot remove lighting painted directly into RGB or a vertex color.
- `assets/shaders/raster/Material.frag` handles the scenery and model variants. The present baked-light reduction is a limited correction on qualifying reflective model textures. The stored options, original-light switch and shader selected on that draw matter. A full unlit asset set has **not** been created. Preserve dark paint, weave, wear, labels, wood grain, metal boundaries and intentional variation.
- `src/scene/Materials.cpp` and `src/raster/Surfaces.cpp` decide receiver type. `assets/shaders/rt/Specular.hlsl` reads the receiver mask, normal, eye direction, material class and coverage. At this snapshot the response interpolates between .19 and .87 for glass, .075 and .46 for the rough class, and .24 and .78 otherwise, with the fifth-power view-angle term. Spread scales by .05, .15 or .11 and the configured roughness. These are class-based approximations. They do not establish a measured BRDF for a glove, cloth, brick or painted metal.
- Verify foreground capture on **every pose**. Compare d0, d4 and d12 while idle, moving, during the full reload animation, under a ceiling lamp and back outside. Inspect any change in material selection, original sphere map, stencil, pose history and lighting gain at the exact frame the brightness changes. The first-person model can receive light with its own projection. Keep it out of general world visibility. Motion reconstruction for it has a separate job from lighting.

### Reflection hits and their limitations

The reflected ray queries mask 1. Static unit hits can be stored as a compact distance and triangle ID. `diffuseAt` reconstructs UVs from the hit triangle and the actual ray, reducing slide from compressed distance, and samples a resident diffuse mip. The same lookup works outside the visible color buffer. Static maps are bounded, with average material color fallback. The source documents up to 255 maps of up to 4,096 texels per unit. Inspect `src/scene/DiffuseMip.cpp` and the material tables for missing maps.

Dynamic shading is further along than an older sentence about neutral dynamic hits in the README suggests. `Hit.hlsli::actorSurface` reads the current indexed triangle, interpolates UVs when attributes are present and samples its texture. `material` can use instance records and the inverse transform for a posed rigid mesh. `Specular.hlsl::intersection` shades a live hit while the query still owns its barycentrics and transform. It carries packed RGB for the current frame through the live-hit code. A missing record or unsupported surface can still fall back to a neutral value. Separately, a draw omitted by game culling can leave no animated triangle to hit at all.

In CACHED, a static intersection can survive a valid reprojection but lighting is evaluated again. Verify receiver alignment, hit distance, orientation, live geometry bounds and changed occluders. The hit cache has capability and extent restrictions, including the single-sample path, limited encoded distance and room for its planes. A disabled cache should still permit actual intersection. `Rough.hlsl` filters reflected radiance. Zero weight can skip the query and zero roughness can avoid the extra filtering path. The underlying scene and UI should not be globally blurred.

A meaningful regression test puts a moving model outside the camera image and inside the reflected view. Then put the moving model on the receiving side. Rotate and translate independently. Compare FULL with CACHED and cross a unit boundary. Water has its own controls. Seeing a reflection on water alone does not verify the glass or general material paths. A reflection that disappears with the source at the edge of the screen needs a geometry-versus-shading investigation before calling it SSR.

### Breakable glazing

The [USA catalog](https://github.com/raonygamer/bGraphics/blob/21a0749db91d58f62af47e6cb9122ef51cd85166/docs/lighting/README.md#breakable-glass) has **5,391** authored panes across 42 units. Counts in campaign order are 725 Veblensk, 214 Treneska, 417 Naszran Town, 1,560 Foundry, 665 Tivliz, 1,127 Vratska, 76 Graznei and 607 Spetriniv. The count describes authored panes. Painted windows, scenery textures and sky art can look like glazing without a separate pane record.

On this disc a 48-byte zone has a group offset at +24 relative to the zone. The group identifies 112-byte pane records and a count. The observed 24-byte live vertices match pane corners. For future work, the USA glass path around `0x16B990`, zone +`0x18` and the candidate group +8 bitset are **investigation leads** for survival state. Validate them against intact, partially broken and destroyed panes in the supported revision before defining a new layout. Do not assume a static disc list tells which panes are present now.

The current `Poses::CapturePanes` and `LiveScene` path uses the surviving submitted triangles, mask 2, for the nearest pane under the covered camera pixel. Depth may still be the room behind it. The TINT variant of `Material.frag` samples direction-independent color from the original environment image, preserves hue and combines coverage via `a × (2 − a)`. The current .72 transmission scale is a heuristic. The blend filters the scene behind it and keeps the old image from adding its original directional luminance. The dedicated receiver path does not implement general multi-pane, off-camera, colored transmission for every shadow and GI ray. Verify original reflections off/on, disappearance only on broken panes, adjacent intact panes, excessive transparency, tint conservation, and bright bases of nearby columns.

### Local source texture archive

The previous export is at `$HOME/Documents/BLACK Weapon Textures` on the development machine. It contains **source material from the user's installation**. Keep the export local. `README.txt` describes the channel conventions, `manifest.csv` maps source files, offsets, names, dimensions, encoding, mip levels, alpha extrema and bRunner fingerprints, and `materials.csv` maps model index, class, role and part count. The image folders are `First Person`, `World LOD`, `Shared` and `Extras` with RGB, Alpha, RGBA and authored additional mip levels where present.

- The manifest contains 369 stored copies, 114 names/exports and 111 distinct payloads. First Person has 31 image stems for 29 distinct payloads. World LOD has 31 for 30. Shared has 8 and Extras 44. The original export log records channel comparisons for all 446 PNG files. The files and counts exist at this snapshot.
- Two shared hand material examples are `bg1_arm`, DXT5 512×512, `7d5b3b0e36780516`, and `bg1_arm_new`, DXT3 128×128, `b030de0f7a265775`. The alpha extrema in the original export are 0–251 and 0–204 respectively. Inspect RGB independently of the way an RGBA viewer displays low-alpha metal or fabric.
- The paused asset task covers **both normal and silver variants** and other affected materials. Establish role and authored variation per binding, classify the material regions, and separate baked illumination from base color without turning reflection intensity into roughness. Keep UVs, alpha roles and mip handling consistent. Test original-resolution and replacement textures with the same geometry. Validate dark interior, outdoor daylight, night, direct points, grazing views, hand movement and reload. Compare the source and reconstruction with the same light and a neutral reference. Keep original, generated and user-imported assets distinguishable.

## Light data and live state

### Recreate the evidence from the disc

Use an authorized extracted USA directory with `default.xbe` and `levels/`, separate from all capture and release directories. These are bGraphics commands. `catalog.py` checks the USA executable SHA-1 `c5bfed25449c8212d7a976f15246e87ead57713f`. The runtime ISO argument and this extractor's directory argument are different inputs.

```bash
: "${DISC:?Set DISC to the extracted USA game directory}"
test -r "$DISC/default.xbe"
test -r "$DISC/levels/level_00/Unit_01.bin"
sha1sum "$DISC/default.xbe"
mkdir -p out
analysis=$(mktemp -d out/light-study.XXXXXXXX)
python3 -B tools/lighting/catalog.py "$DISC" --output "$analysis/catalog"
python3 -B tools/lighting/ambient.py "$DISC" >"$analysis/exposure.txt"
```

See `tools/lighting/disc.py`, `geometry.py`, `effects.py`, `catalog.py`, `ambient.py` and `docs/lighting/README.md`. The earlier USA scan covered 4,615 zone batches, 3,704 unit model definitions, 7,626 placements and 3,178 particle layers. It counted 351 baked atlases, 305 additive zone draws, 687 additive objects with 815 additive parts, 721 effect templates and 758 placed effects. These categories can describe different representations of one physical lamp. They cannot be summed into an active source count.

The ambient extraction samples unique P8 lightmap texels at triangle centroids using the last UVs on classes 1 and 8. It skips degenerate charts and the Bridge DXT1 backdrop. The neutral-surface estimate uses `max(0,1−2×RGB) × alpha`. The 15th–40th luminance percentile band estimates shade. Subtract it from the 75th–95th band to estimate directional contrast. The historical starting point pooled units per mission to limit transition steps, doubled the shade term and scaled the directional peak by 2 for day or .65 for the two night missions. The current JSON can differ after scene review. These are artistic exposure references extracted from baked art, without calibrated physical units.

### Resolve the sky without changing the approved direction

The game uses Y up. Profile angles are degrees from +X toward +Z, then elevation toward +Y. In `src/raster/Lighting.cpp` a unit vector toward the source is `(cos(e) cos(a), sin(e), cos(e) sin(a))` after conversion to radians. Camera yaw in the route format uses a different convention. Using a camera heading as the light azimuth will rotate the light incorrectly.

1. `Lighting::Resolve` uses the active profile's explicit angles first. A newly preloaded neighbor alone must not switch the sky. `IlluminateSky` supplies the authored ambient, tint and strength.
2. With null angles the renderer can use the nearest resident celestial mesh. The world center identifies the same source as the eye moves. Comparing the sampled direction alone used to discard history throughout a lateral Dockyard walk.
3. With neither, the existing fallback uses a −141.34° azimuth in its own sine-first convention and 51.325° elevation. In the profile convention this corresponds to 231.34° and 51.325°. **That fallback is not the measured angle of every interior.** Record which path actually ran. Tivliz U1 explicitly uses 262°/30° while U2–7 have null angles here.
4. Keep Veblensk at the explicitly chosen **30°/35°**. Nine painted beam directions near 195°/30° were conflicting evidence. They do not justify a second sun or a changed heading. Keep the existing Tivliz directions too. The user's approximate 18:27 time is mood context. It does not establish a solar ephemeris.

### Fixture extraction and identity

- Inspect a candidate in local coordinates. Collect disconnected luminous surfaces, authored colors and gradients, aperture dimensions, lens normals, joint frames, backing, housing and placement. Fit the source to the emitting part. A pole can share a texture with a projector. A halo or a painted beam can indicate where to look. Use independent shape and direction evidence before changing a point to a disk or spot. Never create a second source for the patch on the floor.
- `Fixture::Extract`, `FitLens` and `FitTubes`, the mesh fitting and frame binding path, and `Emitter::Build` are the main checkpoints. The CPU builds a spatial search over influence volumes. The shader traverses relevant candidates. A bound title slot can describe a real live effect, but the physical list of static lights must not be rebuilt from the last draw's slot window.
- USA executable evidence in the study distinguishes type 1 directional and accumulated ambient from 0x80 point and 0x81/0x82 directed local lights. Local data carries placement, range, color, attenuation, cone and falloff. The host can observe title-supplied entries. A disc scan alone cannot prove an entry was active for a given render. Keep live title evidence, inferred geometry, baked light and particles separate until deduplicated.
- Use **model ID** for shared fitting calibration, **placement ID** for one breakable instance, and **parts** for its emitting components. The runtime object key is the 16-hex-digit placement `secondary_key` as a string. Keep leading zeros. A bare editor row index, memory address, texture hash or model key cannot name that specific lifetime.
- `LampBindings::Update` in `src/scene/PropTable.cpp` checks a ready, active slot with a valid pool. It can keep the last state across a prepared inactive neighbor. A pool address/count change, rebind or size change rebuilds links. Unlinked entries default active. A linked lamp starts absent until its compact or compound owner matches. The current model and active parts determine `Fixture::Present`. Any selected part surviving is enough, or any live part when no mask was supplied. A wrong key can darken an intact level.
- `LightProfile::Append` skips disabled, zero-power and absent fixtures, scales the color by strength and suppresses duplicates already contributed by a neighbor. Two intentional authored sources in the same list can share a pivot. `Level::Capture` increments the appropriate revision on a source or scene change. Verify old and new influence bounds and retained submissions when an edit or break takes effect.

### Live editor, persistence and reset

Open **F7 → RAY TRACING** during a mission. The root offers LIGHTS, SUN AND SKY, ATMOSPHERE and BLOOM. Reopen LIGHTS after moving to refresh ordering by distance. Use left/right, normal or fine STEP, and the available lamp properties. Directional sources expose orientation and half-angle. ADD AT CAMERA is useful as a temporary diagnostic in the disposable profile. Remove it after the control experiment. Inspect the owning ID, parts and live state. **ABSENT** describes runtime ownership. **OFF** is an authored switch. Saving during a break should preserve the authored state for a restart.

Edits are applied during play at the next captured frame. Switching units invalidates the old page selection. Return to the root for the new active unit. Edits can survive streaming in the same session. SAVE UNIT writes the current profile to the mod data directory. RELOAD UNIT reads the saved data. RESTORE DEFAULTS is an in-memory operation. Save and reload are asynchronous. Wait for the status, inspect any logged parse failure and leave the previous usable values intact. Changes purely to bloom should not invalidate geometry or tracing history.

| Version-1 data | Interpretation |
| --- | --- |
| `assets/lighting/level_LL_unit_UU.json` | Packaged default for the matching level and one-based unit |
| `mods/data/bgraphics/lighting/level_LL_unit_UU.json` | Local override read after the package by `LightEditor` |
| `sky` | Ambient RGB, source RGB, strength, moon flag and optional two angles in degrees |
| `medium` | Relative density, scattering and absorption per metre and anisotropy between −.9 and .9 |
| `bloom` | Lens strength, threshold and radius, zero strength bypasses its capture/filter |
| `lights: null` | Ask for geometry-derived fixtures, resolve the optional table of shared `models` gains/color |
| `lights: []` | Intentionally no static fixtures in this unit. Live effects can still contribute. |
| `lights: [...]` | Explicit replacement list. Saving after inference materializes a snapshot and can hide future extractor changes. |
| Each entry | Position, direction, cone cosine, color, strength, range, enabled state, source radius and shape data where applicable. Preserve object and parts fields. |

Use `LightProfile::Read`, `Resolve`, `Save` and `LightEditor::Supply` when debugging the load path. Save writes a temporary file and renames it. The editor reads the directories at startup and reloads on request. Editing a packaged file on disk while the process is running will not by itself refresh a previously parsed override. Test malformed data, save while absent, restore in memory, leave/re-enter, and reload from disk. Compare a clean package to a cloned override set. Do not erase somebody's edits to force the two to match.

## Air and fire

### Where the apparent shafts come from

Read the committed `assets/shaders/rt/Lighting.hlsl`, `FilterAir.hlsl`, `src/rt/Lighting.cpp` and [the lighting study](https://github.com/raonygamer/bGraphics/blob/21a0749db91d58f62af47e6cb9122ef51cd85166/docs/lighting/README.md). Use `git show 21a0749:assets/shaders/rt/Lighting.hlsl` in the sibling checkout to avoid mixing the dirty tube experiment into the explanation.

- A receiver gets direct irradiance from visible sources, plus the relevant indirect term. A shaft is light scattered toward the eye along a path through a participating medium. A highlight can also spread through the lens. A bright lamp texture, a projected floor patch, a painted cone and a lens halo are four different observations. Trace each back to its source. There is no reason to place an emitter on a patch of floor just to reproduce its brightness.
- The active unit has one homogeneous medium. For density `d`, scattering `s` and absorption `a`, the scattering coefficient is `d × s`, extinction is `d × (s + a)` and eye transmittance for distance `t` is `exp(−d × (s + a) × t)`. Positive Henyey–Greenstein anisotropy favors forward scattering. These settings affect the whole unit. The game supplies sprite layers for smoke. The current implementation does not reconstruct a full volumetric smoke density field or multiple scattering.
- The air pass stops at the visible receiver. It caps the segment at 100 m, including sky. It samples the truncated exponential distribution along the ray. Sky visibility spans the upper hemisphere with radiance proportional to `1 + 2y`. Sun or moon visibility uses its own direction and angular support. A shadowed patch next to a clear patch in the air gives a shaft its shape. Check the aperture geometry, owner, masks, sky term and depth before changing density.
- Local light intersects the view segment with the range and forward cone. The integral is split around closest approach. Four quadrature weights on each surviving side give a distribution of scattering locations. Interleaving the energy across a 4×4 group and varying the emitting-aperture position makes partial visibility possible. The extra arithmetic estimates the integral within the [fixed query count](#ray-budget). The earlier abrupt end or moving dark wedge was consistent with testing a whole segment at one location. A hard cutoff can also originate at a receiver depth seam or an actual influence boundary. Distinguish these with motion and a range control.
- Air visibility handles partial coverage for a grille or leaf. Sample frequency and how samples are reconstructed both matter. The broad sky estimate, narrow disk and local lamps have separate support. In the committed filter the diffuse kernel spans 25×25 air cells, the disk 11×11, both separable. Their Gaussian weights correspond approximately to σ 5.5 and 2.3. Local illumination uses a depth-weighted 7×7 tent with weights 1, 2, 3, 4, 3, 2, 1 per axis so the 4×4 strata have even total weight on a flat segment. That support belongs to the air pass. Applying it to a contact shadow would destroy the silhouette.
- The guide carries distant visibility and depth. A valid lit history uses up to 12 samples. A moving occluder or wind limits prior disk confidence to one while allowing the broad estimate to survive. A refreshed cell gets current local scattering. A settled clean cell can be reused. Spatially filtered output stays out of history. Watch for stale local light when leaving a beam and diffuse flicker when a transient moves. Both failures can exist in an otherwise quiet image.

**What changed globally.** The integration, stratification, filter and history changes are shared shader code. The measured native and FSR comparisons are specific to the camera sets above. A quieter Veblensk sky and Treneska fire establish useful references. They cannot settle every forest, interior and streaming boundary. In particular, seeing less noise with FSR is a reason to check the native source signal. Always include native at 100% without temporal upscaling and a second pass with FSR enabled.

### Intensity, tone response and bloom

The static fixture model uses inverse-square irradiance bounded at the measured aperture radius and a finite influence volume. Diffuse response includes `1/π`. Live title lights can supply their own attenuation. Air integrates incident energy before diffuse surface response. Keep the light's intensity, material albedo and the exposure stage distinct when comparing a bright halo to a nearly black fixture body.

The source textures are display-encoded UNORM. The renderer approximates gamma two, applying the square root of a linear gain in the blend. Both color terms use half that factor, permitting up to four times linear gain without copying the entire scene. Alpha has another job in reflection selection. BLACK's ramp at `0x176360` uses power 1.2, a 2.2 gain, channel gain, fade and the picture brightness setting. Display white is around scene value .518 at the reference settings. A test made at a different picture brightness or in a transition is a different exposure.

The lens uses a threshold relative to that white reference and transfers `1 − exp(−strength)` of the excess linear energy into the bloom image. The source loses the redistributed energy. Bloom runs before HUD composition. At strength zero its capture and filter can be skipped. Use a zero-bloom pair to identify clipped emissive cores and to isolate legacy overlay leakage. If the sky disappears with the lens disabled, inspect source energy, visibility, medium and the legacy draw classification separately. Reintroducing a screen-sized glow would obscure the diagnosis.

### Live particles and source lifetime

The relevant code is under `src/raster/`, especially `LightSet.cpp`, and the particle tracker and lighting integration. Distinguish a resident placement, a live effect slot, a currently submitted billboard and an XDK light bound for one draw. The camera can remove one of those while the others still exist. The source must continue to affect a visible receiver even when the artist's sprite is culled. Conversely, retaining a dead light indefinitely produces a ghost on level changes.

- The earlier Treneska investigation turned up many tiny effects. A repeated 8×8 DXT3 fairy marker (`e4a85f84830e14af`) was a bad basis for identifying area lights. Check the effect template, placement and active state. Do not make every small additive texture into a source.
- `LightSet::AddFire` uses the game effect clock and world position for a slow swell and faster flutter. Its peak color and spatial extent come from the effect family. A full-size fire has an 8 m range, with scale .5 on the small family. The plume's vertical distribution matters for the rim of a barrel and the body of a vehicle. Rays to the pivot alone can all land inside the container.
- The file-local `Distribution` helper in `LightSet.cpp` describes the fire profile. Its four values are the mean height, linear spread, skew coefficient and horizontal core radius, fitted using additive layers weighted by area and power. Check the matched name before assuming the generic compact shape applies.

| Effect | Rise | Spread | Skew | Radius |
| --- | ---: | ---: | ---: | ---: |
| `FL_W_FIR_S01` | .46 | .61 | .09 | .24 |
| `FL_W_FIR_M02` | 1.19 | 1.35 | .15 | .60 |
| `FL_W_FIR_M04` | .39 | .46 | .05 | .23 |
| `FL_W_FIR_M01` | .85 | 2.18 | .44 | 1.34 |
| `FL_W_FIR_M05` | .75 | 2.15 | .48 | 1.38 |
| Other attached fire | .20 | 0 | 0 | .52 |

`BeginEffects` clears the current list. Mission changes, invalid time and a clock going backwards clear retained bursts. A recognized transient can be retained by slot plus start time, up to 128 entries. A reappearing slot updates the burst without restarting its envelope. `EndEffects` supplies the rest of the decay if its sprite retired. `AddBlast` uses a .075 s attack, .27 s exponential release and 1.5 s lifetime. Radius of influence grows during attack and stays fixed during decay. Energy and color decay. A long-lived or looping fire follows a different lifecycle.

**Crossing test.** Review `out/grass/treneska-firelight-before-after.mp4`, `treneska-firelight-scene.mp4`, `treneska-truck-crossing.mp4`, `treneska-truck-actor.mp4` and `veblensk-car-air-19.mp4` in the same directory if retained. The scene and comparison clips serve different purposes. Inspect raw tracks where available. First strafe the camera past a stationary lit object and return. Then keep the camera still and let a character cross the line of sight. Include a pass with the source just outside each side of the viewport. Look at d12, d14, depth and the final scene over consecutive frames. The moving object can hide the part of a beam behind it. A dark wedge spanning all air in front of the object, a jump on crossing the screen boundary or a stuck bright patch after the effect ends is a failure. Check tube and solar paths separately.

## Campaign ledger

Follow **Veblensk → Treneska → Naszran Town → Naszran Foundry → Tivliz → Vratska → Graznei → Spetriniv**. The logical campaign order differs from numerical level IDs. Use the actual list returned by `missions` and confirm `resource_level`. In this dataset the filenames use `level_LL_unit_UU.json`, the same two numbers padded with zeros. `unit` starts at one. Checkerboard is separate.

### All 42 profile baselines

The following values were read from `../bGraphics/assets/lighting`. Density is 1 throughout. `s / a / g` means scattering, absorption and anisotropy. `S` is the sun and `M` the moon. Degrees are azimuth/elevation, with **auto** for the 17 null angle fields. `Power` is `sky.strength`. `Bloom` is strength/threshold/radius. A zero strength skips the lens even though the other numbers exist. Profile RGB values appear just below this table.

- **Old export** counts explicit entries in the local `out/grass/verified` dump. It has 1,071 records across 42 files. These are historical observations. Extractor changes, neighbor loads and source classification can change the live count.
- **Local** counts entries in `bRunner/run/mods/data/bgraphics/lighting` at this stop. A dash means the override was absent. A zero means an explicit **empty list**, which matters when investigating missing lights. There were 994 entries across 36 local files, including 15 empty arrays. The compared sky, medium, bloom and model tables agreed with the package. All 42 source profiles request fixture inference. An older override may take precedence over improved inference even when all four of those other fields match.
- **Cameras** counts scenes in the committed `tools/lighting/scenes` file. A dash is a coverage gap. For those units, collect a fresh export, clean/override A/B, matched original and RT poses, diagnostics and a motion track before assigning a verdict.

| Level | Mission | Unit | Disk and degrees | Power | s / a / g | Bloom | Old export | Local | Cameras |
| ---: | --- | ---: | --- | ---: | --- | --- | ---: | ---: | ---: |
| 0 | Veblensk City Streets | 1 | S 30/35 | 0.4477 | 0.011 / 0.006 / 0.28 | 0.26/0.66/1.15 | 12 | — | 18 |
| 1 | Treneska Border Crossing | 1 | M 132/33 | 0.6 | 0.0065 / 0.0135 / 0.06 | 0.22/0.63/1.4 | 12 | — | 9 |
| 1 | Treneska Border Crossing | 2 | M 138/32 | 0.127 | 0.005 / 0.005 / 0.24 | 0.22/0.63/1.4 | 0 | — | 7 |
| 1 | Treneska Border Crossing | 3 | M 145/40 | 0.102 | 0.0066 / 0.007 / 0.23 | 0.22/0.63/1.4 | 82 | — | 6 |
| 1 | Treneska Border Crossing | 4 | M 150/45 | 0.19 | 0.0095 / 0.005 / 0.3 | 0.22/0.63/1.4 | 0 | — | 3 |
| 1 | Treneska Border Crossing | 5 | M 173/36 | 0.16 | 0.0062 / 0.004 / 0.2 | 0.22/0.63/1.4 | 26 | — | 5 |
| 5 | Naszran Town | 1 | S 164/20 | 0.60154 | 0.003 / 0.009 / 0.25 | 0/0.75/1 | 0 | 0 | — |
| 5 | Naszran Town | 2 | S 158/31 | 0.60154 | 0.003 / 0.009 / 0.25 | 0/0.75/1 | 0 | 0 | — |
| 5 | Naszran Town | 3 | S 163/18 | 0.60154 | 0.003 / 0.009 / 0.25 | 0/0.75/1 | 0 | 0 | — |
| 5 | Naszran Town | 4 | S auto | 0.60154 | 0.003 / 0.009 / 0.25 | 0/0.75/1 | 0 | 0 | — |
| 5 | Naszran Town | 5 | S 122/45 | 0.60154 | 0.003 / 0.009 / 0.25 | 0/0.75/1 | 0 | 0 | — |
| 5 | Naszran Town | 6 | S auto | 0.60154 | 0.003 / 0.009 / 0.25 | 0/0.75/1 | 0 | 0 | — |
| 5 | Naszran Town | 7 | S 179/50 | 0.60154 | 0.003 / 0.009 / 0.25 | 0/0.75/1 | 0 | 0 | — |
| 3 | Naszran Foundry | 1 | S 172/37 | 0.42548 | 0.003 / 0.009 / 0.25 | 0/0.75/1 | 15 | 15 | — |
| 3 | Naszran Foundry | 2 | S 230/23 | 0.42548 | 0.003 / 0.009 / 0.25 | 0/0.75/1 | 0 | 0 | — |
| 3 | Naszran Foundry | 3 | S 252/28 | 0.42548 | 0.003 / 0.009 / 0.25 | 0/0.75/1 | 105 | 105 | — |
| 3 | Naszran Foundry | 4 | S auto | 0.42548 | 0.003 / 0.009 / 0.25 | 0/0.75/1 | 6 | 6 | — |
| 3 | Naszran Foundry | 5 | S 252/20 | 0.42548 | 0.003 / 0.009 / 0.25 | 0/0.75/1 | 133 | 133 | — |
| 4 | Tivliz Asylum | 1 | S 262/30 | 0.30524 | 0.016 / 0.003 / 0.36 | 0/0.75/1 | 0 | 0 | — |
| 4 | Tivliz Asylum | 2 | S auto | 0.30524 | 0.016 / 0.003 / 0.28 | 0/0.75/1 | 4 | 4 | — |
| 4 | Tivliz Asylum | 3 | S auto | 0.30524 | 0.02 / 0.003 / 0.3 | 0/0.75/1 | 11 | 42 | — |
| 4 | Tivliz Asylum | 4 | S auto | 0.30524 | 0.017 / 0.0025 / 0.32 | 0/0.75/1 | 0 | 0 | — |
| 4 | Tivliz Asylum | 5 | S auto | 0.30524 | 0.03 / 0.003 / 0.26 | 0/0.75/1 | 17 | 27 | — |
| 4 | Tivliz Asylum | 6 | S auto | 0.30524 | 0.017 / 0.0025 / 0.3 | 0/0.75/1 | 0 | 0 | — |
| 4 | Tivliz Asylum | 7 | S auto | 0.30524 | 0.024 / 0.003 / 0.26 | 0/0.75/1 | 12 | 22 | — |
| 6 | Vratska Dockyard | 1 | M 120/35 | 0.106288 | 0.003 / 0.009 / 0.25 | 0/0.75/1 | 160 | 162 | — |
| 6 | Vratska Dockyard | 2 | M auto | 0.106288 | 0.003 / 0.009 / 0.25 | 0/0.75/1 | 8 | 8 | — |
| 6 | Vratska Dockyard | 3 | M 120/35 | 0.106288 | 0.003 / 0.009 / 0.25 | 0/0.75/1 | 91 | 93 | — |
| 6 | Vratska Dockyard | 4 | M auto | 0.106288 | 0.003 / 0.009 / 0.25 | 0/0.75/1 | 0 | 0 | — |
| 6 | Vratska Dockyard | 5 | M 120/35 | 0.106288 | 0.003 / 0.009 / 0.25 | 0/0.75/1 | 68 | 68 | — |
| 6 | Vratska Dockyard | 6 | M auto | 0.106288 | 0.003 / 0.009 / 0.25 | 0/0.75/1 | 14 | 14 | — |
| 6 | Vratska Dockyard | 7 | M 120/35 | 0.106288 | 0.003 / 0.009 / 0.25 | 0/0.75/1 | 2 | 2 | — |
| 7 | Graznei Bridge | 1 | S 301/22 | 0.64716 | 0.003 / 0.009 / 0.25 | 0/0.75/1 | 0 | 0 | — |
| 7 | Graznei Bridge | 2 | S 301/22 | 0.64716 | 0.003 / 0.009 / 0.25 | 0/0.75/1 | 0 | 0 | — |
| 7 | Graznei Bridge | 3 | S 301/22 | 0.64716 | 0.003 / 0.009 / 0.25 | 0/0.75/1 | 6 | 6 | — |
| 8 | Spetriniv Gulag | 1 | S 72/48 | 0.28534 | 0.003 / 0.009 / 0.25 | 0/0.75/1 | 58 | 58 | — |
| 8 | Spetriniv Gulag | 2 | S auto | 0.28534 | 0.003 / 0.009 / 0.25 | 0/0.75/1 | 7 | 7 | — |
| 8 | Spetriniv Gulag | 3 | S 152/35 | 0.28534 | 0.003 / 0.009 / 0.25 | 0/0.75/1 | 36 | 36 | — |
| 8 | Spetriniv Gulag | 4 | S auto | 0.28534 | 0.003 / 0.009 / 0.25 | 0/0.75/1 | 19 | 19 | — |
| 8 | Spetriniv Gulag | 5 | S auto | 0.28534 | 0.003 / 0.009 / 0.25 | 0/0.75/1 | 108 | 108 | — |
| 8 | Spetriniv Gulag | 6 | S auto | 0.28534 | 0.003 / 0.009 / 0.25 | 0/0.75/1 | 0 | 0 | — |
| 8 | Spetriniv Gulag | 7 | S auto | 0.28534 | 0.003 / 0.009 / 0.25 | 0/0.75/1 | 59 | 59 | — |

<details>
<summary>Packaged ambient RGB and directional RGB by mission and unit</summary>

Values are rounded to six decimal places here. The JSON retains the authoritative precision. Use a linear comparison through the same display ramp.

| Mission | Units | Ambient RGB | Directional RGB |
| --- | --- | --- | --- |
| Veblensk City Streets | 1 | 0.1697, 0.1711, 0.171 | 1, 0.9792, 0.935877 |
| Treneska Border Crossing | 1 | 0.202, 0.275, 0.439 | 0.48, 0.69, 1 |
| Treneska Border Crossing | 2 | 0.048, 0.05, 0.06 | 0.61, 0.81, 1 |
| Treneska Border Crossing | 3 | 0.053, 0.072, 0.098 | 0.54, 0.7, 1 |
| Treneska Border Crossing | 4 | 0.062, 0.078, 0.084 | 0.68, 0.9, 1 |
| Treneska Border Crossing | 5 | 0.064, 0.085, 0.116 | 0.5, 0.69, 1 |
| Naszran Town | 1, 2, 3, 4, 5, 6, 7 | 0.05554, 0.05602, 0.05806 | 1, 0.927253, 0.894072 |
| Naszran Foundry | 1, 2, 3, 4, 5 | 0.1776, 0.17958, 0.1771 | 1, 0.96719, 0.875153 |
| Tivliz Asylum | 1, 2, 3, 4, 5, 6, 7 | 0.1237, 0.12564, 0.12696 | 1, 0.985192, 0.930874 |
| Vratska Dockyard | 1, 2, 3, 4, 5, 6, 7 | 0.10514, 0.1066, 0.107 | 0.967833, 1, 0.987402 |
| Graznei Bridge | 1, 2, 3 | 0.2649, 0.26234, 0.26372 | 1, 0.885407, 0.730917 |
| Spetriniv Gulag | 1, 2, 3, 4, 5, 6, 7 | 0.10844, 0.10822, 0.10808 | 1, 0.981285, 0.944417 |

</details>

### Existing camera register

The 48 scenes contain **184 still probe intervals** across channels, plus motion regions and special checks. Each row is a five-number `view` in the checked-in scene file, feet X/Y/Z in metres, then heading and tilt in radians. P numbers are **zero-based within that unit**. The tables list required channels beyond original and final. The rectangle and threshold definitions live in the [pinned scene files](https://github.com/raonygamer/bGraphics/tree/21a0749db91d58f62af47e6cb9122ef51cd85166/tools/lighting/scenes). An em dash in Motion means that specific row has no committed video assertion. Always inspect the rendered result.

<details>
<summary>Veblensk City Streets, U1 · 18 cameras</summary>

| P | Name | X, Y, Z | Heading, tilt | Extra still channels | Motion |
| ---: | --- | --- | --- | --- | --- |
| 0 | windows | -4.23, -0.3, 52.6 | -0.952, -0.105 | indirect, local | rt |
| 1 | frames | -4.23, -0.3, 52.6 | -1.822, -0.105 | local | — |
| 2 | entry | -4.23, -0.3, 52.6 | -0.082, -0.105 | indirect | — |
| 3 | street | -25, -3.51, 47 | -1.98, 0.04 | sun | — |
| 4 | post | -40, -3.52, 30 | -0.91, 0.29 | air | rt |
| 5 | lens | -45, -3.5, 33 | -0.78, 0.64 | air | — |
| 6 | fire | -54, -3.51, 29 | 0.7, -0.14 | local | — |
| 7 | second-post | -83, -3.5, 39 | -2.51, 0.28 | air | — |
| 8 | pavement | -132, -3.5, 24.324 | -1.28, 0.26 | local | — |
| 9 | hall | -161, -3.7, 47 | -1.84, 0.33 | local, sun | rt |
| 10 | tubes | -165, -3.68, 45 | -1.18, 0.89 | air | — |
| 11 | exit | -167, -3.7, 48 | -2.48, 0.45 | local | — |
| 12 | landing | -174, -2.43, 39 | -0.2, 0.05 | indirect | — |
| 13 | stairs | -180, -2.43, 51 | 2.55, 0.25 | local | — |
| 14 | wall-lamp | -174, -3.86, 48 | -2.18, 0.32 | local, sun | — |
| 15 | overcast | -40, -3.52, 30 | -0.91, 0.86 | air | air + stability |
| 16 | street-wire | -54, -3.51, 31 | -1.47, 0.12 | air | rt, air |
| 17 | burning-car | -71.06, -3.64, 53.93 | -0.524, 0.13 | local, air | rt, air |

</details>

<details>
<summary>Treneska Border Crossing, U1 · 9 cameras</summary>

| P | Name | X, Y, Z | Heading, tilt | Extra still channels | Motion |
| ---: | --- | --- | --- | --- | --- |
| 0 | forest | -120.421, 26.5266, -65.43 | 1.19459, -0.10472 | air, local, indirect | rt, air + stability |
| 1 | approach | -120.421, 26.5266, -65.43 | 0.32454, -0.10472 | — | — |
| 2 | slope | -120.421, 26.5266, -65.43 | 2.06463, -0.10472 | — | — |
| 3 | checkpoint | -54, 1.93, 79 | -0.98, 0.155 | local, air | rt |
| 4 | tower | -53, 1.93, 93 | -2.18, 0.142 | local | — |
| 5 | lantern | 4.3395, 8.65, 0.1053 | -2.8798, 0.72 | local | — |
| 6 | barrel-right | -56.55, 17.6, 5.98 | -0.92, -0.35 | local | — |
| 7 | barrel | -56.55, 17.6, 5.98 | 0.04, -0.35 | local, air | rt |
| 8 | barrel-left | -56.55, 17.6, 5.98 | 1.05, -0.35 | local | — |

</details>

<details>
<summary>Treneska Border Crossing, U2 · 7 cameras</summary>

| P | Name | X, Y, Z | Heading, tilt | Extra still channels | Motion |
| ---: | --- | --- | --- | --- | --- |
| 0 | tunnel | -201.4964, 10, 41.7518 | 3.07222, -0.10472 | local, air | rt |
| 1 | south | -201.4964, 10, 41.7518 | 2.20217, -0.10472 | local | — |
| 2 | north | -201.4964, 10, 41.7518 | -2.34092, -0.10472 | local | — |
| 3 | left-lens | -200, 10, 36 | -2.58, -0.134 | local | rt |
| 4 | right-lens | -200, 10, 36 | 2.5, -0.125 | local | — |
| 5 | exit | -216, 10, -11 | 1.21, -0.06 | local | — |
| 6 | truck | -201, 10, 24 | 3.14159, 0.035 | local, air | rt, air + minimum |

</details>

<details>
<summary>Treneska Border Crossing, U3 · 6 cameras</summary>

| P | Name | X, Y, Z | Heading, tilt | Extra still channels | Motion |
| ---: | --- | --- | --- | --- | --- |
| 0 | searchlights | -252.605, 10, -11.6659 | -1.71042, -0.10472 | local, air | rt |
| 1 | verge | -252.605, 10, -11.6659 | -2.58047, -0.10472 | — | — |
| 2 | embankment | -252.605, 10, -11.6659 | -0.84038, -0.10472 | — | — |
| 3 | treeline | -488, 16.5, 242 | 2.95, 0.06 | local, air | rt |
| 4 | valley | -488, 16.5, 242 | -1.97, 0.025 | local | — |
| 5 | firelight | -499.424, 28.602, 39.124 | 1.2217, -0.2481 | local, air | — |

</details>

<details>
<summary>Treneska Border Crossing, U4 · 3 cameras</summary>

| P | Name | X, Y, Z | Heading, tilt | Extra still channels | Motion |
| ---: | --- | --- | --- | --- | --- |
| 0 | ravine | -651.6791, 21.7111, 238.4747 | -0.48467, -0.10472 | air, local | rt |
| 1 | west-rock | -651.6791, 21.7111, 238.4747 | -1.35472, -0.10472 | sun | — |
| 2 | east-rock | -651.6791, 21.7111, 238.4747 | 0.38537, -0.10472 | sun | — |

</details>

<details>
<summary>Treneska Border Crossing, U5 · 5 cameras</summary>

| P | Name | X, Y, Z | Heading, tilt | Extra still channels | Motion |
| ---: | --- | --- | --- | --- | --- |
| 0 | clearing | -716.93, 14.0297, 305.736 | -0.77054, -0.10472 | air, local | rt |
| 1 | trail | -716.93, 14.0297, 305.736 | -1.64059, -0.10472 | — | — |
| 2 | hillside | -716.93, 14.0297, 305.736 | 0.0995, -0.10472 | — | — |
| 3 | barracks | -913, 0, 496 | -1.57, 0.08 | local, air | rt |
| 4 | fireplace | -922.04, 0.16, 506.94 | -1.987, -0.24 | local, air | — |

</details>

### Route notes in campaign order

The following combines user reports, the published regression routes, saved captures and static analysis. Treat coordinates marked **eye** as camera space in the world. Player teleports take **feet**. Unlabeled historical positions are leads to verify against `mission.camera`. Completion means seeing the intended effect in motion and keeping controls intact. Neither a level load nor a file count is a pass.

#### 1. Veblensk City Streets, ID 0

One unit. Start with the 18 authored cases. Preserve 30°/35°. Compare original baked window light with d15, d13 and d14 independently. The window panels near spawn should illuminate through an actual opening, with local d12 near zero where the probe says so. Look for an artificial second beam. P3 and P16 exercise contrast and a thin wire against open sky. P4, P5 and P7 exercise the post and its lens. Check the wall and ground opposite each post as the head leaves frame.

Inspect the museum glazing inside and outside. Check clear, tinted and broken sections. The tint should remain when original reflections are disabled. A glass sheet becoming uniformly luminous, a bright band at the base of a pillar, or mirror-like highlights on pavement requires isolating the receiver mask, direct light, hit color and any surviving baked layer. Check the loose rubble alpha cards against d2 and d3. Revisit P9–P14 in the hall, including the P10 tube crop, at an oblique angle as well as straight up. P15–P17 were added for diffuse air grain, the diagonal street pattern, smoke and the car plume. Move through and across the plume in both directions.

#### 2. Treneska Border Crossing, ID 1

Keep the five distinct unit exposures and the night tint. Earlier counts from the old dump can be misleading. The **committed test inventories** expect U1 33 disks and six spheres with 12 linked and 12 masked records, U2 ten disks, U3 34 disks with 34 linked and 34 masked, and empty static inventories for U4 and U5. Linked and masked counts overlap shape counts. An empty static inventory can coexist with live fire, sky and atmospheric lighting.

- **U1.** Forest, approach, slope, checkpoint, tower, lantern and both sides of the barrel. Record the moving canopy at native and FSR Quality. Check grass near the entry sign from below and above. Preserve the ground, poles and tree shadows when turning away. The spawn fuel-tank effect has a separate attached fire about one second after the flash. Observe the truck at `(6.33, 1.95, 97.71)` and its two secondary bursts. Use the later truck camera in U2 for the crossing test.
- **U2.** Tunnel and lens cases. At P6 `(−201, 10, 24)`, heading π and tilt .035, strafe to X −196 and return. Averages can hide the dark wedge, hence the per-frame d14 minimum. Revisit the user-reported forest location `(−488, 16, 242)` with eye around Y 17.95. Confirm the unit in the slot dump because more than one area can be resident. Earlier fairy classification at 135° yaw and 13.2° pitch changed the live count from 100 to three. Verify both directions through the worst view, including lower frame-time percentiles and actual GPU time.
- **U3.** Searchlights, verge, embankment, treeline, valley and firelight. For the old coarse-terrain wedge, use `(−425, 12, 38)`, heading −1.48 and pitch −.113. Compare d2 with d3. A persistent wedge in both suggests a geometry mismatch before filtering. Check that foliage candidates survive.
- **U4.** Ravine and both rock faces. Assess dark stone, indirect fill and silhouette continuity. Require a positive daylight or sky signal appropriate to the profile even with zero fixture records.
- **U5.** Clearing, trail, hillside, barracks and fireplace. Confirm coverage through the vegetation and retain the warm live fire separately from the cool sky. Repeat after walking in from U4. The zero static inventory belongs to this particular test expectation.

#### 3. Naszran Town, ID 5

**Next mission for new permanent regression coverage.** Seven units. Every local override has an explicit empty light list. Compare to inference in a fresh test tree. Five posts and two fires in the source study do not map one-to-one onto seven arrays of fixtures. Verify the source material, pose and activation before adding an entry.

- **U1.** Free-camera eye `(−13, 2.794, −142)`, pitch 0, heading .262 → .418. Watch the pale churchyard ground between grass and stones. Compare native to FSR Quality at High AO, then Medium to exercise refinement. Capture jitter phases at rest and on a pan. At `(12, .4, −224)` compare the three separate drum flashes against the Treneska sequence. Log start, peak and release individually.
- **U2 and U3.** Start with a clean spawn, a side/back view and a natural transition from the previous unit. Explicit angles are 158°/31° and 163°/18°. Observe when orientation changes and whether cached energy from the previous unit survives. Require a remaining open-sky control as well as a covered receiver.
- **U4.** Pending static lead in the sewer. Seven small class-2 `Glass1` meshes, roughly .22 m across, with nine vertices and 12 triangles, have been candidates for compact fixtures. In an exploratory neighborhood check six had relatively bright nearby samples, p90 around .45–.56 within .6 m. The dark candidate `90cd9edc7d27ea00` was around .096. Preserve it as a negative control. Verify against the disc, authored neighborhood, original capture and owner state. Confirm that a candidate really emits and which live part owns it before recording an `object` or a candidate `parts=1`. A shared glass texture is inadequate evidence. This lead is **uncommitted**.
- **U5–U7.** Check the outdoor/covered transitions, null-angle U6 and the return to the 179°/50° profile. Audit U7 glass separately. A matching name is insufficient to import a sewer rule into every pane. Capture the last loaded unit after quitting back to the menu and loading a different mission.

#### 4. Naszran Foundry, ID 3

Five units. The disc study includes three fires, three molten effects and bright distant orange geometry. Compare a stationary glow to an actual light that produces irradiance on a nearby matte receiver. Check that high intensity in distant art does not make it a false local source.

- **U1.** Use spawn for grass and for the thin fence. Revisit the minefield ground artifact at normal walking speed, pause on the pattern, then pan back and forth with AO and shadows isolated. Capture origin, d1, d2, d3, d10, d11 and final. Include d12 when repeating the reported transient loss. Check the world reflection against the view at `(200.8, 20.2, −8.43)`.
- **U2.** At `(−54, −5.3, 219)` rotate first, then translate across the railing. Look for a switch between cached and fresh reflected hits, incorrect receiver history and grains that follow the FSR phase. Record with the normal view model as well as free camera.
- **U3–U5.** The old inventories were 105, six and 133. Split the sweeps into densely lit and sparse positions. Include the U3/U4 and U4/U5 boundaries under the automatic sky fallback. Compare per-light candidate occupancy, local direct and air cost at matching views. A high inventory alone does not identify the cause of a GPU spike.

#### 5. Tivliz Asylum, ID 4

Seven units. Keep the evening mood. The user accepted a darker overall scene and wants light through openings. Preserve the fitted direction. There is no request for a global brightness lift. Open, occluded and back-facing controls matter as much as a bright shot.

- **U1 and U2.** Check U1's explicit sky against U2's fallback. For a skylight compare d15, d14 and the unmodified game from the same pose. In U2 check the four older fixture entries and their direction against the housing. Preload the neighboring unit while standing still and rule out changes before the actual transition.
- **U3.** Bathroom, player feet **`(−241.1, 27.8, 16.7)`**. The reported doorway makes a sharp bright polygon on the tiled floor. The image alone cannot say whether it is the lamp, sun leakage, original overlay, indirect fill or a depth error. Save the missing yaw and tilt first. Compare d12, d15, d13, d14, d2 and original. Temporarily disable only the matched emitter via F7 in the test profile. Match the door frame and lintel in d1 and test at least two lateral positions. Check the normal first-person hand and sleeve in the same light. Use a free-camera pair for the background only. The local 42-entry list differs from the 11-entry old export.
- **U4.** Empty local array. Confirm intentional dark areas against the source. Test both adjoining units at the true boundary. Look for a stale light or air field from the bathroom.
- **U5.** See [the tube investigation](#tivliz-tube-investigation) before touching code. Use the 27-entry inventory and both orientations. Keep the same two shadow queries total per pair. Test nearby grille shadows, direct energy along the span, ends, oblique angles, the visible lens, scattering and movement. Save the old and fresh fixture exports. The reference is 0.26.19.
- **U6.** Another empty local array. Check light continuity from U5 through U6 into the final hall. Test shadow cast by a fixture just outside the camera while viewing a lit receiver inside.
- **U7.** Reported hanging lamps look unlit, and a stair lamp once vanished on turning away. Check the owning parts of the suspended fittings individually, including `Light_casing` and `JL_Bnk_Light` leads. The old export has 12, the local override 22. A known bank light is at `(−426.858, −3.507, .466)`, placement byte 7,699,360 and model byte 6,813,648 in the studied USA unit. The old bright end could sit inside the housing. From `(−420, −2.177, −12)`, pitch .04, sweep heading −1.22 to −1.245. Separately use the stairwell at `(−417, −2.175, −9)` and sweep −1.4497 to −1.1857 and back. At 1920×1080 inspect the 1200×640 crop from (386,140). Historical beam sampling in `docs/Visibility.md` describes an earlier path. Its ray count is not a budget for the present air shader.

#### 6. Vratska Dockyard, ID 6

Seven units. The old reference shows a brighter blue sky and visible pools under exterior lamps. The RT comparison lost fixtures and darkened the scene when it suppressed the baked layer. Check live fixture resolution first. Turning original lighting back on can conceal exactly the failure being tested.

- **U1.** Pipe and crates, feet `(47.6, 3, 162)` and eye `(47.6, 4.55, 162)`, heading −1.43 and zero pitch. Try feet `(54.7, 3, 162)`, heading −1.52 and tilt .195 as a second view. Translate and rotate independently. The historical exact-direction comparison threw out all 187 lateral frames in a sweep. Watch GI history, moon identity and reprojection. Compare the wet-looking bricks, pipe shadows, roof windows, upper walkway, normal lights and the stair rail. Audit lens faces and normals on each pole, especially heads left as points. Check which parts are marked active versus culled. Compare old 160 and saved 162 entries with a clean fresh export.
- **Railing control in U1.** Eye `(107.7, 9.2, 214.6)`, tilt −.16, heading −2.55 with a sine of amplitude .0004 rad over 64 frames. At 1920×1080 inspect the 306×130 rectangle from (700,420). Keep a normal-speed traversal too. Compare LEVEL, FULL and CACHED, Ultra and Low, SVGF on/off, one-sample and 2× MSAA. A mixed coverage edge must leave both the pavement between bars and the bar interiors readable.
- **U2.** `(67.39, 5.07, 31.73)` facing 3.06. Check near plane, pipe and floor with and without the first-person draw. Compare native with the explicitly logged FSR input extent. Check movement just after travel and after returning from another mission.
- **U3–U7.** Explicit moon in U3, U5 and U7, fallback U4 and U6. Check the shared moon center on the four explicit exterior units including U1. Audit U3's 91 versus 93 records and the empty U4 override, followed by U5's 68, U6's 14 and U7's two. Record destruction and recovery separately from frustum tests. An emitter linked to a wrong absent part can fail at all angles. A residency leak often fails only on turning or returning.

#### 7. Graznei Bridge, ID 7

Three units, 301°/22° throughout. The DXT1 backdrop was excluded from the P8 ambient fit. Verify foreground exposure independently from the horizon. U1 and U2 have explicit empty local arrays. U3 has six historical metal lamps. Use long and grazing approaches along the bridge, a side view through the rails and a reverse view with an off-camera source. Monitor fog, drift and oil particles independently from lamp counts. This mission has no committed scene suite at the snapshot. Do not infer a pass from the absence of a recent report.

#### 8. Spetriniv Gulag, ID 8

Seven units. Separate the unit used in the report from the unit confirmed by the scene dump. Stairs and the large cellblock are distinct workloads.

- **U1.** Spawn and gate. Sweep past thin bars, wire and a tall wall. Cross-check d2, d3, d10, d11 and d4. Compare native versus FSR, cached jitter awareness on and off, Low versus Ultra with 2× MSAA. Preserve a very subtle border and the original stripe separation. A thick soft black band replacing the whole wire is a failure.
- **U2.** Down the first stair, test the lamp's response on the ceiling and the fixture grille. Check aperture placement relative to crossbars and the plane facing the light. Inspect d12 and then d13. Verify the source persists just out of frame. The reported slowdown warrants a timestamp trace through the entire approach.
- **U3.** The intact cellblock reference is `(−21, −16.4, −102)` with heading `2.36 ± .26` and pitch −.06. Match the cell doors, railing, skylights and grids. Separate static surface lighting, emitter overlap, animated occupancy, air, reflection and other game time. Capture the frame-time tail as well as the median. A stationary benchmark alone cannot reproduce the report.
- **U4.** At `(91, −23, −178)` the scene appeared to retain strong green light. Compare the original lighting toggle, individual traced components and bloom before moving an emitter. Check the first-person material against a moving prop.
- **U5.** Tunnel feet `(164.1, −24.5, −145)` with U6 observed resident. Check the small floor fixture, wall bounce and the next room, then walk both directions through the join. Use d13 for GI and d12 for the source. A lack of diffuse return can begin with a wrong normal, aperture or material before a GI history issue.
- **U6 and U7.** Local inventory zero then 59. Test fallback orientation, fixture ownership after the boundary, dynamic activity in the final area, exit to menu and re-entry into an earlier mission. Record the first resident frame and the settled result. A required RT off/on cycle after travel remains a regression.

### User recording index

These 22 locally referenced files existed at the stop, with H.264 video at 1920×1080. Durations come from `ffprobe` container metadata, rounded to a tenth of a second. The descriptions are **the reported issues**, included to locate evidence. A file inventory cannot establish cause, frame rate of the game, patch version or resolution of the internal passes. These are separate from the headless recordings and their per-frame checks. Keep the originals private. Refer to `"$HOME/<filename>"` and quote the space when opening a local source.

<details>
<summary>Original clip names and reported symptoms</summary>

| Filename | Seconds | Why to retrieve it |
| --- | ---: | --- |
| `2026-12-15 00-25-58.mp4` | 26.9 | Early noise and lighting behavior |
| `2026-12-15 01-32-00.mp4` | 27.6 | Car shadow motion and hard edges |
| `2026-12-15 01-33-41.mp4` | 11.3 | Source apparently leaving the working set when turning |
| `2026-12-15 01-49-10.mp4` | 19.6 | Look-away behavior, separate scene visibility and RT source lifetime |
| `2026-12-15 02-23-17.mp4` | 11.9 | Dockyard native edge quality and AO during movement |
| `2026-12-15 02-26-13.mp4` | 13.5 | RT edge regression, native control |
| `2026-12-15 02-26-47.mp4` | 24.2 | FSR comparison |
| `2026-12-15 02-29-35.mp4` | 7.7 | Distant flicker |
| `2026-12-15 02-34-18.mp4` | 13.0 | Additional lighting and shaft defects |
| `2026-12-15 04-06-21.mp4` | 170.5 | Spetriniv slowdown, uneven frame times and patterned geometry |
| `2026-12-15 04-11-26.mp4` | 395.0 | Ground grid, frame spikes, shadows while moving |
| `2026-12-15 04-27-34.mp4` | 503.2 | Near the end, final Tivliz stair source disappears on turning, sharp shaft boundaries |
| `2026-12-15 04-57-44.mp4` | 48.9 | GI issue and Dockyard U1 test position |
| `2026-12-15 05-38-01.mp4` | 38.7 | AO and shadow aliasing or flicker returns |
| `2026-12-15 14-39-41.mp4` | 40.6 | Naszran Town U1 distant ground with FSR 3 |
| `2026-12-15 19-59-56.mp4` | 10.6 | Reflections appear tied to the viewport |
| `2026-12-15 20-19-00.mp4` | 309.3 | Reflection contrast, bright pillar bases, apparently emissive glass |
| `2026-12-16 16-38-22.mp4` | 52.1 | Naszran Foundry spawn grass |
| `2026-12-16 16-46-34.mp4` | 222.8 | Thin geometry, ground and patterned edge comparison around the Foundry reports |
| `2026-12-16 18-10-58.mp4` | 15.9 | Off-camera shadow loss |
| `2026-12-16 20-41-20.mp4` | 31.1 | Distant shadow behavior, distinguish silhouette from blur |
| `2026-12-17 00-35-30.mp4` | 19.1 | Treneska volumetric noise and firelight investigation |

</details>

## History by phase

The [commit index](#commit-index) at the end provides the precise local search keys. This section explains connections that are difficult to see from submodule pointer updates. A bRunner bump often records a change implemented in bFoundry, bJIT or bKRNL. Date boundaries use local time.

| 2026 | bRunner | bFoundry | bJIT | bKRNL | bGraphics | bAudio | Total |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 13 Dec | 54 | 48 | 21 | 5 | 0 | 0 | 128 |
| 14 Dec | 55 | 38 | 6 | 1 | 26 | 0 | 126 |
| 15 Dec | 9 | 7 | 0 | 0 | 76 | 0 | 92 |
| 16 Dec | 7 | 6 | 0 | 0 | 23 | 6 | 42 |
| 17 Dec | 0 | 0 | 0 | 0 | 4 | 0 | 4 |
| All | 125 | 99 | 27 | 6 | 129 | 6 | 392 |

### 13 December, foundations and simulation

1. The host and translator work reduced repeated work in the hottest paths. It covered inline inputs, collision decode, glyph output, gamma ramp comparison, nested returns, argument loads, vector lanes, page tracking, vertex program storage, full-target clips and range checks. The same period brought extensive API and ownership documentation, documentation checks, typed hook fixes, x87 state visibility and Windows overflow recovery.
2. The F7 panel expanded into a workspace, with a separate instruction inspector, controlled optimization stages and hooks, thread snapshots, memory and disassembly, host and guest telemetry and an authenticated local automation interface. The last complete game image remains displayable while instrumented execution is parked.
3. Work then moved through solver instrumentation, editable collision scenes, character creation, the Checkerboard layout, and a series of matched motion investigations. The observed dramatic movement involved a handoff, constraints and contacts. A replay harness separated solver arithmetic from changing contacts and poses.
4. The native solver, integration and row preparation replaced identified hot sections. Later refinements separated recovery from momentum, constrained angular arcs and fixed the clock behind rest checks. A 30 Hz scheduling experiment landed and was deliberately rolled back the same day. **Per-frame dynamics is the retained result.**

### 14 December, front end and renderer extension points

- bFoundry took over native front end and pause presentation, mouse routing, language handling, the mod catalog, settings, campaign selection, profiles, reports, prompts, films and their transitions. bJIT exposed enough translation information for a linked function browser and side-by-side stage comparisons. bKRNL exposed the mounted disc index.
- The host added asynchronous texture replacement, compressed uploads, separate scene and UI sample counts, ordered markers, world sampling, scene interception before UI, optional ray query support and presentation integration. Resource identity and observer teardown work mattered once multiple frames could overlap.
- bGraphics started with Real-ESRGAN. It added draw distance, extended lists, MSAA, UI AA, SMAA, static world RT and AO. FSR 2/3, Windows provider discovery and frame generation, legacy SSAO/GTAO, pose motion, grass, late draws and independent effects followed. The lighting catalog, visible actors, XDK lighting, particles and first flash envelope preceded full direct and indirect integration.

### 15 December, full lighting and first optimization cycle

- Direct shadows, GI and air arrived in `71cc9c7`. The work expanded to placed fixtures, vegetation, rigid objects, layered floors and late grass. Static lights moved away from the last visible draw's bound slots. The original lightmaps and shafts gained their own switches. SVGF gained temporal variance and surface guidance. Subsequent fixes targeted motion, thin bars, changing camera state, re-entry into a level with the same unit number, and the Treneska terrain and motes.
- `fe91ca6` started world reflections. The next series packed foliage attributes, reused irradiance and reflection hits, adapted AO sampling, tightened emitter clusters, improved history rejection and filter cost, instrumented AO, shared selected AO/GI work, compressed reflection history and added optional direct-light resampling. Each optimization has eligibility conditions. Above all, a cache must follow the receiver, occluders and current signal.
- bRunner fixed fitted width, late world draw classification and overlap of host-fed compute. bGraphics reduced FSR 3 traffic, introduced jitter-aware history, recovered AO normals and aligned cached rays with unjittered receiver planes. Explosion lighting began following the effect's own start time and the active unit took ownership of sky direction.
- The requested version correction landed in bRunner `0bffda4` and bFoundry `117add0`. bGraphics `aeff0d9` targeted the 1.1 dependency line. Help text expanded, briefly shortened, then returned to the full technical version with the Adreno example. Bottom anchoring and measurement made it fit above controls at the larger UI scale.
- The last stage separated original illumination, full mesh detail, reflection masks and roughness. It covered glass indexing and intact panes, hit shading beyond the viewport, flat rubble removal, sun filtering, transition lifetimes and the late foreground after reload blur. The unlit-texture investigation remained open.

### 16 December, offline assets and scene control

- bRunner `9ad87b8` added the native per-voice sample extension. bAudio first restored streams from a generated cache, then bundled native Apollo, split out the optional AudioSR path and improved processing of short clips. bFoundry centralized preset transfer, time estimates, persistent Sound Setup values and advanced warnings. Both mods adopted those controls.
- The FPS display and generated-frame reporting were revised together. The counter moved to a small toast-like corner treatment. The later graphics change `55c72ef` gated generated-frame reporting on actual activity and suppressed residual original sky light sheets in the relit path.
- Graphics work restored per-texel strength, recovered work lights, refined clump and wire coverage, sampled the campaign lightmaps for initial exposure, preserved transient tails, retained receivers under decals and tightened tinted-glass transmission. The mod tab API in bFoundry `4e78053` enabled the live unit editor and nested lighting pages.
- The 0.26 line shifted the source of scattering to world emitters and medium parameters, expanded off-camera residency and coverage, separated debug views and direct sunlight, fitted apertures and checked blocker edges. RGB irradiance, posed hit data, destructible ownership, suspended pairs, diffuse sky scattering and raster area-switch lifetime followed. Veblensk acquired the first permanent camera checks in `c1e2022`.

### 17 December, night coverage and paused tube experiment

`1e9c5b3` recovered Treneska fixtures and addressed distant contrast. `03e14b2` stabilized moving sky scattering. `25ea06c` separated canopy transmission and diffuse/compact sky signals. `21a0749` integrated extended fires and adjusted highlight range. The Veblensk and Treneska reference sets were checked at this revision. The next local experiment measured and integrated paired fluorescent emitters. Its visibility multiplier was rejected. **The stop is before a replacement implementation or new deployment.** Keep the rejected work and confirmed release distinct.

## Runtime and platform

### Source ownership and boot

Read the current [runner README](README.md), [context](include/runner/Context.hpp) and [runner startup](src/Run.cpp) together with the pinned [bJIT](vendor/bJIT) and [bKRNL](vendor/bKRNL). The project translates BLACK's XBE at runtime. The older static recompiler and Blackout Legacy are useful historical references. Do not assume a function, old mod boundary or shader from that tree is present in the current executable.

| Owner | Find it here | Responsibility and common boundary mistake |
| --- | --- | --- |
| bJIT | `vendor/bJIT` | CPU implementation, XBE, translation, execution, hooks, guest/host calls, debugger stops. Keep Xbox kernel semantics in the kernel. |
| bKRNL | `vendor/bKRNL` | XBE-facing kernel exports, memory, threads, waits, mounted disc index and kernel services. Its own standalone bJIT pin can differ from the parent build. |
| bRunner executable and core | `src/Main.cpp`, `src/Run.cpp`, `src/Runner.cpp`, `include/runner` | Own the process, run options, release, machine, kernel, shared core and lifetime of one context. Public ABI is exported by `RUNNER_API`. Release checks and address translation matter for USA versus Europe. |
| Host hardware-facing implementations | `src/d3d`, `src/nv2a`, `src/render`, `src/shader`, `src/dsound`, `src/apu`, `src/xinput` | Replace relevant XDK behavior and expose reusable services. Add a generic observer or sample source only when the host genuinely owns that contract. Specific effects and menus belong downstream. |
| Platform | `src/platform` | Window, SDL3 events, system audio, gamepads and shared library loading. The main thread owns window events. Keep SDL inside this layer. |
| Runtime and mods | `src/runtime` loads `packages/bFoundry`, which loads optional packages | bFoundry owns game fixes and mod contracts. bGraphics and bAudio own their effects, settings and caches. A mod should not require an executable edit for each new option. |

The native runtime links the same bRunner core and translator as the host. A second copy of either can split globals and ownership. Keep a reference to a borrowed context only inside its documented lifetime. Serialize interaction with a title-owned object on the title thread. Snapshot data needed later by workers, keep submissions alive through completion and detach observers or audio sources before their code is unloaded. The launcher beside the build often points at the real `run` directory. Use the bare binary with explicit paths for tests.

### Translation, graphics commands and ownership

- Nested guest calls can return via the dispatch sentinel. T1 narrowed masked stack arguments. T2 forwards converted lanes and reuses stack vectors where their values remain valid. Contained write checks can reuse the last reservation, and the aligned store path marks a single page where valid. Keep the original hook semantics, saved guest x87 control word, Windows stack-guard recovery and thread attachment teardown covered when changing these fast paths.
- The host can run with identity or based guest addressing. Obtain the current mode and release. Check the guest address through `Context::Address` and use typed guest pointer wrappers at the boundary. A raw host pointer from one process is invalid evidence in another. Avoid treating a USA address as universal.
- Magnum and registered rules can be inspected independently. A toggle affects future translations and does not prove what a currently linked block contains. Use FUNCTIONS to compare guest rows, cached machine code and on-demand translation stages. Review original bodies reached through `CallOriginal` separately. Invalidation retires future entry paths. Old code can remain allocated and already running code can complete. A whole-cache rebuild changes the performance conditions dramatically.
- BLACK reaches graphics through the XDK replacements in `src/d3d`. Remaining title code can append methods into the owned push buffer. The NV2A-style layer decodes state for shaders, textures, draw assembly and fixed-function behavior. It does not emulate an entire hardware FIFO. Preserve storage reuse, the inline vertex packing path, whole-surface clipping and render-target address bounds. A shader cache key should change with emitted code. Frame constants alone should not require a new pipeline per draw.
- `--gpu-threads=2` gives the decoder and renderer separate threads. `1` combines their work on one extra thread and `0` runs it on the drawing thread. Record the setting for timing and synchronization bugs. For the independent CPU inspector use 2. `--console-timing` exercises the retail cadence. `--uncapped` is a throughput control that can change gameplay timing. Keep measured game time and wall time separate. The documented early 3,200 FPS on this machine was an uncapped, 320×240 at 20% CPU experiment at Spetriniv. It has no bearing on 1080p RT.
- The architecture permits fallback backends. In this snapshot [the factory](src/render/RendererFactory.cpp) tries Vulkan and then the null renderer. It has no operational OpenGL fallback here. Distinguish a successful Vulkan device logged as offscreen from the null renderer. The known depth-as-color conversion has format and stencil limitations. Always inspect the actual attachment and resolve when diagnosing an apparent depth fault.
- The released PC paths are native Linux and Windows. There is also AArch64/Android host code with documented limitations. An example GPU in help text is not evidence that the full desktop mod stack works on that phone. Do not add an API, custom external binary, driver patch or compatibility layer to hide a project defect.


### Pass observers, AA and presentation

Use [PassObserver.hpp](include/runner/render/PassObserver.hpp), the optional [Vulkan pass interface](include/runner/render/vulkan/Pass.hpp), [Presentation.hpp](include/runner/Presentation.hpp) and the pinned [bGraphics controls](https://github.com/raonygamer/bGraphics/blob/21a0749db91d58f62af47e6cb9122ef51cd85166/README.md). The supported interface is the contract. Do not reach around it through private backend objects.

1. The observer receives frame and pass boundaries. `MarkedPass` sees the completed attachments and marker bytes after the pass. The payload expires on return. Recording and playback can be on different threads and frames. Bind a capture to its ticket and slot. Copying every title resource to the CPU, or retaining a pointer into ephemeral event data, defeats that design.
2. `BeforeInterface` offers the resolved world before the foreground. Finish any work opened there. `ResolveScene` can explicitly fill the destination of a separate scene stretch. Return success only when it was filled. The host retains an ordinary fallback. `Present` occurs after color filtering and before HDR encoding and backend presentation. `FrameEnd` precedes counter advance. Declare the layouts consumed and returned. Do not guess a presentation provider's current layout.
3. Optional `BeginAsync` can overlap host-fed compute with previous drawing. Identify the first stages consuming the results. Respect queue families when sharing buffers. A null return means use the ordinary command stream and its barriers. Spare queues are limited, especially when presentation has reserved its own. Resource retirement follows the frame slot. Unregister only after pending references can retire. Test disabled and teardown paths, not only steady state.
4. bGraphics compiles its HLSL sources to SPIR-V for Vulkan. HLSL names the source language. The RT path checks compute, extended storage image formats, buffer device addresses, acceleration structures and ray queries with the required dependencies. The documented capability chain includes Vulkan 1.1+, SPIR-V 1.4, float controls, descriptor indexing and deferred host operations. Validate the actual negotiated features. A Vulkan 1.4 string alone cannot enable RT. The in-game checklist includes RTX 20 series, Radeon RX 6000 series and Adreno 740 as examples.
5. **Display → Graphics** exposes Texture Upscaler, Lightmaps, Lightshafts, Shaders and Ray Tracing. The separate Settings action, F on keyboard or X on the standard Xbox layout, enters a nested control. Read the actual labels after opening a menu. Remembered values can change by mode. Inspect the rendered graph as well as the visible switch.
6. The raster suite includes original material passes, anisotropy limited by the device, scene MSAA up to the available 8×, three-pass luma SMAA and separate UI AA. Raster AO can use 16-tap SSAO or three-slice GTAO with depth-aware filtering. RT AO takes precedence and preserves the raster choice for when it is disabled. Water, smoke and directional shaft effects can depend on shared underlying work. A pass may still be required by another consumer after switching off the obvious row.
7. Lightmaps normally start off for RT and on otherwise. Relit supported draws can bypass the atlas. Other eligible draws can use an atlas mean excluding unused texels. The original Lightshafts switch is separate and normally off with RT volumetric lighting. Original Lighting, Original Reflections and Baked Light Reduction address different operations. Model LODs normally start off during RT so eligible meshes use their nearest detail. Draw distance, particle distance and streaming still exist. Increasing draw distance can multiply work and is a poor control for a missing resident caster.
8. **Display → Monitor → Upscaler** offers Off, Auto, FSR 3 and FSR 2 subject to availability. Auto can choose the signed FSR 4 provider on Windows, otherwise FSR 3. Verify render scale, native AA versus a quality preset and sharpness separately. FSR 3 can use compact 16-bit color, luminance history and masks where unformatted storage is supported. Depth, motion and arithmetic retain precision. A fallback can retain wider images. Capture scene extent, aspect, jitter sequence, vector validity and output extent.
9. **Frame Gen.** depends on eligible presentation with an active upscaler. The native Windows/Linux route uses optical flow and interpolation on the existing renderer device. It needs independent queues, compatible subgroups and formats, SDR and enough swapchain images. Cuts, incomplete coverage or inability to get a paired image can skip generation. A Windows signed-provider path exists with documented format-validation concerns. Do not infer that every backend and mode has identical support.
10. The F2 counter belongs to bFoundry. It shows `X.X` for the measured game rate. `X.X (FG Y.Y)` adds measured total presentation activity only when extra frames are actually being presented during the interval. The original near-equal FG readout was a reason to check real extra presentations. Distinguish requests, successful presentations and physical display cadence. Check a normal run, menu, a cut, low-rate cap, an unsupported mode and the return to gameplay. The small corner display saves its toggle.

## Game runtime and tools

### bFoundry, settings and the native UI

The project in [packages/bFoundry](packages/bFoundry) is a separate repository. Read [front-end coverage](packages/bFoundry/docs/page-coverage.md), [page events and options](packages/bFoundry/docs/front-end-pages.md), [native scenes](packages/bFoundry/docs/ui-scenes.md), [Apt](packages/bFoundry/docs/apt.md), [movie keys](packages/bFoundry/docs/apt-movies.md) and [the prop pool study](packages/bFoundry/docs/prop-pools.md). These are the bridge between what appears on screen and the original title structures. Distinguish a movie on disc, a page actually loaded and the native scene replacing it.

- `src/Module.cpp` and `src/Runtime.cpp` are useful entry points. `src/Features.cpp` registers title-aware behavior and settings. Check `include/foundry` for the public API. `src/mods` owns discovery, preferences, version selection, manifest parsing, dependency order, import and lifecycle. Keep hooks scoped to the owning mod, preserve chaining and release checks, and use the registered title-thread callbacks for state changes.
- The 14 December work covers title and pause screens, profile slots, the full name keyboard, Operator Profile, Mission Select and map movement, both difficulty flows, mission reports and rewards, objectives, failure and completion, legal and film events, storage prompts, controller disconnects and credits return. It also covered menu sound from the active bank, locator ticks, fades, photo and score timing, mouse gestures and controller focus, localization and European fonts. `page-coverage.md` identifies remaining native versus Apt cases. A menu opening once is only a smoke test.
- Test title and pause versions of a changed control. Enter by keyboard, mouse and controller. Change UI scale through the largest pause scale, including 125%. Check 4:3 and widescreen, long help, inactive rows, scrolling, Settings, Confirm, Back, defaults, changing a value separately from its enable switch, hover after focus changes and leaving/reopening. The bottom of the option description stays just above the prompts. Longer descriptions grow upward. The game font and localized labels matter. A fully unavailable menu can have no focused row.
- The shared settings catalog is also used in F7 and through the client. Learn indices from the current page's returned rows. The Mods browser can show choices and staged imports before native code loads. Preferred version, loaded version and a pending restart can be different. Describe the exact state observed when reporting a failure.
- Generated caches and ordinary configuration have different owners. bFoundry settings live in `mods/data/bfoundry/settings.json`. bGraphics and bAudio store their own settings and assets below their data roots. Changing the global options UI does not justify putting per-mod cache state in the runner context.

### How a mod contributes F7 pages

See [DebugTab.hpp](packages/bFoundry/include/foundry/ui/debug/DebugTab.hpp) and the [extension example](packages/bFoundry/docs/debug-overlay.md). The object lifetime is the registration, from mod startup to shutdown on the title thread. The workspace stores IDs and copies visible data. Each page supplies a notice and rows. A path is the sequence of stable subtab keys. Each row needs an ID unique in its parent. Kinds are `Subtab`, `Action`, `Adjust` and `Info`. `Describe` returns a page snapshot. `Change` should validate the path and key against current state before acting. A reordered list can put another object at the old index.

bGraphics' light editor uses these capabilities for its four groups. Unit-owned editable data, renderer consumption and asynchronous save/load have distinct lifetimes. Reset stale selections on a unit change. Do not hold a title pointer across streaming or wait for disk in a draw callback. A real-time preview should be visible on the next eligible capture. If a new frame shows old light, inspect the edited data, the revision issued to the renderer, active slot, source list, invalidated bounds and presentation order.

### Sound Setup persistence

`packages/bFoundry/src/Features.cpp::RestoreVolumes` and `src/ui/options/GameOptions.cpp` in that repo implement the correction in `6dd9f83`. The original autosave path copied both live gains over the prior options before comparing them. A slider-only change could fail to trigger profile storage. bFoundry keeps `audio.sfx_volume` and `audio.music_volume` as integer percentages. Unset or −1 follows the profile. Zero is a valid mute. Verified front-end initialization and profile-load sites restore specified gains before the game builds sliders and sends audio settings. Unsupported code sites must be treated as a compatibility issue.

Use a disposable profile and set two visibly different values. Inspect Sound Setup, close the page, reload the profile, enter a mission, inspect the pause page, exit normally, restart the identical data tree and inspect both values again. Repeat with explicit zero and with an unset preference. Compare audible output with bAudio off and on. Test title settings, host output and any desktop mixer independently. A controller reporting a saved selection does not establish the gain that reached the mixer.

### Physics, capture and replay

[Physics timing](packages/bFoundry/docs/physics-timing.md) is the detailed engineering record. Start with `src/fixes/amd64/ConstraintSolver.cpp`, `ContactPreparation.cpp` and `src/debug/SolverReplay.cpp` in bFoundry. The game still supplies world state, contacts, poses, scripts and object lifetimes. The native work covers identified preparation, solve and integration paths. `--console-timing` bypasses the runtime timing fixes and the native solver, which makes it an important control.

1. Early traces compared the simulation at console timing, 120 FPS and uncapped, including the original behavior observed in xemu. Some limb reversals already occurred in the original. Contact duplication was also present in retail timing. Removing duplicates alone could increase rebound. Comparing only two final poses obscures the first divergent term.
2. One handoff had 62.89 mm overlap and a 224.74 mm anchor gap. Both mattered before the new solver saw the pose. The replay control isolated 13 linked bodies, 38 contacts and 12 joints with ten passes. Converting a fixed positional error into physical velocity at higher frame rates can inject energy. The retained work separates positional recovery from momentum, accounts for the retail interval, handles folded hinge/swing limits over finite rotations and samples sleep on the rest check's clock.
3. The fixed-step trial `48278ab` was **reverted by `18cf2ff`**. At 120 FPS on Checkerboard 60 of 79 steady intervals repeated the player position while the interpolated display camera advanced. The first-person origin separated by up to 10.05 cm in that sample. With per-frame dynamics the player and camera advanced together in all 81 recorded steady intervals and in 5,278 uncapped intervals. Median walking speed was 4.499 m/s. The first-person difference stayed within 1.55 cm. Tivliz had the same mismatch. Revisit all player, camera, actor and foreground presentation paths together if this is ever reconsidered.
4. Keep separate cases for an uninterrupted wall, an angled seam, upper stair edge, contacts during animation handoff and sleeping on a flat surface. Compare desired displacement, hit normal, remaining distance and tangent. An offline replay deliberately keeps some inputs invariant. Always finish with a live moving case.

**Recording a solver event.** In the disposable session arm the full capture just before the event. The 240-step history and one-shot full input are different resources. Wait for a matching update and inspect the returned payload. If no set reaches 12 joints use a threshold appropriate to the case. The ID 32 below belongs only to the historical control.

```bash
python3 -B tools/debug-client.py --port "$PORT" record enabled=true capture=true min_joints=12
# Trigger the test animation in the isolated instance, then inspect the state.
python3 -B tools/debug-client.py --port "$PORT" physics
python3 -B tools/debug-client.py --port "$PORT" physics capture=true >"$TAKE/solver.json"
python3 -B tools/debug-client.py --port "$PORT" record enabled=false
```

With a matching [isolated build](#build-and-package-checks), use `bPhysics` on the saved data. Omit the island/body options until the capture tells you the right component. Preserve original contact order and distinguish a one-step comparison from iterating a frozen input 10,000 times.

```bash
cmake --build "$LAB/runner" --parallel "$jobs" --target bPhysics
"$LAB/runner/bin/bPhysics" "$TAKE/solver.json"
# Only for a captured component which really contains body 32
"$LAB/runner/bin/bPhysics" "$TAKE/solver.json" --island=32 --body=32 --hz=30,60,120,240 --steps=10000 --every=100
```

## Audio and offline generation

### The earlier music investigation

The local deliverable is `$HOME/Documents/BLACK Music Trace/Gulag Gauntlet.md`, accompanied by `Triggers.csv`, `Locations.csv`, `SongRec.csv` and `Drop.png`. These are private development artifacts outside the repo. The scan documented 35 bank entries with 26 distinct compressed payloads, 18,222 script records across 42 units and matching music bank/script content in the two discs surveyed. The five matching bank cues have five trigger rows and 13 sample matches in the CSV. This was a static analysis of available requests. A live cue may be delayed, interrupted, suppressed or faded by the current music state.

| Level and unit | Zero-based slot | Event and route in the game script | Length | Approximate album offset |
| --- | ---: | --- | ---: | ---: |
| Spetriniv U1 | 1 | Volume 733 to event 734, roughly 9.25 m forward from spawn | 54.955 s, looping | 0:17.08 |
| Spetriniv U1 | 0 | Event 565 through single-use gate 627, first of volume 168 or counter 626 and timer 649 | 92.957 s | 1:09.74 |
| Spetriniv U5 | 5 | Volume 21 directly to event 427 | 80.001 s | 3:24.21 |
| Spetriniv U5 | 6 | Actor 109 leaves the alive state, event 428 | 26.200 s | 2:05.36 |
| Treneska U1 | 0 | Actor 574 leaves the alive state, event 1134 | 16.752 s | 0:00.70 |

The high sustained chord around **3:36** is in **Spetriniv U5, slot 5**. Volume 21 is centered at `(66.246, −23.270, −173.301)` with half-extents `(12, 1, .5)`, yaw 268.936°. The music link and the actor link are parallel. Slot 5 starts at `0x8B0000` of `levels/level_08/Music.bks`, length `0x2E8000` bytes at 32,066 Hz. The sample at cue 12.000 s aligned with album 3:36.209. The original analysis measured the dip at 12.075 s and rise at 12.240 s. The chord is inside the recording. No additional script signal is needed for that change.

The opening similarity has evidence in the bank edits. Around cue 0:53 slot 5 correlates strongly with slot 1 around 0:28.38, after earlier matching later in the album. Do not extrapolate one alignment across edits. The short slot 2 loop in U1 remained unresolved. U7 event 572 selected slot 7, identified separately as Bunker Buster. To extend this analysis use the recorded bank offsets, script links and cue times. Check a live request and mixer start separately. Keep audio and source extracts out of Git.

### Where 48 kHz playback lives

Read [bAudio 0.3.2](https://github.com/raonygamer/bAudio/tree/c361df9f674d8a59d887e9dd6de582d32df4266c), [the mixer's public contract](include/runner/apu/Mixer.hpp) and bRunner `9ad87b8` together. The desire to avoid editing the host for every effect led to one reusable per-voice hook. The native mixer still owns game playback. There is no need to repurpose each guest buffer as a 48 kHz allocation.

1. The title continues filling and consuming its own buffers. XDK DirectSound is replaced inside bRunner. The APU-style mixer runs with audio output, keeps source cursors and looping, applies pitch, filters, spatial routing, mix bins, volume and effects. Stream callbacks go through the title's DirectSound work path. Without a physical output device the mix clock must still advance.
2. A single optional `runner::apu::VoiceSource` can be attached through `Mixer::SetVoiceSource(expected,replacement)`. `Playback` claims an empty slot, starts its reader and relinquishes ownership if creation fails. Shutdown detaches the provider, requests stop and wakes its loader. Never silently replace a different source. A returned span is valid until the next call. A short block or empty span lets original playback fill the remainder.
3. `RenderVoice` runs under the mixer lock on the audio thread. Keep it bounded and free of blocking I/O, allocation and model inference. The method receives a read-only voice, requested frame count and a pitch-aware source step. bAudio currently matches **mono PCM16** buffer voices with correct block alignment, a valid region, nonzero page-multiple length and valid cursor. Packet streams and unrelated movie or loose sound paths remain with the mixer.
4. `include/audio/XAS.hpp` uses 16 KiB compressed channel pages, each with 862 19-byte blocks of 32 frames, or **27,584** samples. Two predictor words per block identify the same content before and after decode. The low bits are masked and the result folded into a 64-bit signature. Silent or near-identical predictor sequences can be ambiguous. A page signature is less specific than a global bank, cue and exact play offset.
5. The loader uses up to 64 channel pages. For a double buffer it can request the opposite half in advance. It validates the rate and payload length. A page carries the original source rate and signed PCM16 data at 48 kHz, with one extra interpolation sample. `(cursor − pageStart) × 48000 / sourceRate` selects the fractional position. Interpolate within the current page, honor original loop boundaries and advance the title clock normally. A miss yields original audio. Generated edges blend into the source over about 5 ms.
6. The title timeline and buffer content remain essential. A generation job does not have to be active to use existing pages. A bank listed as generated can still include sounds that never enter a recognized buffer. `HD Channel Time` counts replaced channel duration. A stereo pair can add about two seconds per second heard. A zero counter can mean no match, no cache, disabled playback or an unsupported layout. Confirm the source and recipe before changing the hook.

### Apollo and the optional AudioSR path

The first prototype depended on a separate generation environment. The current native package includes a worker and Apollo, using the pinned audio.cpp/ggml runtime. End users need neither Python nor a local PyTorch installation to run this generation path. AudioSR Basic is optional and downloaded explicitly. Device Auto can use Vulkan. CPU is available for machines or jobs where that path is unavailable. A native worker can still be slow. GPU contention, host decoding, transfers, model initialization, cache hits and disk writes all matter.

| Item | Local evidence | Scope |
| --- | --- | --- |
| Apollo F32 GGUF | 66,398,592 bytes in the installed Linux package | About 63.3 MiB of weights and conversion data. Bundled. |
| AudioSR Basic F32 GGUF | `ModelDownload::Size` is 6,177,855,616 bytes | About 5.75 GiB, separate download with size and SHA-256 checks. |
| Both files | 6,244,254,208 bytes | About 5.82 GiB. This excludes the worker, runtime libraries, working memory and generated audio. |

See `../bAudio/assets/licenses/Models.txt` and included notices. They identify Apollo under CC BY-SA 4.0, AudioSR Basic under Apache 2.0, and the GGUF conversion revision `d10b30545a7488e023baf7e34833c26a431734d7`. These records concern the models. Keep game-derived audio, textures and local analysis material out of the repository.

- **Sound Setup → Audio Upscaler → Advanced.** Accept the warning, select **Apollo** and a small **Music** job before considering a wider set. Other selections cover ambience, speech, other streams and all banks. The optional **AudioSR** child page has a download, cancel/resume and model controls. Cancel retains partial data. Delete Model is separate from deleting generated content. Imported completed audio can play without the optional model locally installed.
- **Restoration.** `src/BankDirectory.cpp` and `src/inference/Bank.cpp` inspect BKS banks with companion SSH or embedded LevelDat tables. `Generation.cpp` coordinates the work and `src/inference/Worker.cpp` runs it. `Restoration.cpp` groups compatible work. The Vulkan path uses half-precision weights and the CPU fallback retains original precision. Apollo processes independent cues, with up to ten seconds of continuous material including context. Skip already generated groups and trim digital silence.
- **Bandwidth extension.** For source rates below 44.1 kHz the optional model can estimate a missing high band from mono. A high-pass stage and local gain limit mix that band into the restored channels. AudioSR pads to multiples of 5.12 seconds at 48 kHz. Packing short clips of like format into a window with discarded edge context reduces repeated work. The sampler still has 20 steps. Listen for unwanted sibilance, tonal shifts, synthesized sound in quiet gaps, stereo collapse and shared context at cue seams.
- **Progress.** The old bank counter could appear idle on a very long bank. Progress now counts source pages across the selection, including cache hits, and shows the current bank's progress. A stereo pair counts once for workload. ETA uses new audio duration and recent elapsed time. A cached pass can advance the bar without training the estimator. Look at `mods/data/baudio/job/generation.log` and whether completed files grow before declaring a stall. Stop cooperatively, verify the owned worker exited and resume against the same recipe.

**Archived short-job timings.** Local files `../bAudio/out/opt/paired.py` and `{baseline4,new4}-{apollo,both}.log` record the sequence below. The harness selects Auto and polls for the worker to consume a submitted job. Warmup used one front-end music pair, speech used the first eight entries of a reduced speech table and the music slice used 20 stereo page groups. The final speech job was repeated against its populated cache. Times are seconds for the specific requests. These are neither current benchmarks nor estimates for all banks.

| Request | Apollo before → after | Apollo + AudioSR before → after | Cumulative output channel pages |
| --- | ---: | ---: | ---: |
| Warmup | .637 → .564 | 8.629 → 6.419 | 2 |
| Speech | 2.605 → 1.736 | 51.981 → 14.811 | 14 |
| Music | 5.339 → 4.136 | 34.264 → 27.347 | 54 |
| Same speech again | .051 → .051 | .051 → .051 | 54 |

Do not reuse the original benchmark directories or their links into the shared model cache as writable test targets. For a new measurement isolate the job, control cold versus warm page state, identify the actual worker backend and record contention. A fast second pass can be entirely explained by already completed pages.

### Texture generation and shared preset handling

- Open **Display → Graphics → Texture Upscaler**. **Use Upscaled Textures**, **Import Preset** and **Presets** remain accessible without visiting **Advanced**. The audio page follows the same split. The first visit to each Advanced page explains the work, resource use and possible hours of processing. **I UNDERSTAND** acknowledges that warning. Generation is restricted to Windows and Linux. Importing existing work is the intended everyday workflow.
- bGraphics uses ncnn for explicit offline Real-ESRGAN jobs. Start with **Fast / 2×** on a small selection when estimating runtime. General uses a 4× source model with reduction for intermediate sizes. Anime and eight-pass self-ensemble have different cost and content tradeoffs. Avoid turning them on during performance tests. Guard alpha coverage, color and small text at distant mip levels. Compare a fence or grass texture at more than one distance.
- The texture store is `mods/data/bgraphics/textures/<profile>/<16-hex-key>.dds`. The recipe name encodes `v1-{Network}-{Scale}x-{Augment}-{FullMips}-{Colour}-{Passes}-{Mask}-{MaskPasses}-{Alpha}[-bc7-{Quality}]`. Expect BC7 where supported or BGRA8. A changed recipe is a different cache. Completed entries can be reused after an interruption. Turning off replacement leaves the generated data intact.
- Start with `src/Settings.cpp`, `src/TextureSource.cpp` and `src/Streaming.cpp` in bGraphics. Trace offline work through `src/upscale/Generation.cpp`, `Cache.cpp`, `Engine.cpp`, `ImageOps.cpp` and `Compression.cpp`. Keep source selection, tiled inference, image treatment, encoding and background loading outside the synchronous draw path. When a replacement looks wrong, compare the source key and recipe, the DDS with its alpha and mip chain, the selected resource and finally the rendered material.
- **Advanced → Export Cache** writes the selected cache folder as a ZIP under the mod's `exports` folder. bFoundry's `src/mods/CachePresets.cpp` handles the asynchronous ZIP64 work for both mods. An import is staged, limited by available space and a 64 GiB ceiling. Check the recipe name, completed entries, `.imported` marker and resulting Presets row. The display name comes from the cache directory. Nothing is uploaded automatically.
- `include/foundry/mods/GenerationTime.hpp` estimates remaining time over a rolling minute. Startup and idle intervals can distort a simple elapsed-time extrapolation. The meaningful units are missing pixel work for textures and remaining audio duration for sound. Check the page count inside a long bank before diagnosing a stall.
- In a disposable profile test an empty selection, a cold run, cancellation, restart, repeat with existing results, export and a clean import into a second profile. Compare content and playback after relaunch. Test malformed input and interrupted imports without risking an existing cache. Use the double confirmation within four seconds for deletion only on the disposable copy. Check exports remain available. Never distribute the user's game content as part of a build.

## Build and package checks

### Isolated builds for a future session

Use the version table above and the matching recursive submodules. Inspect `git status --short` and `git submodule status --recursive` first. The current sibling graphics worktree contains the rejected query increase. For reference playback use the verified installed package copy. Only rebuild the reference from clean pinned source. A cached `RUNNER_MODS_DIR` can point straight at the user's live mods directory. Start with a fresh build tree and inspect its cache before compiling.

Run from bRunner on Linux with the project prerequisites from each pinned README. The separate builds target one runner SDK. Keep the ncnn and glslang submodules at their recorded revisions. Use the project shader tools and compiler presets. For audio verify the SDK and model sources selected by CMake. Keep any downloaded assets in the staging area. The following examples are for later use.

```bash
set -euo pipefail
ROOT="$PWD"
LAB=$(mktemp -d)
jobs=$(( $(nproc) * 4 / 5 ))
(( jobs >= 1 )) || jobs=1
unset RUNNER_MODS_DIR RUNNER_TEST_WINDOW RUNNER_TEST_GPU DISPLAY WAYLAND_DISPLAY
export SDL_VIDEO_DRIVER=dummy SDL_AUDIO_DRIVER=dummy
cmake --preset linux-release -B "$LAB/runner" -DRUNNER_MODS_DIR="$LAB/runner/mods" -DBRUNNER_BUILD_RUNTIME=ON -DBRUNNER_BUILD_TESTS=ON
grep -F "RUNNER_MODS_DIR:PATH=$LAB/runner/mods" "$LAB/runner/CMakeCache.txt"
cmake --build "$LAB/runner" --parallel "$jobs"
ctest --test-dir "$LAB/runner" --timeout 100 --output-on-failure
```

Set `GFX` to a clean absolute bGraphics source path at the reference commit. The guard below intentionally stops on the existing experimental checkout. Use the installed package copy for a capture if clean source is unavailable. Preserve all local work.

```bash
: "${GFX:?Supply clean 0.26.19 sources}"
(
    cd "$GFX"
    test "$(git rev-parse HEAD)" = 21a0749db91d58f62af47e6cb9122ef51cd85166
    test -z "$(git status --porcelain --untracked-files=all)"
    cmake --preset linux-release -B "$LAB/graphics" -DBRUNNER_SOURCE_DIR="$ROOT" -DRUNNER_MODS_DIR="$LAB/graphics/mods" -DBGRAPHICS_BUILD_TESTS=ON
    cmake --build "$LAB/graphics" --parallel "$jobs"
    ctest --test-dir "$LAB/graphics" --timeout 100 --output-on-failure -R '^graphics-'
    python3 -B -m unittest discover -s tools/lighting -p 'test_*.py'
)
(
    cd "$ROOT/../bAudio"
    cmake --preset linux-release -B "$LAB/audio" -DBRUNNER_SOURCE_DIR="$ROOT" -DRUNNER_MODS_DIR="$LAB/audio/mods"
    cmake --build "$LAB/audio" --parallel "$jobs"
    ctest --test-dir "$LAB/audio" --timeout 100 --output-on-failure -R '^audio-'
)
```

Check staged `mod.json` files, native libraries, shader assets and relative paths under the corresponding `mods` directories. Confirm the manifest ID, version, runtime flag, native API and dependency range. Use a single matching runtime and one enabled copy per mod in a separate profile. Restart the disposable process after native library changes and check its startup log. A successful compile alone cannot identify which library a running process uses.

### Verification at this handoff

| Check | Observed result | Scope |
| --- | --- | --- |
| bRunner and bFoundry CTest | 6 passed | Existing Linux release test executables, default non-window and non-GPU paths |
| bGraphics CTest | 8 passed | Existing local build tree with experimental work. No gameplay approval for that prototype. |
| bAudio CTest | 3 passed | Existing Linux test executables |
| bGraphics lighting Python tests | 18 passed | Test logic, data and tools |
| Installed 0.26.19 SPIR-V | 172 passed | `spirv-val --target-env vulkan1.1spv1.4 --scalar-block-layout` on each installed module |
| Saved native and FSR 3 suites | 53/53 each | Six campaign units, reused captures |
| Indexed movement recordings | 69 decoded | 4,909 frames by container metadata. See [evidence](#evidence-and-performance). |

These are offline checks. No fresh game launch, Windows test, GPU timing, opt-in presentation test or new render of all 42 units was performed for this handoff. Use the [headless setup](#headless-testing) for any opt-in window or GPU run. Keep the two opt-in flags unset for the regular CLI tests.

## Open work and acceptance

1. **Keep the long RT investigation paused until requested.** The requested default is FULL. Preserve CACHED as a selectable option. For future default verification test a fresh profile, a profile missing the key and one saved at each of 0, 1 and 2. A fresh release profile currently selecting CACHED is explained by the registered setting.
2. **Tivliz U5 is the fixture test.** Recover the geometry measurements from the local experiment. Retain the 0.26.19 budget of two direct shadow queries per eligible paired fixture. Reject striping, a point-like center, doubled energy, loss of occlusion and visible stepping under movement. Check the underside, ends, wall, ceiling, stairs and intervening objects. **DON'T INCREASE UNLESS EXTREMELY NECESSARY AND ASK FIRST.**
3. **Continue the campaign in sequence.** Recheck Veblensk and Treneska after shared changes. Naszran Town is next for new coverage. Work through the [campaign ledger](#campaign-ledger) to Spetriniv. Pair original lighting and RT at the same pose, verify source state and include native movement before FSR. Preserve Veblensk 30°/35° and the existing map-derived Tivliz direction. Use measured physical inputs for scattering. Keep the darker evening character of Tivliz.
4. **Check actual game state.** Pan past the Treneska barrel, cross a fire beam, rotate away from a caster, approach a wire fence, cross an automatic unit transition, change level from the menu, and compare intact versus broken fixtures. Keep nearby receivers visible. Check persistence, stale shadows, a hard end to the beam, dark frames, leakage and the first frame after history resets.
5. **Check material and geometry separation.** Test thin cutouts, distant shadows, grass and rubble, reflective and matte props, tinted glass, hands and animated foreground materials, both sides of a moving reflection, and a light behind an occluder. Inspect source data, the acceleration structures and raw passes before adjusting filters. Preserve shadow interiors and use only subtle boundary softening.
6. **Check cost at the failing pose.** Repeat the same camera path with warm pipelines, isolated settings and the same render scale. Report frame-time distribution, individual pass timings, actual ray counts and geometry updates. Include spikes and their frame numbers. A change in average FPS alone cannot establish a fix.

For each result record the source revision and package hash, level/unit, eye and angles, movement path and time base, loaded settings, original-lighting state, d0 and isolated pass captures, scene and light counts, first bad frame, timings, test result and remaining uncertainty. Keep a failing clip with its matching good reference. Label each unit as untested, observed, reproduced or verified according to evidence. Do not turn a six-unit archive pass into a campaign-wide sign-off.

## Commit index

The entries below reproduce the Git subjects in each repository, oldest first within that repository. The dates are local to São Paulo. Use the repository paths in [snapshot and provenance](#snapshot-and-provenance) with `git -C <path> show --stat <hash>` or `git -C <path> show <hash>` to inspect a change and its original credits. Historical subjects can refer to decisions superseded later in this document.

<details>
<summary>bRunner · 125 commits</summary>

```text
2026-12-13  2cec786  Pack inline vertex inputs one run at a time
2026-12-13  d2e7f90  Bump bFoundry for collision decoding and glyph expansion
2026-12-13  b29affe  Use the tested bJIT dispatch and Magnum changes
2026-12-13  9ec863d  Align bRunner with the renamed kernel and runtime interfaces
2026-12-13  5446ca1  Document host services and runtime startup contracts
2026-12-13  dbda287  Document XDK input and audio bindings and guest layouts
2026-12-13  eea1958  Document mixer ownership, gain routing and DSP state
2026-12-13  45bc910  Use the bJIT hook context with guest floating-point control
2026-12-13  acb7847  Pin the verified bFoundry gamma ramp optimization and API documentation
2026-12-13  b101b90  Document XDK drawing, device state and shader translation
2026-12-13  a07bbca  Document platform ownership and the portable renderer
2026-12-13  9faf99b  Document Vulkan rendering, frame resources and pipeline compilation
2026-12-13  3d978ec  Describe NV2A state, recorded commands and producer waits
2026-12-13  8acf744  Document NV2A command decoding, cache invalidation and draw assembly
2026-12-13  b5b8b8c  Pin documented runtime and bJIT hook contracts
2026-12-13  958a398  Check runner and optional runtime documentation with CTest
2026-12-13  ebbc911  Reuse NV2A vertex program storage across programmable draws
2026-12-13  e550ec3  Pin bJIT with faster write tracking for repeated memory checks
2026-12-13  81d823c  Report the CPU-bound frame rate at the Spetriniv Gulag spawn
2026-12-13  bde34ae  Use the target extent directly for full surface clips
2026-12-13  dae80b8  Skip render target scans outside the cached address range
2026-12-13  b98c66c  Align bRunner and bKRNL on the tested bJIT floating-state fix
2026-12-13  e9dd75c  Use the same bJIT Windows stack handling in the runner and kernel
2026-12-13  490d4ef  Use the full-screen bFoundry debugger panel and record the debugger plan
2026-12-13  1e53e37  Expose bJIT instruction debugging through --debugger
2026-12-13  7712428  Keep the window and renderer interactive during instruction stops
2026-12-13  c460fb4  Connect the CPU panel to checked memory and translation snapshots
2026-12-13  4bf2a8b  Pair the F7 translation controls with their bJIT registrations
2026-12-13  fb3041a  Include bFoundry host thread graphs and title heap measurements
2026-12-13  7c8f478  Include the bFoundry solver recorder and joint view
2026-12-13  2e16f33  Update bFoundry for in-mission character creation
2026-12-13  994ab3e  Keep the last completed frame behind debugger tools
2026-12-13  57d2172  Update bFoundry with scene editing and physics overlays
2026-12-13  4d67f77  Drive the bFoundry debugger from an authenticated local client
2026-12-13  3b774d8  Support depth-tested runtime geometry and disc reads for bFoundry
2026-12-13  8195dee  Update bFoundry for angled scene fixtures and physics timing tests
2026-12-13  6684f0e  Update bFoundry with verified physics solver traces
2026-12-13  6ae223b  Update bFoundry with the ragdoll joint and contact investigation
2026-12-13  7fec1ae  Update bFoundry with the xemu ragdoll comparison
2026-12-13  b6deff5  Update bFoundry with the ragdoll rebound trace
2026-12-13  4de6ee6  Update bFoundry with the two-contact ragdoll reproduction
2026-12-13  0b5ba5c  Update bFoundry and enable its physics tests with the runner suite
2026-12-13  11fa43b  Update bFoundry with native rigid body integration
2026-12-13  b7775ac  Update bFoundry with native contact preparation
2026-12-13  81fdf9a  Update bFoundry with native joint preparation
2026-12-13  4ae69c0  Update bFoundry with contact generation measurements
2026-12-13  5ef7d6d  Update bFoundry with one-shot physics capture and reference data
2026-12-13  9808e30  Update bFoundry with offline physics replay and solver measurements
2026-12-13  882496a  Update bFoundry to preserve the original joint gap at 30 Hz
2026-12-13  9626982  Update bFoundry to separate joint and contact correction from motion
2026-12-13  81309f9  Update bFoundry with finite rotation limits for folded joints
2026-12-13  371b49f  Update bFoundry to sample motion on the sleep counter clock
2026-12-13  f8d8da0  Update bFoundry for fixed physics timing and smooth presentation
2026-12-13  7c09b83  Use bFoundry with per-frame physics and camera motion
2026-12-14  82084a3  Use bFoundry with display-relative menu frames
2026-12-14  3342ecf  Use bFoundry with European font and language support
2026-12-14  04e622b  Use bFoundry with native options pages and mod catalog events
2026-12-14  dc5e8d9  Update bFoundry to the fullscreen Mods browser and mod ABI 58
2026-12-14  36e5c70  Update bFoundry for native menu mouse support and Mods layout
2026-12-14  c8d7e99  Update bFoundry for the tighter Mods layout
2026-12-14  abe7307  Update bFoundry for the revised Mods header and footer spacing
2026-12-14  ebe7716  Update bFoundry for native Pause and Objectives Status pages
2026-12-14  54878ca  Update bFoundry for pause and options sounds
2026-12-14  ac05eed  Update bFoundry for native Operator Profile and menu events
2026-12-14  d16de2b  Update bFoundry for the native difficulty menu and mod previews
2026-12-14  8f00134  Update bFoundry for the native campaign map
2026-12-14  694a485  Update bFoundry for consistent profile and campaign spacing
2026-12-14  e99b8fc  Update bFoundry for mission announcements and shared warnings
2026-12-14  977b459  Update bFoundry for native storage prompts and profile selection
2026-12-14  3809118  Update bFoundry for the native profile keyboard
2026-12-14  93d3af2  Update bFoundry for native mission reports and reward routing
2026-12-14  a66e933  Update bFoundry for the separate difficulty setting
2026-12-14  e5538d3  Update bFoundry for native film controls and legal notice
2026-12-14  4b56c1a  Update bFoundry for load briefings and controller disconnect notices
2026-12-14  27b3318  Update bFoundry for the Xbox credits return and start prompt events
2026-12-14  f256553  Update bJIT for inspection of translated code
2026-12-14  58ff41c  Update bFoundry for function search and translation inspection
2026-12-14  10b7d02  Update bJIT and bFoundry for the linked function browser and on-demand diffs
2026-12-14  8c5d5c2  Update bFoundry for Mission Select animation timing
2026-12-14  7ec927f  Update bFoundry for native mission report and banner timing
2026-12-14  a9f8815  Queue two translation reviews from the linked disassembly
2026-12-14  326f461  Update bFoundry for the Mission Select corner ticks
2026-12-14  b8eeb04  Use aligned store marks and stack reuse in the Linux runner
2026-12-14  87fa245  Expose mounted disc files and asynchronous texture overrides to mods
2026-12-14  38aff7a  Allow compressed texture uploads and capability-limited anisotropic sampling
2026-12-14  a28345a  Pin bFoundry with shared settings contributions and progress bars
2026-12-14  16e70ab  Pin bFoundry with the display queue layout
2026-12-14  e0fba00  Use bFoundry's native paused display preview
2026-12-14  3e54606  Support independent scene and interface sample counts
2026-12-14  66f1a09  Offer the resolved scene before the first interface draw
2026-12-14  61a1b0b  Use the revised two-column option pages
2026-12-14  3c28c16  Expose ordered pass markers and optional Vulkan ray queries
2026-12-14  13d2c2d  Use bFoundry with empty selection for disabled menus
2026-12-14  348403e  Keep the paused display preview steady across pages
2026-12-14  695cc40  Offer the scene stretch to temporal filters before drawing the interface
2026-12-14  3a07149  Round fitted presentation and interface dimensions together
2026-12-14  64a23f3  Track the world sample on each render pass
2026-12-14  171f9e9  Negotiate Vulkan 1.2 for devices supporting SPIR-V 1.5 compute passes
2026-12-14  84dc0a3  Update bFoundry for device-dependent menu choices
2026-12-14  51d1273  Offer separate Vulkan presentation queues to pass observers
2026-12-14  9ea1173  Honor the presentation provider’s image layout and expose compute derivatives
2026-12-14  21dedf6  Expose scene draw state at recording and stencil reads at playback
2026-12-14  c0d6d9c  Expose a read-only Vulkan pass for presentation observers
2026-12-14  d387226  Let scene observers consume recording markers without splitting a pass
2026-12-14  aab27cb  Reuse grouped attachment reads within Vulkan passes
2026-12-14  c6cd30d  Update bFoundry for switchable value controls
2026-12-14  5d82651  Reserve playback resource identities without allocating storage
2026-12-14  c9f806d  Submit pending Vulkan references before removing a pass observer
2026-12-14  585769b  Expose active XDK lights and sampled texture fingerprints
2026-12-15  8fbe4d5  Update bFoundry with the late world draw list
2026-12-15  dba9e8e  Render the full fitted picture width at the requested scene height
2026-12-15  d7bda1e  Update bFoundry for contextual graphics help
2026-12-15  52c2ed2  Let Vulkan observers overlap host-fed compute with earlier drawing
2026-12-15  8ec5174  Bump bRunner to 0.1.439 and bundle bFoundry 5.0.280
2026-12-15  0bffda4  Set bRunner to 1.0.439 and bundle bFoundry 1.1.280
2026-12-15  5bdb654  Use bFoundry with measured option descriptions
2026-12-15  094a699  Pick up the pause menu help fix at 125 percent scale
2026-12-15  8f37519  Use bottom-aligned bFoundry option help
2026-12-16  9ad87b8  Allow native per-voice sample sources before filtering and spatial mixing
2026-12-16  2fa68b6  Update bFoundry for shared cache preset controls
2026-12-16  9bc1e21  Track bFoundry cache preset documentation fixes
2026-12-16  3a26d34  Track bFoundry 1.1.282 for persistent Sound Setup volumes and cache timing
2026-12-16  f3642a2  Track bFoundry 1.1.283 for advanced upscaler controls
2026-12-16  d06122b  Track bFoundry 1.1.284 for the F2 frame counter and frame generation reporting
2026-12-16  46d7047  Update bFoundry for native mod debug tabs and subtabs
```

</details>

<details>
<summary>bFoundry · 99 commits</summary>

```text
2026-12-13  5c6e953  Unpack collision mesh coordinates together with SSE2
2026-12-13  cc430ae  Reuse the last verified glyph cell within a 2D batch
2026-12-13  327ee54  Align bFoundry and its mod API with the C++ conventions
2026-12-13  fe5f1c5  Document the display layout, title symbols and rule ownership
2026-12-13  281fda5  Document title structures, Apt objects and release-specific code checks
2026-12-13  be55656  Describe timing fixes, presentation hooks and translation contracts
2026-12-13  0b291d0  Document UI layout, actions, pages and scene lifetimes
2026-12-13  b991388  Reuse unchanged title gamma ramps before the device comparison
2026-12-13  33bd188  Fix typed symbol hooks and document hook chaining
2026-12-13  a3fed60  Describe input, display, localization, cinematic and font behavior
2026-12-13  a2a5d9f  Document runtime ownership, guest types and mod lifecycle
2026-12-13  5c01475  Check the runtime API reference and describe typed hooks and rule controls
2026-12-13  795548a  Make contour cursor initialization explicit
2026-12-13  9e2f81e  Keep modal pointer ownership independent of camera and pad sampling
2026-12-13  13fbee6  Open F7 across the screen and expose shared settings and title commands
2026-12-13  58a2627  Draw the instruction inspector independently of guest execution
2026-12-13  14b17cc  Inspect guest stack words, watches, symbols and translations in F7
2026-12-13  edcaeca  Control translation stages, rules and managed mod hooks from F7
2026-12-13  fcbe4e1  Measure the title process heap from its segment counters and allocation list
2026-12-13  f511298  Share host and guest counters between F7 and the paused inspector
2026-12-13  f4ee58b  Capture contact points and linked bodies before the solver rewrites them
2026-12-13  5624048  Place independent mission enemies from F7 or a mod
2026-12-13  16b5dab  Use the short navigation click when switching debug tabs
2026-12-13  84960b6  Open F7 tools in movable, dockable windows over gameplay
2026-12-13  8487dca  Build a repeatable collision scene with title-owned rigid bodies
2026-12-13  0fa2cbc  Keep the title thread role internal to bFoundry
2026-12-13  cb794a2  Share campaign order and movie names with debug clients
2026-12-13  324982f  Serve opt-in loopback debugging across guest stops
2026-12-13  1441e2b  Build a checkerboard test level and edit live scenes from F7
2026-12-13  651503a  Rotate collision fixtures and document frame-rate differences in BLACK physics
2026-12-13  2b81ca4  Trace the solver's pose and motion writes and correct the speed limit labels
2026-12-13  b03a200  Trace arm snaps to angular limits and isolate ragdoll self-contact
2026-12-13  980fc52  Compare stock xemu and bRunner ragdoll handoffs in Veblensk
2026-12-13  b3e5292  Trace the ragdoll rebound from pose handoff through ground contact
2026-12-13  2ff99cc  Isolate the ragdoll handoff and reproduce the launch with two contacts
2026-12-13  6be3616  Solve prepared contact and joint constraints natively in bFoundry
2026-12-13  820fd94  Integrate active rigid bodies natively in one world pass
2026-12-13  34565d1  Prepare contact rows natively in one world pass
2026-12-13  63325c3  Build joint rows in a single native world pass
2026-12-13  47b96a3  Trace repeated ragdoll contacts from the fixture loops through the solver
2026-12-13  036613b  Capture complete solver inputs and reference results through the physics recorder
2026-12-13  edaf33b  Replay captured constraint worlds offline and measure solver convergence
2026-12-13  ddd4616  Preserve the original joint gap at the retail interval and compare matched live falls
2026-12-13  c136b5a  Separate pose recovery from motion in contact and joint solves
2026-12-13  8bae5cf  Resolve hinge and swing errors on finite rotation arcs
2026-12-13  0585b33  Compare body motion at consecutive rest checks to avoid phase-dependent sleep
2026-12-13  48278ab  Step dynamics at 30 Hz and interpolate the camera and ragdoll skins
2026-12-13  18cf2ff  Restore per-frame dynamics and defer the 30 Hz scheduler
2026-12-14  1c660e3  Keep menu rails and curtains in stage coordinates at every UI scale
2026-12-14  a0f35c8  Recognize the European release when enabling scalable fonts and language selection
2026-12-14  575da76  Build title and pause settings pages from the shared options catalog
2026-12-14  1c469ee  Give Mods a standalone fullscreen browser on the title and pause screens
2026-12-14  c74c189  Route mouse gestures through native menu scenes and refine Mods
2026-12-14  c46b894  Tighten the Mods page margins and lower both columns
2026-12-14  d287b34  Bring the Mods list and details up and anchor the footer commands
2026-12-14  6ab62dc  Port Pause and Objectives Status to the native options menu base
2026-12-14  374885b  Resolve menu cues against the loaded title or pause bank
2026-12-14  11d16a8  Port Operator Profile and publish page and menu events
2026-12-14  cd5f76f  Build the campaign difficulty page from mission progress and expose its choices and previews
2026-12-14  f050b32  Port Mission Select with the campaign map, profile links and mission events
2026-12-14  483c1a5  Use the shared button pitch and compact section spacing on campaign screens
2026-12-14  fc026c0  Render mission failure and demo completion with native scenes
2026-12-14  b9ff8aa  Move profile slots, creation review and disk notices into native storage scenes
2026-12-14  f249ceb  Bring the full operator name keyboard into the native front end
2026-12-14  20436b2  Present mission reports and rewards with editable results and routes
2026-12-14  5afd598  Implement the standalone difficulty selector and progress warning
2026-12-14  4bcba99  Drive the legal notice and film pages from title notifications
2026-12-14  465d5f7  Present campaign briefings and deferred controller notices
2026-12-14  cc0908f  Report start prompt transitions and return credits to Xbox options
2026-12-14  9067e88  Index guest functions and expose linked i386 and AMD64 snapshots through the debugger
2026-12-14  3a86f9c  Document profile and difficulty controls and disambiguate menu actions
2026-12-14  3633262  Link guest and host disassembly with on-demand stage diffs in both debugger workspaces
2026-12-14  a7400cd  Restore Mission Select locator ticks and fade between the first two photographs
2026-12-14  ce7544e  Animate mission scores and completion on the native menu clock
2026-12-14  4f2f768  Align the Mission Select ticks through acquisition and blinking
2026-12-14  57c434d  Describe vector reload reuse in the T2 inspector
2026-12-14  e687d96  Bind persistent mod controls to shared option pages
2026-12-14  a1a0946  Describe BLACK's draw queue storage and capacity
2026-12-14  e0badb2  Restore the paused display preview across nested options
2026-12-14  4f347ff  Restore the legacy option column and scrolling rules
2026-12-14  945b9f1  Name the relocated geometry in a resident unit slot
2026-12-14  d39de72  Keep option shortcuts beside Confirm and Back
2026-12-14  bdf6c9a  Clear focus when every menu row is unavailable
2026-12-14  375c53a  Resolve the scene canvas before the first layout-dependent update
2026-12-14  accea48  Allow shared mod controls to skip unsupported choices
2026-12-14  201d1f5  Let a range or choice keep a separate enable switch
2026-12-15  467bc28  Name the late world draw list in the display layout
2026-12-15  56e6495  Show localized setting descriptions above option prompts
2026-12-15  1778196  Bump bFoundry to 5.0.280
2026-12-15  117add0  Set the bFoundry release line to 1.1.280
2026-12-15  1e94599  Fit wrapped option help above the button prompts
2026-12-15  838e43d  Keep long help visible at the largest pause menu scale
2026-12-15  1063d56  Anchor option help above the prompts
2026-12-16  012cb66  Share asynchronous cache preset imports and ZIP64 exports across upscalers
2026-12-16  9544cc3  Document staging and ZIP writer cleanup for cache transfers
2026-12-16  6dd9f83  Remember Sound Setup volumes and share cache generation estimates
2026-12-16  99ab9d4  Separate preset controls from desktop generators and show one-time options notices
2026-12-16  051a622  Show measured output in a compact frame counter and save F2 toggles
2026-12-16  4e78053  Expose native F7 tools and nested pages to mods in bFoundry 1.1.285
```

</details>

<details>
<summary>bJIT · 27 commits</summary>

```text
2026-12-13  6960900  Return nested guest calls directly through the dispatch sentinel
2026-12-13  c5e7d85  Narrow masked stack argument loads in Magnum T1
2026-12-13  bf5a5e5  Forward converted scalar lanes through Magnum T2
2026-12-13  db27fa4  Expose the saved guest x87 control word to instruction hooks
2026-12-13  d14c456  Clarify the guest state available to hooks and nested calls
2026-12-13  7d81698  Reuse the last reservation for contained write queries
2026-12-13  f1d94dd  Use the current WaitForHooks spelling in the hook guide
2026-12-13  fb76e16  Empty the x87 tags on MSVC x64 with EMMS
2026-12-13  d35560c  Keep the watch test instruction local to its callback
2026-12-13  bb6a323  Identify the running test when a unit test process exits early
2026-12-13  9a7e3e0  Restore the Windows stack guard after dropping guest return frames
2026-12-13  72b18bf  Document the current translation rules and hook costs
2026-12-13  4ed3b84  Release the calling thread’s guest attachment at machine teardown
2026-12-13  44b0d9a  Support opt-in guest instruction stops, stepping and pacing
2026-12-13  eb4233a  Check mapped guest pages when reading debugger memory
2026-12-13  40c9b99  Expose ordered snapshots of dispatchable translations
2026-12-13  5f41ae2  Include original guest bodies in block snapshots
2026-12-13  a45a06d  Select Magnum T1 and T2 independently for new translations
2026-12-13  593367e  Expose rule states and preserve matching order across toggles
2026-12-13  322026a  Toggle registered hooks without changing registration order
2026-12-13  19b40d3  Share breakpoint snapshots across debugger clients
2026-12-14  ec03413  Expose emitted block snapshots and exact entry retirement
2026-12-14  e905b18  Find the nearest translated instruction without sorting the dispatch cache
2026-12-14  fc03e53  Reconstruct translation stages on demand without publishing comparison code
2026-12-14  a61c5eb  Measure debugger probe prefixes only while comparing a cached translation
2026-12-14  cc5e92e  Exclude rule literals and relocation tables from disassembly snapshots
2026-12-14  d8ec705  Mark one page for MOVAPS and reuse unchanged stack vectors in T2
```

</details>

<details>
<summary>bKRNL · 6 commits</summary>

```text
2026-12-13  f1a58a3  Align kernel and test names with bJIT and document the Xbox contracts
2026-12-13  662d07d  Check the kernel documentation with CTest
2026-12-13  df6d446  Pin the bJIT guest API used by the kernel
2026-12-13  d35ab67  Use the MSVC x64 floating-state fix in standalone kernel builds
2026-12-13  94b3685  Pin bJIT with repeatable Windows overflow recovery
2026-12-14  f1e2985  List file paths from the mounted disc index
```

</details>

<details>
<summary>bGraphics · 129 commits</summary>

```text
2026-12-14  ac7ceca  Add bGraphics with in-game Real-ESRGAN texture generation
2026-12-14  1eb274c  Support Windows cross builds with bRunner's Vulkan headers
2026-12-14  6bad055  Contribute controls to Display and restore the Texture Upscaler pages
2026-12-14  2a1a296  Port draw distance and extended display lists
2026-12-14  20b80f2  Bring back MSAA and independent AA UI controls
2026-12-14  39dcd40  Port three-pass SMAA to the Graphics menu
2026-12-14  e0f72e4  Restore the graphics translations and disabled values
2026-12-14  b9f90c3  Port the static world ray tracing and occlusion controls
2026-12-14  fb58da3  Report texture progress in the menu without per-tile stderr output
2026-12-14  c752c54  Reconstruct the world with FidelityFX 2 and 3 before drawing the interface
2026-12-14  2ae205f  Discover the signed FSR 4 Vulkan provider on Windows
2026-12-14  07b03d1  Integrate optional FidelityFX frame generation into Windows presentation
2026-12-14  575bc10  Restore legacy SSAO and GTAO with depth-aware filtering
2026-12-14  570ad7a  Reproject skinned motion from consecutive poses for FSR
2026-12-14  56e90c3  Track grass and dropped items and group raster settings under Shaders
2026-12-14  8245b68  Run native FidelityFX frame generation on Linux
2026-12-14  061d8d1  Port the raster presets, directional shadows and scene lighting
2026-12-14  d6596dc  Keep camera motion on leaves and terrain drawn after the viewmodel
2026-12-14  62b7946  Toggle individual shader effects and retire disabled passes
2026-12-14  c9de203  Catalog lighting evidence across all eight USA missions
2026-12-14  eeee3e5  Trace visible actors and reuse static world visibility for ambient occlusion
2026-12-14  c8fff68  Restore local lighting from the game’s active lights and additive particles
2026-12-14  b893ae7  Share native FidelityFX frame generation across Linux and Windows
2026-12-14  e8fad23  Remove triangular gaps in directional shadows
2026-12-14  00ecc6f  Reuse filtered occlusion on stationary receivers
2026-12-14  d7a86da  Shape burst lights over elapsed time
2026-12-15  71cc9c7  Trace direct shadows, diffuse interreflection and volumetric lighting
2026-12-15  87a5435  Stabilize scattering around moving fire and bursts
2026-12-15  7b4113b  Trace placed light fixtures, directional shafts and the checkerboard scene
2026-12-15  e938eea  Trace cutout vegetation, rigid props and layered floors
2026-12-15  ea65847  Combine overlapping additive sprites for the burst envelope
2026-12-15  0b9a144  Keep direct shadows out of diffuse lighting history
2026-12-15  3272eee  Reuse unchanged ray geometry and stagger ambient sampling near grass
2026-12-15  7c227fd  Resolve live ray lighting after the grass draws
2026-12-15  92a1101  Index resident lighting independently of the camera
2026-12-15  d6118e4  Give original lighting its own Graphics switches
2026-12-15  261d29d  Filter indirect light with temporal variance and surface guides
2026-12-15  12fb5f4  Stabilize traced light at thin edges and reconstruct authored shafts
2026-12-15  007b2bd  Gather ambient visibility above wind-driven grass clumps
2026-12-15  acbbfca  Animate fire radiance from simulation time in both lighting paths
2026-12-15  84b49ff  Keep compound props casting shadows around fires outside the view
2026-12-15  289b3f3  Use the fitted scene raster for FSR jitter and mip selection
2026-12-15  f922f1c  Confine ray-traced shafts to authored beams and light the surfaces they reach
2026-12-15  df8555e  Keep visibility on thin bars and reconstruct lighting on sloping faces
2026-12-15  bab2eaa  Anchor shafts at projector lenses and trace through fluorescent grilles
2026-12-15  e776857  Keep indirect light history while the camera moves under the same sky
2026-12-15  5640bf4  Trace late world effects with the camera that drew opaque depth
2026-12-15  8b991e1  Key streamed geometry and fixtures by mission as well as unit
2026-12-15  ded6ddb  Expose filtering controls and reuse converged lighting in cached tracing
2026-12-15  cc44b24  Stabilize ray-traced lighting and AO at railings and narrow gaps
2026-12-15  cd3b840  Keep distant terrain and drifting motes out of Treneska lighting
2026-12-15  fe91ca6  Trace material-aware reflections on glossy world surfaces
2026-12-15  6a6486a  Pack cutout attributes for foliage ray traversal
2026-12-15  dae3eb4  Reuse world-space irradiance across camera motion
2026-12-15  659b81a  Adapt preset AO ray counts to reprojected visibility variance
2026-12-15  4fd6baf  Keep direct visibility when only indirect lighting changes
2026-12-15  d9e32d4  Reproject stable reflection hits and shade them in the current frame
2026-12-15  a7c0dfc  Tighten light clusters around directed lamps and finite shafts
2026-12-15  a96740e  Project each SVGF receiver plane once per filter invocation
2026-12-15  c1c0cd3  Align three-ray AO traversal without changing the sample set
2026-12-15  21fd705  Retain cutout coverage in each acceleration slot across wind poses
2026-12-15  3b1cd66  Bound volumetric reuse by cumulative drift during camera turns
2026-12-15  1521249  Reuse private ray queries across sequential shadow and AO calls
2026-12-15  608e32e  Fuse AO guide generation and narrow the Vulkan dependencies
2026-12-15  c5c2146  Expose AO traversal, cutout, reuse, rejection and ray heatmaps
2026-12-15  356d145  Sample wrapped ray cutouts through per-slot opacity atlases
2026-12-15  35661f0  Follow settled AO across motion and share the dense SVGF kernel
2026-12-15  cc07a4c  Limit vegetation invalidation to connected strips and affected light paths
2026-12-15  e0a6050  Share fresh diffuse queries with matching AO receivers on request
2026-12-15  d168d9e  Classify settled SVGF tiles and adapt AO and GI cells to receiver size
2026-12-15  7d09806  Compact reflection history into three 32-bit planes
2026-12-15  620faf7  Resample overlapping dim fixtures during motion with optional ReSTIR DI
2026-12-15  e2c2e00  Serialize frame generation swapchain access without locking the pacing delay
2026-12-15  7a6228d  Build live ray geometry alongside scene drawing
2026-12-15  eefbda2  Reduce FSR 3 memory traffic with compact history and output images
2026-12-15  41fc580  Let stable ray tracing histories survive upscaler jitter
2026-12-15  20af45d  Keep explosion lighting anchored to the live particle effect
2026-12-15  6b568b2  Recover AO surface normals at jittered depth discontinuities
2026-12-15  7d5e537  Light attached vehicle and fuel tank blasts from their scheduled start
2026-12-15  8ee7259  Select the sun and moon direction for the active gameplay unit
2026-12-15  aeff0d9  Target bFoundry ^1.1.0 in bGraphics 0.25.15
2026-12-15  868da24  Expand graphics help and document the Vulkan ray query requirements
2026-12-15  250949f  Balance the existing shaft visibility rays across the bright part of a beam
2026-12-15  407e4be  Condense the ray tracing description and retain the Vulkan requirements
2026-12-15  918042e  Keep full mesh and character detail while tracing by default
2026-12-15  8bd6eb2  Anchor cached shadow rays to the unjittered receiver plane
2026-12-15  7080ccb  Restore the full ray tracing explanation and Vulkan checklist
2026-12-15  7d71ce3  List Adreno 740 with the desktop RT hardware examples
2026-12-15  74e1dd4  Relight opaque models and separate original lighting and reflections
2026-12-15  4ba891c  Respect material reflection masks and relight foliage cutouts
2026-12-15  8e2c0f0  Soften sun shadows using the existing blocker range
2026-12-15  b1924c8  Filter reflected radiance by gloss class and path length
2026-12-15  e78e2a0  Index breakable window panes in every retail mission
2026-12-15  547dc5f  Keep flat rubble out of the occlusion mesh
2026-12-15  8f12906  Trace intact window panes at the glass draw boundary
2026-12-15  a593aee  Shade reflections at the ray hit across screen edges
2026-12-15  c117321  Reconstruct two-ended daylight strips in the shaft pass
2026-12-15  a61ed73  Light grime overlays and the surfaces behind tinted panes
2026-12-15  f006f89  Filter wire coverage and reconstruct distant sun shadows
2026-12-15  dd11e21  Keep queued lighting frames intact across unit transitions
2026-12-15  026e8d5  Light the late foreground after the reload blur
2026-12-15  8c9e2f1  Separate model roughness from painted reflection masks
2026-12-16  96e0082  Restore per-texel reflection strength on glossy scenery
2026-12-16  870d4ff  Import, export and activate validated texture cache presets
2026-12-16  b74ebc7  Recover missing work lights from static housings and beam origins
2026-12-16  fcf50fd  Keep texture presets accessible and estimate generation time under Advanced
2026-12-16  4fae7f4  Report actual frame generation output to bFoundry from both presentation paths
2026-12-16  d005530  Match clump opacity and sample the projected edges of thin shadow casters
2026-12-16  7b2b7d2  Estimate campaign ambient fill and sky contrast from the original lightmap charts
2026-12-16  81904fd  Let explosion lighting finish its simulation-time decay after sprite retirement
2026-12-16  a00b9a5  Keep depth and receiver data beneath source-over terrain decals
2026-12-16  5df4185  Attenuate the background through tinted panes without brightening broken openings
2026-12-16  9c948f1  Resolve isolated wire samples against their own static cutout planes
2026-12-16  97a4722  Edit unit lighting live in F7 and integrate scattering from scene emitters in bGraphics 0.26.4
2026-12-16  55c72ef  Hide original sky light sheets when relighting and count only active frame generation
2026-12-16  92efaab  Trace resident rigid props beyond the camera frustum and expose lighting diagnostics in bGraphics 0.26.6
2026-12-16  b24c212  Trace instanced cutouts through their original opacity maps in bGraphics 0.26.7
2026-12-16  c192ff0  Isolate lighting diagnostics and expose direct sunlight in bGraphics 0.26.8
2026-12-16  53c1ed2  Fit compact emitters and integrate verified shadow edges over the source disk in bGraphics 0.26.9
2026-12-16  04f718a  Modulate diffuse surfaces by traced RGB irradiance and correct lamp falloff in bGraphics 0.26.10
2026-12-16  0d4b801  Shade rigid and animated ray hits from posed geometry and material mips in bGraphics 0.26.11
2026-12-16  27a2659  Bind lights to live emitting parts and recover suspended fluorescent pairs in bGraphics 0.26.12
2026-12-16  188de4b  Trace diffuse skylight through the medium and resolve scattering in linear light in bGraphics 0.26.13
2026-12-16  b1d845b  Keep intact lights and casters across raster area switches in bGraphics 0.26.14
2026-12-16  c1e2022  Reconstruct lamp apertures and check Veblensk lighting against the game in bGraphics 0.26.15
2026-12-17  1e9c5b3  Recover Treneska lamps and preserve distant shadow contrast in bGraphics 0.26.16
2026-12-17  03e14b2  Stabilize sky scattering during camera movement in bGraphics 0.26.17
2026-12-17  25ea06c  Integrate partial canopy transmission and reconstruct sky and moonlight separately in bGraphics 0.26.18
2026-12-17  21a0749  Integrate extended fire sources and preserve highlight range in bGraphics 0.26.19
```

</details>

<details>
<summary>bAudio · 6 commits</summary>

```text
2026-12-16  daf6d94  Restore streamed audio offline and feed cached 48 kHz samples to native voices
2026-12-16  c5afa08  Bundle native Apollo generation and add an optional AudioSR download tab
2026-12-16  450269b  Fit short clips into AudioSR windows and skip redundant Apollo work
2026-12-16  6b18cef  Import, export and activate named audio cache presets
2026-12-16  ae81d52  Track audio generation by source pages and show progress inside each bank
2026-12-16  c361df9  Keep audio presets accessible and move generation with a time estimate into Advanced
```

</details>
