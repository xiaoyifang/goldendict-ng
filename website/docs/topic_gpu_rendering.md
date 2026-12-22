# GPU Rendering Performance Tuning

The article view is rendered by QtWebEngine (Chromium). Chromium uses the GPU
(via ANGLE/Direct3D on Windows) for rasterization and compositing. On some
GPU/driver combinations - most notably AMD integrated graphics (e.g. Radeon
780M) - GPU rasterization can be pathologically slow on very large articles
(e.g. a 300+ page book loaded as a single entry): text selection highlight may
take seconds to appear, and the GPU/renderer process may consume several GB of
memory. The same content is usually fine on Intel integrated graphics.

If you experience these symptoms, you can tune Chromium's rendering pipeline
with the standard `QTWEBENGINE_CHROMIUM_FLAGS` environment variable.

## Workarounds

The executable name depends on the platform and install method: `goldendict.exe`
on Windows (the NSIS installer defaults to `C:\Program Files\GoldenDict-ng`;
7z users choose their own folder), `goldendict` on Linux (or `goldendict-ng`
for builds with `USE_ALTERNATIVE_NAME`), and
`GoldenDict-ng.app/Contents/MacOS/GoldenDict-ng` inside the macOS bundle.

### 1. Disable GPU rasterization (recommended first try)

Keeps GPU compositing, but moves tile rasterization (the part responsible for
the slow selection highlight) to the CPU:

=== "Windows (cmd)"

    ```cmd
    cd /d "C:\Program Files\GoldenDict-ng"
    set QTWEBENGINE_CHROMIUM_FLAGS=--disable-gpu-rasterization
    goldendict.exe
    ```

=== "Windows (persistent)"

    ```cmd
    setx QTWEBENGINE_CHROMIUM_FLAGS "--disable-gpu-rasterization"
    ```

    `setx` only affects processes started afterwards. Open a **new** terminal
    window that is *not* spawned from the current shell (spawned shells inherit
    the old environment), then launch GoldenDict-ng from there.

=== "Linux"

    ```bash
    QTWEBENGINE_CHROMIUM_FLAGS=--disable-gpu-rasterization goldendict
    ```

    If your build uses the alternative name, run
    `QTWEBENGINE_CHROMIUM_FLAGS=--disable-gpu-rasterization goldendict-ng`.

=== "Flatpak"

    ```bash
    flatpak run --env=QTWEBENGINE_CHROMIUM_FLAGS=--disable-gpu-rasterization io.github.xiaoyifang.goldendict_ng
    ```

    Once confirmed working, make it persistent with
    `flatpak override --user --env=QTWEBENGINE_CHROMIUM_FLAGS=--disable-gpu-rasterization io.github.xiaoyifang.goldendict_ng`.
    To undo later, run `flatpak override --user --env=QTWEBENGINE_CHROMIUM_FLAGS= io.github.xiaoyifang.goldendict_ng`
    — note this overwrites the whole variable with an empty value, so if you
    had other Chromium flags set there before, restore that previous value
    instead.

=== "macOS"

    ```bash
    QTWEBENGINE_CHROMIUM_FLAGS=--disable-gpu-rasterization /Applications/GoldenDict-ng.app/Contents/MacOS/GoldenDict-ng
    ```

### 2. Disable GPU acceleration entirely

If the above is not enough, try full software rendering:

=== "Windows (cmd)"

    ```cmd
    cd /d "C:\Program Files\GoldenDict-ng"
    set QTWEBENGINE_CHROMIUM_FLAGS=--disable-gpu
    goldendict.exe
    ```

=== "Windows (persistent)"

    ```cmd
    setx QTWEBENGINE_CHROMIUM_FLAGS "--disable-gpu"
    ```

    Open a **new** terminal window that is not spawned from the current shell,
    then launch GoldenDict-ng.

=== "Linux"

    ```bash
    QTWEBENGINE_CHROMIUM_FLAGS=--disable-gpu goldendict
    ```

    If your build uses the alternative name, run
    `QTWEBENGINE_CHROMIUM_FLAGS=--disable-gpu goldendict-ng`.

=== "Flatpak"

    ```bash
    flatpak run --env=QTWEBENGINE_CHROMIUM_FLAGS=--disable-gpu io.github.xiaoyifang.goldendict_ng
    ```

    Once confirmed working, make it persistent with
    `flatpak override --user --env=QTWEBENGINE_CHROMIUM_FLAGS=--disable-gpu io.github.xiaoyifang.goldendict_ng`.
    To undo later, run `flatpak override --user --env=QTWEBENGINE_CHROMIUM_FLAGS= io.github.xiaoyifang.goldendict_ng`
    — note this overwrites the whole variable with an empty value, so if you
    had other Chromium flags set there before, restore that previous value
    instead.

=== "macOS"

    ```bash
    QTWEBENGINE_CHROMIUM_FLAGS=--disable-gpu /Applications/GoldenDict-ng.app/Contents/MacOS/GoldenDict-ng
    ```

Note: full software rendering increases CPU usage during scrolling/animation.

### 3. Dark Reader

Dark Reader injects additional stylesheets and a `MutationObserver` into every
article, which raises style/paint costs on huge documents. If the slowdown
appears only with dark mode enabled, test with Dark Reader disabled
(Preferences -> Interface -> Dark Reader mode) to confirm.

## Verifying

GoldenDict-ng is single-instance: launching it again just forwards the request
to the already running process, which does **not** pick up the new environment
variable. Fully quit any existing instance first (including the tray icon),
then start it again with the flag and open a large entry, and drag to select
text. If the selection highlight now appears instantly, GPU rasterization was
the cause. Memory usage of `QtWebEngineProcess.exe` (visible in Task Manager
on Windows) should also drop noticeably.

## References

- [Issue #3278 - long entries lag on AMD machines](https://github.com/xiaoyifang/goldendict-ng/issues/3278)
- [Chromium command line flags](https://peter.sh/experiments/chromium-command-line-switches/)
