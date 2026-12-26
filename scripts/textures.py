#!/usr/bin/env python3
"""textures.py - the games' textures from your own disc: written out as pictures, or made into an HD pack.

    python scripts/textures.py extract <folder>     every texture as <id>_<width>x<height>.png
    python scripts/textures.py upscaler             fetches Real-ESRGAN and the 4x-UltraSharp model into upscaler/
    python scripts/textures.py hd                   makes mods/HD textures with them: half an hour, 1.3 GB

Needs Pillow, NumPy and xxhash (pip install pillow numpy xxhash). What it makes comes from the game: it is yours, and not to
be passed on. docs/MODS.md says how the pictures get into the games.

Every texture is DXT5, named by the id the port gives it (ps3recomp's rsx_tex_replace.h): the XXH64 of its first level, with
its size and format as the seed. Many are the PSP games' textures made twice as big, or four times: 512 texels wide with 256
texels' worth of detail. An upscaler given those sees a soft picture and leaves it soft, so each is first brought back to the
size of its detail (detail()), and made big from there.
"""
import argparse
import concurrent.futures
import glob
import hashlib
import io
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import time
import urllib.request
import zipfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
UPSCALER = os.path.join(ROOT, "upscaler")
EXE = "realesrgan-ncnn-vulkan.exe"
MODEL = "ultrasharp-4x"
ZIP = ("https://github.com/xinntao/Real-ESRGAN/releases/download/v0.2.5.0/realesrgan-ncnn-vulkan-20220424-windows.zip",
       "abc02804e17982a3be33675e4d471e91ea374e65b70167abc09e31acb412802d")
MODELS = "https://raw.githubusercontent.com/upscayl/upscayl/main/resources/models/"
MODEL_SHA = {"ultrasharp-4x.bin": "fb3e279d40d4cddb44db4e684d59e68d0aa39852c8cc14dc3f23ccc7e6eee9c1",
             "ultrasharp-4x.param": "0136ca83686809a8f17f7111f11b951e8db93610e24b7f4137c9ffe4dbc4a806"}
GAMES = ("coo", "gos")
# The buttons: port/button_icons.cpp draws these at twice the size, and an upscaler frays the signs on them.
BUTTONS = (0x015bc1426844b864, 0x1ef6693a85cf9358, 0x20baf50470d6e202, 0x498a081f22a0348c, 0x4f0340e1afa87c11,
           0x98bba0dca2b00402, 0xa476762e0be8e2a8, 0xaf44b59d3a4fa1e0, 0xbb8b2e1fd3d5c52d, 0xc8f686a229e075d7,
           0xf450d1d00e8b3546)
DXT5 = 0x88
PAD = 16              # texels of the picture's other side, or its own edge mirrored, around what the upscaler gets
BATCH = 40


def die(msg):
    sys.exit("textures.py: " + msg)


def dds(w, h, blocks):
    """A DXT5 picture of one level, as Pillow reads it."""
    head = struct.pack("<7I44x", 124, 0x81007, h, w, len(blocks), 0, 1) + struct.pack("<2I4s5I", 32, 4, b"DXT5", 0, 0, 0, 0, 0)
    return Image.open(io.BytesIO(b"DDS " + head + struct.pack("<5I", 0x1000, 0, 0, 0, 0) + blocks)).convert("RGBA")


