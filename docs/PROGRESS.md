# Progress

1. **Foundation**: done. `origins.py doctor` is green, the three ELFs decrypt to known hashes.
2. **Lift and build**: done. The executable and the three game modules build and link.
3. **Menu**: done. It draws, takes input and starts either game, which comes up at its own first screen.
4. **Chains of Olympus to gameplay**: under way. New Game runs through the first movie into "The Shores of Attica": Kratos
   fights, the HUD, hit counter, red orbs, tutorials and sound work. Saving works, and Load Game comes back at the save
   point. To check: the rest of the level, a comparison with RPCS3 (the light at the first save point looks strong).
5. **Movies (cellSail)**: under way. H.264 and ATRAC3+ from PAMF play at the right speed, with subtitles on time. To check:
   the sound by ear, languages, skipping, repeat and pause, every movie on the disc.
6. **Ghost of Sparta to gameplay**: under way. New Game runs through the first movie into "Atlantis" and its first fight,
   button prompts included. To check: the same as for Chains of Olympus, the arena and the bonus costumes.
7. Accuracy and speed
8. PC features
9. Release

## Found on the way

What these games do that the runtime did not cope with, all in ps3recomp:

- Vertex programs branch on `SET_TRANSFORM_BRANCH_BITS` (BRB): a shader for each value of the bits a program tests.
- Triangle strips go on through all the `DRAW_ARRAYS` entries of one BEGIN/END, 256 vertices each.
- `FRONT_FACE` is never set: the reset value is counter-clockwise.
- `cellAudioSetNotifyEventQueue` for a queue `CreateNotifyEventQueue` made must not give it a second event a block.
- `cellFiberPpuRunFibers` returns when every fiber waits; the caller signals and calls again.
- `PtsToTimePosition` is in microseconds. In milliseconds a movie's clock all but stood still, its first subtitle was
  still there at the end, and deleting it then broke the level's heap (docs/SAIL.md).
- `cellSaveDataAutoLoad2` fails with `ERROR_PARAM` when the stat callback answers 2, which is how these games say there is
  no profile yet. Told it had loaded, they read an empty buffer as the profile: every volume 0, no sound but the movies',
  and the zeros saved with the next profile.
- A viewport with a depth scale of 0 and an offset of 1 is a real setting: the sky at the far end.
- `graphics.shader_wait` is `full` here: a draw waits for its shader. Left out until it was built, objects blinked away for
  a few frames the first time an effect or light touched them.
