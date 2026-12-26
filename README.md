# Origins-R

<a href="https://recomplauncher.com"><picture><source media="(prefers-color-scheme: dark)" srcset="https://recomplauncher.com/assets/press/launcher/badge-light.svg"><img alt="Get it on RecompLauncher" src="https://recomplauncher.com/assets/press/launcher/badge-dark.svg" height="48"></picture></a>

A PC port of *God of War: Origins Collection* (PS3, BCUS98289): *Chains of Olympus* and *Ghost of Sparta*, by static
recompilation on [ps3recomp](https://github.com/rigaz29/ps3recomp). An alpha: neither game has been played from start to finish on it.
[docs/PROGRESS.md](docs/PROGRESS.md) has what was tried.

**There is nothing of the game in this repository or in its downloads.** You need your own copy of the disc, BCUS98289, as a
decrypted disc image or folder.

## Playing

1. Unpack the zip from the [releases](https://github.com/rigaz29/Origins-R/releases) into a folder of its own and start
   `Origins-R.exe`. It is not signed: if Windows stops it, choose More info, then Run anyway.
2. Choose your disc image.
3. Choose your `rpcs3.exe`, or let the launcher download the official one. It decrypts the games' programs, once.
4. The launcher builds the games' code on your PC: 5 to 9 minutes on a Core i5-12400F, and 3 GB of disk while it does.
5. Pick a game.

Windows 10 or 11 x64, a CPU with AVX2 and FMA3, a Direct3D 12 GPU, 8 GB of memory. The README.txt in the zip has the rest: where
your files go, updating, reporting a problem.

## Building from source

Windows 10 or 11 x64, a CPU with AVX2, a Direct3D 12 GPU, 20 GB of free disk space. Tools: Python 3.10+, CMake, Ninja, Visual Studio
Build Tools with C++, and beside this folder a portable LLVM (`../llvm`), a shared FFmpeg (`../ffmpeg/<build>`) and
SDL3's MSVC development package (`../sdl3/<version>`); for FSR 3.1 / 4.1 also
AMD's [FSR SDK](https://github.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK) 2.4.0 (`../fsr-sdk/FidelityFX-SDK-2.4.0`). [RPCS3](https://rpcs3.net) decrypts the executables.

```
git submodule update --init
pip install -r ps3recomp/requirements.txt
python scripts/origins.py setup --iso "<your disc image>.iso" --rpcs3 "<rpcs3.exe>"
python scripts/origins.py decrypt
python scripts/origins.py doctor
python scripts/origins.py analyze
python scripts/origins.py lift
python scripts/origins.py build
python scripts/origins.py run menu
```

The disc image is mounted read-only and never written to. After that `build/Origins-R.exe` opens the launcher: the two
games, the settings, the keyboard's keys and the trophies, with the mouse, the keyboard or a controller. It mounts the image again by itself after a restart of Windows.
`run menu`, `run coo` and `run gos` start a program without it.

## From another launcher

[recomplauncher.json](recomplauncher.json) tells [RecompLauncher](https://recomplauncher.com) how to set the games up and start
them. What it uses works from a script too:

- `Origins-R.exe --prepare --disc=<image or folder> --rpcs3=<rpcs3.exe>` does steps 2 to 4 above without a window. It ends at
  once, with 0, when the games' code is already there for this version.
- `Origins-R.exe --play coo` (or `gos`, `menu`) starts a game without the launcher's window. `--disc=` names the disc again
  if it has moved.
- `RECOMPLAUNCHER_DATA=<folder>` keeps everything the port writes in that folder.

## In a game

F1 (or L3 held for half a second) opens the settings; F11 switches between a window and the whole screen. Ultrawide screens: Display, Ultrawide. The buttons shown follow the controller or keyboard in use: Controls, Button pictures. Cheats have a page of their own, all off until chosen; one of them, Auto QTE, answers the quick time events, all of them or only the buttons to press again and again.
AMD FSR: Graphics, Scaling. "AMD FSR 3.1 / 4.1" gives the smoothest edges and a sharper picture on a 1440p or 4K screen: FSR 4.1 on a Radeon RX 6000 or newer with a recent driver, FSR 3.1 on other cards. It is off by default, asks much more of the graphics card, and is used from the next time a game starts.
Mods: your own pictures in place of the games' textures, and an HD pack made on your PC from your disc: [docs/MODS.md](docs/MODS.md).

## Legal

A fan project, not affiliated with or endorsed by Sony Interactive Entertainment, Santa Monica Studio or Ready At Dawn.
God of War is a trademark of Sony Interactive Entertainment. The code here is MIT licensed ([LICENSE](LICENSE));
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) has the rest. Never commit anything made from the game:
`scripts/check_repo.py` turns it away.
