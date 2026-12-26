# Progress

1. **Foundation**: done. `origins.py doctor` is green, the three ELFs decrypt to known hashes.
2. **Lift and build**: done. The executable and the three game modules build and link.
3. **Menu**: done. It draws, takes input and starts either game, which comes up at its own first screen.
4. **Chains of Olympus to gameplay**: under way. New Game runs through the first movie into "The Shores of Attica": Kratos
   fights, the HUD, hit counter, red orbs, tutorials and sound work. Saving works, and Load Game comes back at the save
   point. To check: the rest of the level.
5. **Movies (cellSail)**: done. All 59 decode to the end with every picture and every sound track (`tools/movies.py`); each
   game's opening movie was also played in full in the game, no picture late. English, French and Spanish are what this
   disc has, and each picks its own sound track; German and Italian get English. Skipping works as on the console, once
   the game is finished (tried in Chains of Olympus). Later movies have not been reached in play yet.
6. **Ghost of Sparta to gameplay**: under way. New Game runs through the first movie into "Atlantis" and its first fight,
   button prompts included, on to "Ruins of Atlantis"; saving to a slot of one's choice and loading work. The extras were
   tried with a profile marked as finished: the combat arena in all six places, each with a fight, all eight costumes, a
   New Game in one of them, a Challenge of the Gods, the Temple of Zeus, the galleries, and skipping the first movie. To
   check: the story past "Ruins of Atlantis", the other challenges.
7. **Accuracy and speed**: done. Four scenes compared with RPCS3 from the same saves (both games' first save points,
   the Atlantis and Hades arenas): the mean colour is the same to within one step of 255, what differs is what moves.
   Frame times on an RX 6700 XT and an i5-12400F, in a 1280x720 window, 28 s of the first fight of each game and 14 s of
   an arena with four creatures: 59.9 pictures a second and no frame over 17 ms at the games' own 1920x1080, the GPU
   busy 4-6 ms of each; at 3840x2160 (`D3D12_RENDER_SCALE=2`) 59.9 too, the GPU 8-12 ms, single frames of 20-25 ms.
   With an empty shader cache: no draw skipped, the longest frame 64 ms, once, as the level starts. Measure on a quiet
   PC: with another game running beside it, frames of 20-30 ms and a few of 0.1 s come at other places each time. One
   4K run had a frame of 0.2 s on the GPU, its window minimised; it did not come back in the repeat.
8. **PC features**: under way. F1, or L3 held, opens a menu over the running game, in English or Indonesian: internal
   resolution up to 4K, shadow resolution, scaling with FSR 1, sharpening, anti-aliasing, anisotropic filtering, colours,
   window or borderless, frame rate display, controls, languages. The game stands still and silent meanwhile, but for a
   movie, which goes on. Kept in `origins-r.ini`. The trophies of both games (36 each, none of them online): a notice as one
   is earned, and a list in the menu. The frame rate on the screen is a small plate of its own (port/fps_counter.cpp) in the
   top right corner, with a line of the last frames that peaks where one was late. The
   launcher, `Origins-R.exe` by itself: both games and the disc's menu, the same
   settings, the keyboard's keys (left stick on WASD, right stick on the arrows), the trophies, three presets for the
   picture (Ultra held 60 fps in the scene of Chains of Olympus tried). The mouse, the keyboard and every controller the
   games know work it; tried with the buttons sent to it, not with controllers in the hand. It mounts the image again
   after a restart of Windows, and comes back when a game is closed or fails. Ultrawide (`display.ultrawide`): the
   camera's aspect is widened wherever the games read it (`scripts/hooks_coo.json`, `hooks_gos.json`,
   `port/ultrawide.cpp`), so the scene fills the screen and nothing is missing at its sides; what is flat stays 16:9 in the
   middle, and so do menus and movies. Button pictures (`input.button_icons`, `port/button_icons.cpp`): the buttons the
   games show are those of the controller or keyboard in use (Xbox, Nintendo, keys), drawn at start over the eleven textures
   that hold every button of both games; the disc's packs were searched for them, so the quick time events' are among them.
   Cheats (`port/cheats.cpp`, all off by default, changed while playing): what hits on Kratos and his on enemies take, red orbs
   picked up times 2 to 10, always 999,999 of them, infinite magic, and in Ghost of Sparta the fire of the blades. Tried in
   the first fights of both games; bosses, falls and Thera's Bane as the story gives it are not tried.
   Mods (`port/textures.cpp`, [MODS.md](MODS.md)): a folder of PNG or DDS files named by texture id goes in place of the
   games' textures, switched in the launcher and in F1. `scripts/textures.py` works the ids out from the disc, all 2,696, so
   nothing has to be played to get them; with a pack that colours every one, no surface of the scenes tried kept its own. It
   also makes an HD pack from the disc on the player's PC. Most textures turned out to be the PSP's at twice the size: made
   smaller first, an upscaler has something to work with.
   Auto QTE (`cheats.auto_qte`, `port/qte.cpp`): each function of the games that asks the controller during a quick time event
   gets the right answer put in after it asked, so the pictures, sounds and what follows stay the games' own. What starts a
   finisher and what is a choice is left to the player, and so is what Ghost of Sparta's data marks as not to be answered.
   Tried with nothing touched: in Chains of Olympus the ballista, the first gate, the cyclops's club and the basilisk's
   finisher; in Ghost of Sparta the grabs of the first enemies, a minotaur's charge and its finisher. With "Repeated presses
   only" the ballista waits for the player and the gate opens; with it off nothing is answered. Not met in a game yet:
   sticks to turn, lists of presses, the ice and the fog, and the last bosses.
   AMD FSR 3.1 / 4.1 (`graphics.scaling = fsr3`, `graphics.fsr_version`; [ps3recomp](../ps3recomp)'s `rsx_fsr3.cpp`): the
   upscaler gets the scene, its depth and the camera of each frame. Which constant holds the camera's matrix comes from the
   names in the disc's 24 vertex programs (`k_view_proj`: 0, 20 and 52, the last in the one that lays the shadows; without it
   the shadows were half gone). An RX 6700 XT takes 4.1.2. Tried in the first scenes of both games at 1080p and to 4K, there
   at 57-60 fps with the GPU 68-70% busy, where FSR 1 has 33-37%. Never drawn at less than 1080p, so it does not make a slow
   card faster. What moves by itself has no motion of its own yet, the camera's only. Not tried: other cards, long play.
   Frame generation is not offered: it needs the meters apart from the scene.
