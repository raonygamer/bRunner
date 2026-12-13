# C++ conventions

Use C++23 for bRunner.

| Construct | Convention | Example |
| --- | --- | --- |
| Namespace | Lowercase letters, no separators within a name | `runner`, `runner::render` |
| Class, struct, enum, type alias | PascalCase | `VulkanRenderer`, `GPUThread` |
| Function of any kind: free, member or static | PascalCase | `VulkanRenderer::BeginPass`, `RunnerQueryRuntime` |
| Public data member, including function-pointer fields | PascalCase | `PassInfo::Color`, `RuntimeModule::Start` |
| Private or protected data member | camelCase, without a prefix | `displayMutex` |
| Static member, constant or variable with static storage, public or not | PascalCase, without a prefix | `Runner`, `Timed` |
| `constexpr` variable, at any scope: namespace, class, function or template | PascalCase | `RuntimeABIVersion`, `Window::KeyCount` |
| Enumerator | PascalCase | `WindowMode::Borderless` |
| Local variable and parameter | camelCase | `windowAspect` |
| Preprocessor macro, including include guards and build definitions | SCREAMING_SNAKE_CASE | `RUNNER_API` |

A `constexpr` variable is named in PascalCase wherever it is declared, as a value fixed at compile time, rather than by the rules for its scope.

Name an accessor for what it does: `Get` followed by what it returns, `Set` followed by what it changes, and `Is`, `Has` or `Can` for a question whose answer is true or false, as `GetPixelSize`, `SetFrameLimit`, `IsFocused` and `HasSurface`. Constructors, destructors, operators and externally mandated spellings such as `main` keep their language or ABI names.

Private members and locals share camelCase, so a local or parameter must never take the name of a member it would hide. bRunner builds with `-Werror=shadow`, which refuses such code: name the parameter for its role instead, as `machine` for the `bjit::guest::Machine` a class keeps as `recompiler`.

Keep acronyms fully uppercase wherever they appear in identifiers and filenames. Examples include API, ABI, UUID, ID, HUD, GPU, DXR and FSR. A camelCase name that starts with one writes it all lowercase, as `hdrOutput`. Namespace names retain their lowercase spelling. Numeronyms are not acronyms: write them as words, as `I18n` and `L10n`. Preserve externally specified spellings in third-party interfaces, serialized keys and generated code.

## JSON

Use lowercase `snake_case` for project-defined JSON property names, including acronyms. For example, use `always_active` and `image_sha1`. Preserve published field names when reading existing schemas and follow the required spelling in third-party schemas.

## Organization

Executables follow the platform: lowercase words joined by hyphens on Linux, as `brunner`, and the project's casing on Windows, as `bRunner.exe`. Libraries keep the project's casing on every platform: `libbRunnerCore.so`, `bRunnerCore.dll`.

Design around objects with clear responsibilities and ownership. Keep invariants, resource lifetimes and cleanup with the class that owns the state. Group related types in feature subfolders. Split independently changing responsibilities into separate files.

Name a class for its role. A class that owns or manages things of a kind is named for what it does with them, as `HookManager` or `BindingTable`, not as their plural (`Hooks`, `Bindings`). Plural names suit a bundle of values that together describe one thing, as `Settings`, `Statistics` or `TranslationOptions`.

Name C++ files after the principal type or responsibility using PascalCase and the extensions `.hpp` and `.cpp`. For example, a title thread table belongs in `src/threads/ThreadTable.hpp` and `ThreadTable.cpp`. Put declarations in the header and implementation in the source. Keep exported entry points small and delegate stateful work to the owning objects.

Code written once for each architecture or platform goes in a subfolder named for it, under the feature's folder, with the same file names in each, never in a suffix or behind `#ifdef`s: `src/platform/posix/Restart.cpp`, not `RestartPOSIX.cpp` or an `#ifdef` around each system's code. What every system shares stays in the feature's folder. Architectures are named `i386` (the title's), `amd64`, `aarch64` and `aarch32`; platforms `posix`, `windows` and `android`, which takes posix's file where it has none of its own. `#ifdef`s remain for a line or two, and for what differs by compiler.

## Documentation comments

Document code with Doxygen comments. Every namespace, class, struct, enum and its values, function, type alias, constant and data member declared in a header has one, public or internal; so do declarations in a source file that other code in it relies on, such as an anonymous namespace's helpers. Plain `//` comments are for implementation notes inside function bodies, and for nothing that documents a declaration.

