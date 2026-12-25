# SoftReese

A monophonic reese bass with a drawable LFO envelope on the filter. It plays a finished sound right after loading: hold the note F# (MIDI 30).
<img width="941" height="755" alt="Screenshot 2026-12-25 at 13 23 46" src="https://github.com/user-attachments/assets/769a002f-f203-494e-baeb-da11ce97637d" />


## macOS 11 or later (Intel and Apple Silicon)

- Copy `SoftReese.vst3` to `~/Library/Audio/Plug-Ins/VST3`
- Copy `SoftReese.component` (Logic, GarageBand) to `~/Library/Audio/Plug-Ins/Components`
- `SoftReese.app` is a standalone application with an on-screen keyboard, no DAW needed

The build is not notarized by Apple, so macOS will block it. To unblock it after copying (for the application, use its own path):

```
xattr -dr com.apple.quarantine ~/Library/Audio/Plug-Ins/VST3/SoftReese.vst3
xattr -dr com.apple.quarantine ~/Library/Audio/Plug-Ins/Components/SoftReese.component
```

## Windows 10 or later (64-bit)

- Close FL Studio and copy `SoftReese.vst3` to `C:\Program Files\Common Files\VST3`
- `SoftReese.exe` is a standalone application

If SmartScreen warns about an unknown publisher: More info -> Run anyway.
In FL Studio: Options -> Manage plugins -> Find installed plugins.

## Sources for your own JUCE project

Replace `PluginProcessor.h` and `PluginProcessor.cpp` in the `Source` folder. The editor is already inside them, so remove any separate `PluginEditor.*` files from the project.
Project settings: Plugin is a Synth, Plugin MIDI Input. Tested with JUCE 8.0.12.

## Building

Requires CMake 3.22+, Git and a C++17 compiler (Visual Studio or Xcode).

```
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```
