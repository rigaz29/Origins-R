# Origins-R

A PC port of *God of War: Origins Collection* (PS3, BCUS98289): *Chains of Olympus* and *Ghost of Sparta*, by static
recompilation on [ps3recomp](https://github.com/rigaz29/ps3recomp). In early development: see [docs/PROGRESS.md](docs/PROGRESS.md).

**There is nothing of the game in this repository**, and no build of it to download. You need your own disc image.

## Building

Windows 10 or 11 x64, a CPU with AVX2, a Direct3D 12 GPU, 20 GB of free disk space. Tools: Python 3.10+, CMake, Ninja, Visual Studio
Build Tools with C++, and beside this folder a portable LLVM (`../llvm`), a shared FFmpeg (`../ffmpeg/<build>`) and
SDL3's MSVC development package (`../sdl3/<version>`). [RPCS3](https://rpcs3.net) decrypts the executables.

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
games, the settings, the keyboard's keys and the trophies. It mounts the image again by itself after a restart of Windows.
`run menu`, `run coo` and `run gos` start a program without it.

In a game, F1 (or L3 held for half a second) opens the settings; F11 switches between a window and the whole screen. Ultrawide screens: Display, Ultrawide. The buttons shown follow the controller or keyboard in use: Controls, Button pictures. Cheats have a page of their own, all off until chosen.
Mods: your own pictures in place of the games' textures, and an HD pack made on your PC from your disc: [docs/MODS.md](docs/MODS.md).

## Legal

A fan project, not affiliated with or endorsed by Sony Interactive Entertainment, Santa Monica Studio or Ready At Dawn.
God of War is a trademark of Sony Interactive Entertainment. The code here is MIT licensed ([LICENSE](LICENSE));
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) has the rest. Never commit anything made from the game:
`scripts/check_repo.py` turns it away.
