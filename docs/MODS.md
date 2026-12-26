# Mods

A mod is a folder of pictures the games show in place of their own textures. The disc is never changed and nothing of a
mod runs as a program.

```
mods\                          beside origins-r.ini; the launcher's Mods page opens it
  Red blades\
    9f114480dd671f30.png       in place of the texture with this id
    coo\  gos\                 the same, for one of the games only
  HD textures\
    ...
```

- **Names.** The first sixteen characters are the texture's id; after an underscore anything may follow
  (`9f114480dd671f30_wall.png`). Folders inside a mod are as you like, but `coo` and `gos` are read by Chains of Olympus and
  Ghost of Sparta alone.
- **PNG** of any size, or **DDS**: BC1 (DXT1), BC2, BC3 (DXT5) or BC7, sides a multiple of 4, with all its levels. A PNG takes
  four to eight times the video memory of a DDS and is decoded first; for more than a few pictures, DDS.
- **Two mods with the same texture:** the one with fewer pictures wins. A mod for one thing goes over an HD pack by itself.
- **On and off.** The launcher's Mods page has a switch for each mod, for the next start of a game, and one for all of them,
  which F1, Graphics, Texture mods also has in the game.
- The log of a session (`logs`) has a `[mods]` line for each mod, and one for each picture that could not be read. The
  game's own texture stays then. It is also what is drawn until a picture is read, a moment after it is first needed.

## The games' textures as pictures

```
pip install pillow numpy xxhash
python scripts/textures.py extract textures
```

writes all 2,696 textures of both games as `<id>_<width>x<height>.png` in half a minute: `coo`, `gos`, and beside those
folders the ones both games have. They are as the games store them, many upside down; a picture for one has to be the same way
round. Change one, put it in a folder in `mods`, done. The disc has to be mounted, which the launcher does.

Not among them: the disc's menu, movies, and the font.

## An HD pack from your disc

```
python scripts/textures.py upscaler
python scripts/textures.py hd
```

The first fetches [Real-ESRGAN](https://github.com/xinntao/Real-ESRGAN) (BSD-3-Clause) and the model 4x-UltraSharp by Kim2091
(CC BY-NC-SA 4.0, from [Upscayl](https://github.com/upscayl/upscayl)) into `upscaler`. The second makes `mods\HD textures`
with them: each texture twice as wide and high, as DDS. It took half an hour on a Radeon RX 6700 XT, and 1.3 GB. Stopped,
it goes on where it was; `--limit 40` makes a few to look at first. `--upscaler` and `--model` take another model for the same program.

What it gives depends on the internal resolution (Graphics). These games look at most of a level from afar: at 1080p the
extra texels are drawn on what is near and on the health bar, at 4K on most of the walls and floors.

The pack is made from the game: it is yours, not to be passed on, and this project gives none out.

How it does it: most of these textures are the PSP games', stored at twice or four times their size without anything added,
some just texel by texel. An upscaler takes such a picture for one that is meant to be soft and gives it back soft. So the
size of the detail is measured first, by making the picture smaller and seeing whether anything is lost; the upscaler gets it
at that size. No smaller than half, though, but for those made big texel by texel: from a quarter it invents things. Then the colours are set back to the game's, a texture that repeats still meets at its
edges, and transparency is made bigger by itself. The 1080p drawings of the galleries and load screens stay as they are.
