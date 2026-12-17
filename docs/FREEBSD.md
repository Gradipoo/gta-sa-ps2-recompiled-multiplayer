# FreeBSD

The Linux build's sources (SDL3 platform layer, Vulkan renderer), built with the base system's clang (19+) or a newer
one from pkg.

A contributor's port ([#27](https://github.com/batinium/gta-sa-ps2-recompiled/pull/27)): there are no FreeBSD files to download,
you build from the source, and the releases are not tested on it.

Status: **lightly tested** by its author, on FreeBSD 15.1 amd64 only: it builds, the launcher works and the game starts. Speed with a
Vulkan 1.3 GPU has not been tried.

## Requirements

- A GPU and driver with **Vulkan 1.3**. NVIDIA's 470 branch (Kepler) stops at 1.2: the launcher works there, but the
  game can only draw with a software Vulkan driver (lavapipe), very slowly.
- Your own disc image ([DISC.md](DISC.md)).

```sh
sudo pkg install git pkgconf cmake ninja python3 glslang ffmpeg \
    libX11 libXext libXrandr libXcursor libXi libXfixes libXScrnSaver \
    wayland wayland-protocols libxkbcommon libdecor \
    pipewire pulseaudio alsa-lib dbus libudev-devd evdev-proto \
    vulkan-headers vulkan-loader freetype2 fontconfig
```

`python3 tools/build.py --check-deps` lists what is still missing.

## Build and run

`./start.sh` builds the launcher and opens it, or by hand:

```sh
python3 tools/build.py --game sa --recompile /path/to/your/sa.iso
build/sa /path/to/your/sa.iso
```

`.rar` / `.7z` mods open with the base system's `tar`. Video recording (Ctrl+Shift+F12) needs `ffmpeg`
([RECORDING.md](RECORDING.md)).
