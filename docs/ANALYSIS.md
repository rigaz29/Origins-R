# The disc

BCUS98289, version 01.00, PS3_SYSTEM_VER 03.6600. The image is 24.0 GB: about 16 GB of game data, 5.8 GB of bonus
video and the firmware update. Its ISO 9660 names are mangled; the Joliet ones, which Windows mounts, are the true ones.

Ready At Dawn's RadEngine. Three programs, all linked at 0x10000:

| Program | File | Lifted functions table | Code ends at | Entry OPD |
|---|---|---|---|---|
| menu | `EBOOT.BIN` | 21,073 | 0x4577A8 | 0x564B88 |
| coo | `coo.ppu.self` | 21,974 | 0x458DD4 | 0x57AAE8 |
| gos | `gos.ppu.self` | 29,851 | 0x5CB32C | 0x71DB08 |

The SELF and ELF hashes are in `scripts/origins.py`, PROGRAMS. Saves are `BCUS98289-COO` and `BCUS98289-GOS`; the trophy
sets are NPWR02070 (Chains of Olympus) and NPWR02071 (Ghost of Sparta).

## Imports

189 firmware functions in the menu, 188 in the games (all but `sys_game_process_exitspawn2`); the HLE library has 158.
Missing: 21 of cellSail's 38 (the movie player; the 17 it has are stubs), and in `analysis/<program>/hle_coverage.txt`
the other ten.

## SPU

Seven embedded ELFs, byte-identical in the three programs, all of the sound system (SCREAM on BoomRangBuss, MP3). They are
job modules linked at LS 0x4000, which the Wws_Job policy module streams. That one is a raw image between the fifth and
the sixth: 0x2F40 bytes, registered as 0x2F80, loaded at LS 0xA00, and after it a second raw image of 0x220 bytes, not identified yet. Nothing of the graphics runs on the SPUs.

## Lifting

The `.word` TODOs in the lifted code are jump tables that follow their `bctr`, data the lifter reads past; the switches
themselves are all recovered (25 of 25 in coo).

## Movies

59 PAMF files, H.264 High 4.1 at 1280x720 with an ATRAC3plus track for each language (6 in coo, 8 in gos), through cellSail.
