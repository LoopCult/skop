# Skop

A free oscilloscope plugin for bass by [Loop Cult](https://loopcult.com). The audio passes through untouched; Skop only draws it.

VST3 (macOS, Windows) and Audio Unit (macOS). Download the installers at [loopcult.com/skop](https://loopcult.com/skop/).

## Build

CMake 3.22+ and a C++17 compiler. JUCE 8.0.4 is downloaded automatically.

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
```

## License

AGPL-3.0, see [LICENSE](LICENSE) and [NOTICE](NOTICE). The Loop Cult name and logo are not part of the license.