9. **Release**: 0.1.0-alpha.2 is out since 26 December 2026, the second alpha of that day. The download (`scripts/package.py`) has no code of the games. The launcher takes the player's disc
   and an RPCS3, theirs or the official one downloaded and removed again, and builds the three modules on their PC with
   `scripts/kit.py`: Python, clang and the lifter are in the `kit` folder, and no Visual Studio or Windows SDK is needed. Every
   file of the package is looked at first for the game's bytes, keys and traces of the PC it was made on (`audit.txt`), and the
   packed Kit has to build the modules, from a folder with brackets in its name into one with accented letters.
   RecompLauncher can set the games up and start them (`recomplauncher.json`, from 0.1.0-alpha.2 on): tried with its
   arguments and folders on Windows, not yet in RecompLauncher itself, nor through Proton on Linux.

## Found on the way

What these games do that the runtime did not cope with, all in ps3recomp:

- Vertex programs branch on `SET_TRANSFORM_BRANCH_BITS` (BRB), which says what lights are on. The shader reads the bits as
  it runs. With them compiled in, each set of lights was one more shader, met in play.
- Triangle strips go on through all the `DRAW_ARRAYS` entries of one BEGIN/END, 256 vertices each.
- `FRONT_FACE` is never set: the reset value is counter-clockwise.
- `cellAudioSetNotifyEventQueue` for a queue `CreateNotifyEventQueue` made must not give it a second event a block.
- `cellFiberPpuRunFibers` returns when every fiber waits; the caller signals and calls again.
- `PtsToTimePosition` is in microseconds. In milliseconds a movie's clock all but stood still, its first subtitle was
  still there at the end, and deleting it then broke the level's heap (docs/SAIL.md).
- `cellSaveDataAutoLoad2` fails with `ERROR_PARAM` when the stat callback answers 2, which is how these games say there is
  no profile yet. Told it had loaded, they read an empty buffer as the profile: every volume 0, no sound but the movies',
  and the zeros saved with the next profile.
- `cellSaveDataListSave2` and `ListLoad2` show the saves, one at a time over the picture (up and down between them, the
  title's new save among them), and the player picks. Before that each press at a save point wrote over the only save.
  After loading, a save point answers only once Kratos has left its light and come back.
- What is unlocked in Ghost of Sparta is in the profile's `SYS-DATA`, little-endian: bit 0 of the first word is the
  finished game, its other bits the costumes and galleries, and the words at +8 the arenas. The Legionnaire and the Forest,
  downloads on the PSP, come with the disc: `0x11AEB0` always says they are there. To try them, change a copy of the
  saves (`PS3_HDD0_ROOT`), never the player's own.
- The glow pass reads the depth buffer as a colour texture with the stencil in alpha (remap `0xAA93`): what is marked there
  glows more. Without the remap it read the depth's top byte, everything counted as marked, and the scenes were up to 13%
  too bright. A save made here loads in RPCS3, which is how the comparisons are made.
- While the title bar is held or dragged, Windows keeps the window's thread in a loop of its own. That thread was the one
  that drains and presents, so the game stood still (3 s of holding, 3 s of nothing). The window has its own thread now.
- A flip completes no sooner than one vblank period, 16.683 ms, after the one before. With 16 ms both games ran at 62
  pictures a second, 3-4% fast.
- A movie's program stream gives a time only to the first picture that starts in a packet. The next one's follows from the
  order the pictures are shown in, not the order they are stored in: with the latter up to two in five were never shown.
- A viewport with a depth scale of 0 and an offset of 1 is a real setting: the sky at the far end.
- When the picture stands still for 300 ms the log says where every thread was (`[stall]`, port/stall_log.cpp), and shorter
  gaps and slow stretches get a line with the time. `tools/stalls.py` shows them with function names.
- Ghost of Sparta draws its scenes in strips without indices. Written out corner by corner, 256 bytes each, they filled
  the frame's 96 MB of vertices in its opening scene; the draws after that were lost, the copy to the screen last, and
  the picture stood still for 3 s at 60 fps with the game going on behind it. The GPU reads the game's own vertices now,
  as it did for draws with indices, and a full buffer is said in the log.
- `graphics.shader_wait` is `full` here: a draw waits for its shader. Left out until it was built, objects blinked away for
  a few frames the first time an effect or light touched them. The waits were stutter in turn, 40-350 ms each, so all the
  shaders are built before the first start (port/shader_build.cpp): the two games and the menu have 41, all in
  `data/common/shaders` and the ELFs, and they take two seconds, again only for a new build or graphics driver.