def textures(disc):
    """{id: (width, height, blocks, games)} of every DXT5 texture in the pack files."""
    out, seen = {}, {}
    for game in GAMES:
        files = sorted(glob.glob(os.path.join(disc, "USRDIR", "data", game, "packfiles", "**", "*.bin"), recursive=True))
        if not files:
            die("no pack files of %s under %s" % (game, disc))
        for path in files:
            size = os.path.getsize(path)
            with open(path, "rb", buffering=0) as f:
                f.read(0x40)
                table = f.read(16 * 20000)
                entries = []
                for i in range(len(table) // 16):       # name, offset, size, type; no count, so until one makes no sense
                    name, at, n, kind = struct.unpack_from(">4I", table, 16 * i)
                    if name == 0xCCCCCCCC or at + n > size or kind > 200 or (i and at < 0x80):
                        break
                    if kind == 6:
                        entries.append((name, at, n))
                for name, at, n in entries:
                    if (game, name, n) in seen:         # the same in another level's pack
                        continue
                    seen[game, name, n] = 1
                    f.seek(at)
                    d = f.read(n)
                    # A GTF inside: its texture's record is 0x18 after the version, its texels at 0x100.
                    v = d.find(b"\x01\x04\x00\x00", 0x40, 0xC0)
                    if d[:4] != b"IDAR" or v < 0 or d[v + 24] != DXT5:
                        continue
                    w, h = struct.unpack_from(">2H", d, v + 32)
                    blocks = d[0x100:0x100 + ((w + 3) // 4) * ((h + 3) // 4) * 16]
                    i = xxhash.xxh64_intdigest(blocks, DXT5 << 48 | w << 24 | h)
                    if i in out:
                        out[i][3].add(game)
                    else:
                        out[i] = (w, h, blocks, {game})
    return out


def folder(root, games):
    return os.path.join(root, *([] if len(games) > 1 else games))


def extract_one(job):
    path, w, h, blocks = job
    dds(w, h, blocks).save(path)


def extract(args):
    found = textures(args.disc)
    jobs = []
    for i, (w, h, blocks, games) in found.items():
        d = folder(args.folder, games)
        os.makedirs(d, exist_ok=True)
        jobs.append((os.path.join(d, "%016x_%dx%d.png" % (i, w, h)), w, h, blocks))
    with concurrent.futures.ProcessPoolExecutor(args.jobs) as ex:
        list(ex.map(extract_one, jobs, chunksize=16))
    print("%d textures in %s" % (len(jobs), args.folder))


# ---- the HD pack ----

def detail(rgb):
    """How much smaller the picture can be made with nothing to see gone: 1, 2, or 4; 0 for one with nothing on it.
    What is lost on the way down and up again, against how much there is in it. 4 is only for one made big texel by
    texel: a soft one brought down to a quarter comes back with faces and beams that were never there."""
    y = rgb.convert("L")
    a = np.asarray(y, np.float32)
    s = float(a.std())
    if s < 3:
        return 0

    def lost(f, how):
        q = y.resize((y.width // f, y.height // f), Image.BOX).resize(y.size, how)
        return float(np.abs(np.asarray(q, np.float32) - a).mean()) / s

    if min(y.size) >= 128 and lost(4, Image.NEAREST) < 0.02:
        return 4
    return 2 if min(y.size) >= 64 and min(lost(2, Image.BICUBIC), lost(2, Image.NEAREST)) < 0.12 else 1


def _to565(c):
    return np.rint(np.clip(c, 0, 255) * (31 / 255, 63 / 255, 31 / 255)).astype(np.int32)


def _from565(q):
    return np.stack([q[..., 0] << 3 | q[..., 0] >> 2, q[..., 1] << 2 | q[..., 1] >> 4, q[..., 2] << 3 | q[..., 2] >> 2], -1)


def _flat_ends(bits):
    """For each value of a channel, the two ends whose colour a third of the way along is nearest to it."""
    v = np.arange(1 << bits)
    v = v << 8 - bits | v >> 2 * bits - 8
    mix = (2 * v[:, None] + v[None]) / 3 + np.abs(v[:, None] - v[None]) * 0.003      # ends far apart only when it pays
    best = np.array([np.abs(mix - c).argmin() for c in range(256)])
    return np.stack([best >> bits, best & (1 << bits) - 1], -1)


def bc1(rgb):
    """The colour blocks of DXT1 and DXT5, with four colours each. Pillow's own are off by up to 6 of 255 where a picture is
    one colour, which shows as a tint."""
    h, w = rgb.shape[:2]
    a = np.pad(rgb, ((0, -h % 4), (0, -w % 4), (0, 0)), "edge").astype(np.float32)
    b = a.reshape(a.shape[0] // 4, 4, a.shape[1] // 4, 4, 3).swapaxes(1, 2).reshape(-1, 16, 3)
    mean = b.mean(1)
    d = b - mean[:, None]
    axis = d[np.arange(len(b)), (d ** 2).sum(2).argmax(1)]              # the line through the block's colours
    cov = np.einsum("nki,nkj->nij", d, d)
    for _ in range(6):
        axis = np.einsum("nij,nj->ni", cov, axis)
        axis /= np.linalg.norm(axis, axis=1, keepdims=True) + 1e-9
    along = np.einsum("nki,ni->nk", d, axis)
    ends = [mean + axis * along.max(1)[:, None], mean + axis * along.min(1)[:, None]]
    best_err = np.full(len(b), np.inf, np.float32)
    best = np.zeros((len(b), 2, 3), np.int32)
    best_i = np.zeros((len(b), 16), np.uint8)
    part = np.array([1, 0, 2 / 3, 1 / 3], np.float32)                   # of the first end, by index

    def trial(q0, q1):
        c0, c1 = _from565(q0).astype(np.float32), _from565(q1).astype(np.float32)
        colours = c0[:, None] * part[None, :, None] + c1[:, None] * (1 - part)[None, :, None]
        far = ((b[:, :, None] - colours[:, None]) ** 2).sum(3)
        i = far.argmin(2).astype(np.uint8)
        err = far.min(2).sum(1)
        better = err < best_err
        best_err[better], best_i[better] = err[better], i[better]
        best[better] = np.stack([q0, q1], 1)[better]
        return i

    r, g = _flat_ends(5), _flat_ends(6)
    c = np.rint(mean).astype(np.int32)
    trial(*(np.stack([r[c[:, 0], k], g[c[:, 1], k], r[c[:, 2], k]], -1) for k in (0, 1)))
    for _ in range(3):
        i = trial(_to565(ends[0]), _to565(ends[1]))
        t = part[i]                                                     # the ends that fit these indices best
        aa, bb, ab = (t * t).sum(1), ((1 - t) ** 2).sum(1), (t * (1 - t)).sum(1)
        det = aa * bb - ab * ab
        x, y = np.einsum("nk,nki->ni", t, b), np.einsum("nk,nki->ni", 1 - t, b)
        ok = det > 1e-3
        det = np.where(ok, det, 1)[:, None]
        ends = [np.where(ok[:, None], (x * bb[:, None] - y * ab[:, None]) / det, ends[0]),
                np.where(ok[:, None], (y * aa[:, None] - x * ab[:, None]) / det, ends[1])]
    v = best[:, :, 0] << 11 | best[:, :, 1] << 5 | best[:, :, 2]
    swap, same = v[:, 0] < v[:, 1], v[:, 0] == v[:, 1]                  # the first is the larger one: four colours, no hole
    v[swap] = v[swap][:, ::-1]
    best_i[swap] ^= 1
    best_i[same] = 0
    out = np.zeros(len(b), np.dtype([("ends", "<u2", 2), ("i", "<u4")]))
    out["ends"] = v
    out["i"] = (best_i.astype(np.uint32) << np.arange(0, 32, 2, dtype=np.uint32)).sum(1)
    return out.tobytes()


def repeats(a, axis):
    """Whether the picture goes on at its other side: the step across the seam is like the steps inside."""
    a = np.moveaxis(a.astype(np.float32), axis, 0)
    return float(np.abs(a[0] - a[-1]).mean()) <= 1.5 * float(np.abs(np.diff(a, axis=0)).mean()) + 1


def prepare(job):
    """The picture the upscaler gets, brought back to its detail and padded; and what finish() needs."""
    i, w, h, blocks, src = job
    im = dds(w, h, blocks)
    rgb = im.convert("RGB")
    f = detail(rgb)
    if not f:
        return i, 0, None
    a = np.asarray(rgb)
    ways = ["wrap" if repeats(a, k) else "symmetric" for k in (0, 1)]
    small = np.asarray(rgb.resize((w // f, h // f), Image.BOX) if f > 1 else rgb)
    small = np.pad(small, ((PAD, PAD), (0, 0), (0, 0)), ways[0])
    small = np.pad(small, ((0, 0), (PAD, PAD), (0, 0)), ways[1])
    Image.fromarray(small).save(os.path.join(src, "%016x.png" % i))
    return i, f, None


def again(job):
    """A second pass for a picture of a quarter's detail: the first gave it the size it had, this is for twice that."""
    i, w, h, blocks, made, src = job
    im = Image.open(os.path.join(made, "%016x.png" % i)).convert("RGB")
    im.resize((im.width // 2, im.height // 2), Image.BOX).save(os.path.join(src, "%016x.png" % i))


def finish(job):
    """The upscaler's picture to a DDS of twice the texture's size, with all its levels."""
    i, w, h, blocks, f, made, path = job
    base = dds(w, h, blocks)
    im = Image.open(os.path.join(made, "%016x.png" % i)).convert("RGB")
    # what is around it goes: PAD texels of the picture handed over, w // f of which are the texture
    k = im.width / (w // f + 2 * PAD)
    c = round(PAD * k)
    im = im.crop((c, c, im.width - c, im.height - c)).resize((w * 2, h * 2), Image.BOX if im.width - 2 * c > w * 2 else Image.BICUBIC)
    a = np.asarray(im, np.float32)
    # Its colours are the game's: what differs once both are as small as what was handed over is taken back out.
    small = (w // f, h // f)
    d = np.asarray(base.convert("RGB").resize(small, Image.BOX), np.float32) - np.asarray(im.resize(small, Image.BOX), np.float32)
    d = np.stack([np.asarray(Image.fromarray(d[..., n]).resize((w * 2, h * 2), Image.BICUBIC)) for n in range(3)], -1)
    im = Image.fromarray(np.clip(a + d + 0.5, 0, 255).astype(np.uint8))
    alpha = base.getchannel("A")
    solid = alpha.getextrema()[0] >= 250
    if not solid:
        im.putalpha(alpha.resize((w * 2, h * 2), Image.BICUBIC))
    levels, bw, bh, data = 0, w * 2, h * 2, b""
    while True:
        b = io.BytesIO()
        level = im if not levels else Image.merge(im.mode, [ch.resize((bw, bh), Image.BOX) for ch in im.split()])
        blocks = bc1(np.asarray(level.convert("RGB")))
        if not solid:                               # Pillow's transparency, and these colours after it, block by block
            level.save(b, "DDS", pixel_format="DXT5")
            both = np.frombuffer(b.getvalue(), np.uint8, len(blocks) * 2, 128).reshape(-1, 16).copy()
            both[:, 8:] = np.frombuffer(blocks, np.uint8).reshape(-1, 8)
            blocks = both.tobytes()
        data += blocks
        levels += 1
        if bw == bh == 1:
            break
        bw, bh = max(bw // 2, 1), max(bh // 2, 1)
    head = struct.pack("<7I44x", 124, 0xA1007, h * 2, w * 2, w * h * 4 // (2 if solid else 1), 0, levels) + struct.pack(
        "<2I4s5I", 32, 4, b"DXT1" if solid else b"DXT5", 0, 0, 0, 0, 0) + struct.pack("<5I", 0x401008, 0, 0, 0, 0)
    with open(path + ".part", "wb") as o:
        o.write(b"DDS " + head + data)
    os.replace(path + ".part", path)
    return len(data) + 128


def upscale(args, src, made):
    r = subprocess.run([os.path.join(args.upscaler, EXE), "-i", src, "-o", made, "-s", "4", "-n", args.model,
                        "-m", os.path.join(args.upscaler, "models"), "-f", "png"], capture_output=True, text=True,
                       creationflags=getattr(subprocess, "BELOW_NORMAL_PRIORITY_CLASS", 0))
    left = [n for n in os.listdir(src) if not os.path.isfile(os.path.join(made, n))]
    if left:
        die("the upscaler made nothing of %d pictures:\n%s" % (len(left), r.stderr[-800:]))


def hd(args):
    if not os.path.isfile(os.path.join(args.upscaler, EXE)):
        die("no upscaler in %s: python scripts/textures.py upscaler fetches it" % args.upscaler)
    found = textures(args.disc)
    jobs, had, left = [], 0, 0
    for i, (w, h, blocks, games) in found.items():
        d = folder(args.out, games)
        path = os.path.join(d, "%016x.dds" % i)
        if args.only and "%016x" % i not in args.only:
            continue
        if i in BUTTONS or max(w, h) > args.most or min(w, h) < 32 or (w | h) & 3:     # the 2048s are drawings already at the screen's size
            left += 1
        elif os.path.isfile(path):
            had += 1
        else:
            jobs.append((w * h, i, w, h, blocks, path))
            os.makedirs(d, exist_ok=True)
    jobs.sort(key=lambda j: j[1])        # sizes mixed, so that each batch takes as long as the next
    if args.limit:
        jobs = jobs[::max(len(jobs) // args.limit, 1)][:args.limit]
    print("%d textures to make, %d there already, %d left as they are" % (len(jobs), had, left), flush=True)
    t0, done, total, size, plain, by = time.time(), 0, sum(j[0] for j in jobs), 0, 0, {1: 0, 2: 0, 4: 0}
    with concurrent.futures.ProcessPoolExecutor(args.jobs) as ex:
        for at in range(0, len(jobs), BATCH):
            part = jobs[at:at + BATCH]
            with tempfile.TemporaryDirectory(prefix="origins-hd-") as tmp:
                src, made, src2, made2 = (os.path.join(tmp, n) for n in ("in", "out", "in2", "out2"))
                for d in (src, made, src2, made2):
                    os.mkdir(d)
                scale = {i: f for i, f, _ in ex.map(prepare, [(j[1], j[2], j[3], j[4], src) for j in part])}
                if os.listdir(src):
                    upscale(args, src, made)
                quarter = [j for j in part if scale[j[1]] == 4]
                if quarter:
                    list(ex.map(again, [(j[1], j[2], j[3], j[4], made, src2) for j in quarter]))
                    upscale(args, src2, made2)
                size += sum(ex.map(finish, [(j[1], j[2], j[3], j[4], scale[j[1]], made2 if scale[j[1]] == 4 else made, j[5])
                                            for j in part if scale[j[1]]]))
            for f in scale.values():
                if f:
                    by[f] += 1
                else:
                    plain += 1
            done += sum(j[0] for j in part)
            t = time.time() - t0
            print("%d of %d, %d MB, %d:%02d, about %d min left" % (min(at + BATCH, len(jobs)), len(jobs), size >> 20, t // 60,
                  t % 60, round(t / done * (total - done) / 60)), flush=True)
    print("in %s: from the size they have %d, from half %d, from a quarter %d; %d of one colour left as they are" % (
        args.out, by[1], by[2], by[4], plain))


def fetch(url, sha):
    print("fetching " + url, flush=True)
    data = urllib.request.urlopen(url).read()
    if hashlib.sha256(data).hexdigest() != sha:
        die("not the file it was: " + url)
    return data


def upscaler(args):
    os.makedirs(os.path.join(args.upscaler, "models"), exist_ok=True)
    with zipfile.ZipFile(io.BytesIO(fetch(*ZIP))) as z:
        for n in (EXE, "vcomp140.dll"):
            with z.open(n) as i, open(os.path.join(args.upscaler, n), "wb") as o:
                shutil.copyfileobj(i, o)
    for n, sha in MODEL_SHA.items():
        with open(os.path.join(args.upscaler, "models", n), "wb") as o:
            o.write(fetch(MODELS + n, sha))
    print("in %s. Real-ESRGAN is BSD-3-Clause; 4x-UltraSharp, by Kim2091, is CC BY-NC-SA 4.0." % args.upscaler)


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--disc", default=os.path.join(ROOT, "vfs", "PS3_GAME"), help="the disc's PS3_GAME folder (vfs/PS3_GAME)")
    p.add_argument("--jobs", type=int, default=max((os.cpu_count() or 4) // 2, 1), help="programs at once for the pictures")
    s = p.add_subparsers(dest="cmd", required=True)
    e = s.add_parser("extract", help="every texture as a PNG")
    e.add_argument("folder")
    e.set_defaults(run=extract)
    e = s.add_parser("hd", help="an HD pack; goes on where it was stopped")
    e.add_argument("--out", default=os.path.join(ROOT, "mods", "HD textures"))
    e.add_argument("--upscaler", default=UPSCALER, help="the folder with %s and models" % EXE)
    e.add_argument("--model", default=MODEL)
    e.add_argument("--most", type=int, default=1024, help="textures with a longer side stay as they are")
    e.add_argument("--limit", type=int, default=0, help="only so many, taken from all sizes: a try")
    e.add_argument("--only", nargs="*", help="only these ids")
    e.set_defaults(run=hd)
    e = s.add_parser("upscaler", help="fetches the upscaler and its model")
    e.add_argument("--upscaler", default=UPSCALER)
    e.set_defaults(run=upscaler)
    args = p.parse_args()
    if args.cmd != "upscaler":
        load()
        if not os.path.isdir(args.disc):
            die("no %s: is the disc image mounted? Start Origins-R once, or give --disc" % args.disc)
    args.run(args)


def load():
    global Image, np, xxhash
    try:
        import numpy as np
        import xxhash
        from PIL import Image
    except ImportError as e:
        die("%s is missing: pip install pillow numpy xxhash" % e.name)


if __name__ == "__main__":
    main()
else:
    load()      # a worker