- Write them as `///` line comments directly above the declaration. A data member or enum value may take a trailing `///<` on its own line instead, where the comment is short.
- The first sentence is the summary: what the thing is or does, ending with a period. It is used as the brief description, so do not write `@brief`. Further paragraphs follow after a `///` line of their own.
- Name every parameter with `@param name` and what it is, every template parameter with `@tparam`, and the result with `@return`, unless the function returns nothing. Say which values make it fail and how, with `@return` or a paragraph of its own.
- Use `@note` for what a caller must not miss, such as threading or lifetime requirements, `@see` to point at related declarations, and `@p name` to refer to a parameter in running text.
- Record each assumption about BLACK the code relies on, with its evidence, in the comment of the declaration that relies on it, under `@note`.
- Describe behaviour and contracts: what it does, what it needs, what it guarantees and why. Do not restate the declaration's name or type, and do not narrate the code line by line.

```cpp
/// Presents the frame the title finished, or repeats the last one while it has none.
///
/// @param pacing How long the frame stays on screen, from the title's swap interval.
/// @return False where the device was lost; the caller then recreates the renderer.
/// @note Called on the presentation thread only.
bool PresentFrame(FramePacing pacing);
```

## Game memory layouts

Model game state with named types. Put verified game globals on their owning type, for example `d3d::layout::RenderState::Dxt1NoiseEnable` for a field of the device's render state. Represent object fields with fixed-width members, 32-bit pointer fields (`bjit::guest::Pointer32`) and explicit padding. Keep address calculations inside the layout or ABI adapter that owns them. Call sites should use the named field or accessor.

Where original symbols are missing, use a descriptive name supported by observed behavior. Leave unknown regions as padding. Record the executable revision or evidence for inferred layouts, and check field offsets and structure sizes at compile time where known.

## Game functions

Always refer to a game function by a named symbol. Give each function that code calls, replaces or looks up a descriptive name, define it once with the evidence for it, and use that name instead of a raw address or `sub_XXXXXXXX`.

## Building

Compile with 80% of the machine's processor cores, rounded down and at least one, so that the rest of the machine stays responsive: for example `cmake --build <build directory> -j $(( $(nproc) * 4 / 5 ))`.

## Formatting

Format project C and C++ sources with clang-format 23.1.5 and the repository’s `.clang-format`. Run `bash tools/format.sh --write` to format the working tree and `bash tools/format.sh --check` to run the same check as CI.

Separate adjacent definition blocks, including struct and class definitions, with one blank line. The shared clang-format preset enforces this spacing.

A braced list sits on one line, or is a full block: the opening brace ends the line, the elements follow indented one level, and the closing brace starts its own line. It never begins on one line and goes on aligned under it. With `ColumnLimit: 0` clang-format keeps the breaks it is given, so this is kept by hand. A trailing comma after the last element makes clang-format put each element on its own line; leave it out where the elements are rows, as in a lookup table.

Do not chain the conditional operator (`a ? x : b ? y : z`): clang-format always breaks such a chain across aligned lines. Choose among more than two with an `if`/`else if` chain, a `switch` or a function of its own; a single `? :` is fine. Nor make one operand of `? :` a lambda or anything else that spans lines: name it first.

## Logs

Logs are for someone reading a terminal or a log file to find what happened, not prose addressed to a reader. The rules for Doxygen comments apply to declarations only.

- Start with the subsystem as a lowercase tag, `vulkan:` or `[bKRNL file]`, then the event or state in as few words as carry it: `vulkan: HDR10 available`, not `vulkan: the window can show HDR10`.
- Name things by their technical names, not by descriptions of them: `title mapped at native addresses`, not `title memory: at its own addresses`.
- Put values as `name value` or `name=value` pairs, units included, after the event: `thread 24 started at 0x000259CB, stack 64 KB`.
- No full sentences, no articles or possessives that carry nothing, no explanations of why the event matters, no addressing the user.
- A warning or error says what failed and on what, then the cause where it is known: `mods: my-mod: load failed: missing symbol Foo`.
- Keep one event per line, and wording stable, so that lines can be searched and compared between runs.

## File references in agent sessions

When an agent or session message refers to a file, folder or line, write it as a Markdown link with a path relative to the repository root, so it opens from the editor: `[Main.cpp](src/Main.cpp)`, `[Main.cpp:20](src/Main.cpp#L20)`, `[Main.cpp:20-27](src/Main.cpp#L20-L27)`, `[src/](src/)`. Do not use backticks or HTML tags in place of a link. Name a file outside the repository by its complete absolute path.

## Commits

Author commits as `contact@raony.dev`.
