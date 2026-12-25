# cellSail as the games use it

Read from `coo` (the movie object's functions are 0x2798D8-0x27B4FC; the menu and gos have the same code elsewhere). All
movies are `.pam`, opened as `x-cell-fs://<guest path>`.

The movie object: +0x000 URI, +0x148 CellSailPlayer, +0x548 CellSailFuture, +0x560 six sound adapters of 0x100, +0xB60 a
graphics adapter, +0xC60 the descriptor, +0xC64 the player's state, +0xC68 paused, +0xC70 the CellPamfReader the
descriptor's database is made in (0x80 bytes), +0xCF0 stream type (0 PAMF), +0xCF4 90000, +0xCF8 1, +0xD00 the time of the
frame got last, +0xD08/+0xD10 first and last PTS, +0xD18 length, +0xD3C the volume.

- Player calls take a user parameter, the future's address. The player's callback `(arg, event, arg0, arg1)` has the event's
  kind in its high word: 2, a call completed: `cellSailFutureSet(arg1, arg0)`; 3, the state is now arg0 (6 running);
  7, paused is now arg0. The game waits in `cellSailFutureGet(future, 0, &result)` after Boot, OpenStream and Start.
- CellSailFuture, 0x18 bytes: mutex, cond, flags, result, u64 user parameter at +0x10, which the game writes the call to.
- Frame info: +0 buffer, +4 session, +8 tag, +0xC status, +0x10 u64 PTS. `cellSailSoundAdapterGetFrame(self, 0x100, info)`
  and `cellSailGraphicsAdapterGetFrame(self, info)` give a frame when they return 0x100 or more.
- Sound: 256 float samples a block at 48 kHz, added to the game's audio port with `cellAudioAdd2chData`, `Add6chData` or
  `AddData` by the format's channel count (+1; the rate is at +4). A track for each language, one sound adapter each: the
  game reads all six and uses the one it chose. Then `cellSailSoundAdapterUpdateAvSync(self, tag, port timestamp)`.
- Picture: `cellSailGraphicsAdapterGetFormat` gives the surface type at +0 (1 RGBA; 3 is taken for YUV420, as cellVdec
  numbers them; the games ask for 1, and their texture's remap, 0xAA93, is for that byte order), width +4, height +6. Then
  `cellSailGraphicsAdapterUpdateAvSync(self, tag, last flip time)`.
- `cellSailPlayerSetParameter(self, 0, params)` describes the picture, not memory: 2, 1280, 720 at +8, and the display's
  size at +0x30/+0x34 and +0x40/+0x44. The memory for the frames comes from the game's allocator (PlayerInitialize2).
- The game binds the movie's texture only when `cellSailGraphicsAdapterGetFrame` returns 0x100 or more, and draws more
  often than the movie has pictures: the call gives the picture that is due again until the next one is.
- The sound thread takes one block for each event of its `cellAudio` notify queue; the media time follows it. Two events
  a block is a movie at double speed.
- The end is told from the calls that take blocks and pictures, once both are used up. The sound may end first.
- `cellSailPlayerStart(self, command, param)`: a null command plays; else +0 is the mode, +4 0x40, +0xC a flags word (4:
  the speed at +0x10 counts).
- `0x5783A454` and `0x6E83F5C0` describe MP4 and AVI files, which the disc has none of.
- `PtsToTimePosition` gives microseconds from the start. The game divides by 1000 and draws its subtitles by it, on a list
  in thirtieths of a second. They are made in whichever heap is current (the level's, while a movie plays), and those
  left at the end are deleted into the main one: a wrong clock ends in a broken heap, a minute later and far away. The
  game itself never leaves any: they end before the movie does, and a skip runs the list to its end first. A movie cut
  short with `SAIL_MAX_SECS` can: in Chains of Olympus's first, 4 seconds is between two of them.
- A movie can be skipped with X in a finished game, not on a first New Game (`0x276BAC`): bit 0 of the profile's flags,
  +0x20 of the settings object at `[0x6549F4]` and the first word of the profile's `SYS-DATA`, little-endian.
- The sound track by language, Chains of Olympus: 0 English, 1 French, 5 Spanish of 6; Ghost of Sparta: 0, 1 and 7 of 8.
