Origins-R @VERSION@

A PC port of God of War: Origins Collection (PS3): Chains of Olympus and Ghost of Sparta, made by static recompilation.
https://github.com/rigaz29/Origins-R

This download holds nothing of the games. You need your own copy of the disc: the US release BCUS98289, as a decrypted
disc image (.iso) or folder. This is an alpha: neither game has been played from start to finish on it.


WHAT YOU NEED

- Windows 10 or 11, 64-bit.
- A CPU with AVX2 and FMA3, a graphics card with Direct3D 12, and 8 GB of memory.
- Your disc image, on a disk where it can stay: the games' files are read from it while you play.
- About 3 GB free on the disk with your Windows account while the games' code is built, 0.5 GB after that.


FIRST START

1. Unpack this whole folder anywhere, with the kit folder beside Origins-R.exe, and start Origins-R.exe. It is not
   signed: if Windows stops it, choose More info, then Run anyway.
2. Press Choose... and pick your disc image. For a folder, pick the PS3_DISC.SFB in it. Windows mounts the image as a
   drive, read-only.
3. RPCS3 decrypts the games' programs, once. Choose the rpcs3.exe you have, or press Download RPCS3: the official build
   is fetched from GitHub, used and removed. It needs the Microsoft Visual C++ Redistributable (x64), and neither your
   disc nor your RPCS3 is written to. If Windows' firewall asks about rpcs3.exe, Cancel is fine: no network is needed.
4. Then the launcher builds the games' code on your PC: 5 to 9 minutes on a Core i5-12400F, more on a slower CPU. You
   can stop it or close the launcher; it goes on from there the next time.
5. Pick a game. Its first start prepares the shaders, which takes a moment.


IN A GAME

F1, or L3 held for half a second, opens the settings. F11 switches between a window and the whole screen, F12 takes a
screenshot. Xbox controllers work, and PlayStation, Nintendo and others through SDL3; the keyboard's keys are on the
launcher's Controls page. The launcher takes a controller too: A plays, left and right choose the game, LB and RB the page.


WHERE YOUR FILES GO

Settings, saves, shaders, logs and the games' code are in %LOCALAPPDATA%\Origins-R. To keep them in this folder instead,
put an empty file named portable.txt beside Origins-R.exe before the first start.


WITH RECOMPLAUNCHER

RecompLauncher (https://recomplauncher.com) reads the recomplauncher.json here: it asks for your disc image and your
rpcs3.exe, runs the steps above and starts each game directly. Everything then stays in the recompdata folder of the
game's folder there. To go on with saves from before, copy gamedata\dev_hdd0 from %LOCALAPPDATA%\Origins-R into it.


TO UPDATE

Unpack the new version over this folder, or into a new one. Your files stay where they are, and the games' code is built
again when the new version needs it. New versions: https://github.com/rigaz29/Origins-R/releases


IF SOMETHING GOES WRONG

Report it at https://github.com/rigaz29/Origins-R/issues with the newest log from the logs folder (System, Logs in the
launcher), or game-code\build.log if the building failed. Logs can hold the names of your folders. Never attach files of
the game.


LICENSES

See the licenses folder, THIRD-PARTY.txt in it first. God of War is a trademark of Sony Interactive Entertainment. This
is a fan project, not affiliated with or endorsed by Sony Interactive Entertainment, Santa Monica Studio or Ready At
Dawn.
