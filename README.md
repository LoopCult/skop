# Skop

A free oscilloscope plugin by [Loop Cult](https://loopcult.com), made for watching bass.
The audio passes through untouched; Skop only draws it.

* **Sync** - the picture follows the host's bar: 1/4, 1/2, 1, 2 or 4 bars, with the axis in fractions of a bar.
* **Audio** - 5 to 200 ms windows that start at a rising zero crossing, so the wave stands still.
* **Channels** - Left, Both, Split, Right and Mid/Side.
* **Zoom** - manual (drag the box) or Auto, dB or linear scale, Freeze.

Formats: VST3, Audio Unit (macOS), Standalone. macOS 11+ (Apple Silicon and Intel), Windows 10/11 (x64).

## Download

Skop is free. Get the installers (macOS `.pkg`, Windows `.exe`) at
[loopcult.com/skop](https://loopcult.com/skop/).

* macOS: signed and notarized by Apple. Tested on macOS 15 and newer; built for macOS 11+.
* Windows: not code-signed. SmartScreen may show "Windows protected your PC";
  choose **More info -> Run anyway**.

## Build from source

Requires CMake 3.22+ and a C++17 compiler (Xcode on macOS, Visual Studio on Windows).
JUCE 8.0.4 is downloaded automatically.

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
```

Offline test:

```bash
cmake --build build --target SkopTest --config Release
./build/SkopTest_artefacts/Release/SkopTest
```

## License

AGPL-3.0, see [LICENSE](LICENSE) and [NOTICE](NOTICE). The Loop Cult name and logo are not part of the license.
