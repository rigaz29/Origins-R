#!/usr/bin/env python3
"""package.py - a release: one zip that holds nothing of the game, and builds the games' code on the player's PC.

    python scripts/package.py ffmpeg [--mingw DIR]   the small FFmpeg a release carries, from its source -> build-ffmpeg/
    python scripts/package.py release [--test]       build, put together, look for the game in it, try its Kit, zip -> dist/

Nothing is uploaded. The zip has Origins-R.exe with the libraries it loads, the licenses, and kit/: python.org's
embeddable Python, clang-cl and lld-link, and the files of this tree that turn a player's disc into the three DLLs
(scripts/kit.py). `release` stops if any file is the game's or made from it, holds a PS3 key, or names this PC, and if
the Kit, run as the launcher runs it, does not build the DLLs. audit.txt says what was looked for and found.
"""
import argparse
import ast
import concurrent.futures
import json
import os
import re
import shutil
import subprocess
import sys
import tarfile
import textwrap
import time
import zipfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import check_repo  # noqa: E402
import kit  # noqa: E402
import origins as o  # noqa: E402

DIST = os.path.join(o.ROOT, "dist")
VC_DLLS = ("msvcp140.dll", "vcruntime140.dll", "vcruntime140_1.dll")
SDL3_VERSION = "3.4.22"
FSR_VERSION = "2.4.0"   # AMD's FSR SDK: its signed DLLs, as they are
FSR_SHA256 = {"amd_fidelityfx_loader_dx12.dll": "e2191d3c0828be45eb8affd4e3ec0378f2293adc345b772a7170edcf3b021ecb",
              "amd_fidelityfx_upscaler_dx12.dll": "aad4fccccb29084a655f9a4f9f613bd22c8c03fb4a0f8840148cc6543b4ccace"}

# FFmpeg with the decoders the runtime asks for (libs/codec) and nothing else.
FFMPEG_VERSION = "8.1.3"
FFMPEG_TARBALL = "ffmpeg-%s.tar.xz" % FFMPEG_VERSION
FFMPEG_URL = "https://ffmpeg.org/releases/" + FFMPEG_TARBALL
FFMPEG_SHA256 = "7138d28c96d9d3e3af4ee3d8cad72741f8ffb40da90c1112235dea3ecd3178a3"
FFMPEG_DLLS = (("libavcodec", "avcodec-62.dll"), ("libavutil", "avutil-60.dll"))
FFMPEG_CONFIGURE = ("--arch=x86_64", "--target-os=mingw32", "--prefix=/ffmpeg", "--cc=gcc",
                    "--disable-everything", "--disable-autodetect", "--disable-programs", "--disable-doc", "--disable-debug",
                    "--disable-network", "--disable-static", "--enable-shared", "--disable-avdevice", "--disable-avformat",
                    "--disable-avfilter", "--disable-swresample", "--disable-swscale", "--enable-decoder=h264",
                    "--enable-decoder=mpeg2video", "--enable-decoder=atrac3p", "--extra-ldflags=-static")
FFMPEG_HOME = os.path.join(o.ROOT, "build-ffmpeg")

# python.org's embeddable package, unpacked in ../python-embed/<version>
PYTHON = "3.14.9"
PYTHON_PTH = "python314._pth"
PYTHON_SHA256 = "3c01d7cfc666f746a6f064f60fb2156ab0ec464d3d738ab796371a46a9bb24a2"   # python-3.14.9-embed-amd64.zip
LLVM_PROGRAMS = ("clang-cl.exe", "lld-link.exe")
LLVM_LICENSES = ("llvm", "clang", "lld")   # llvm-project's, in ../llvm-license/llvmorg-<version>/<part>/LICENSE.TXT
# What kit.py starts; what these import goes along.
KIT_TOOLS = ("ppu_loader.py", "ppu_lifter.py", "wrap_spu_elf.py", "spu_lifter.py", "build_spu_workloads.py", "spu_elf.py")
KIT_FILES = ("scripts/kit.py", "scripts/origins.py", "scripts/hooks_coo.json", "scripts/hooks_gos.json", "port/game_module.c",
             "port/game_module.h")
NOT_SYSTEM = re.compile(r"(msvcp|vcruntime|vcomp|concrt|mfc|libgcc|libstdc|libwinpthread|dxcompiler|dxil|amd_fidelityfx|avcodec|avutil|swres|SDL3)", re.I)


def git(cwd, *a):
    return subprocess.run(["git", "-C", cwd] + list(a), stdout=subprocess.PIPE, text=True, check=True).stdout.strip()


def version():
    with open(os.path.join(o.ROOT, "port", "version.h"), encoding="utf-8") as f:
        return re.search(r'#define\s+ORIGINS_VERSION\s+"([^"]+)"', f.read()).group(1)


# ---------------------------------------------------------------------------
# FFmpeg
# ---------------------------------------------------------------------------

def cmd_ffmpeg(args):
    tarball = next((p for p in (os.path.join(FFMPEG_HOME, FFMPEG_TARBALL), o.beside("ffmpeg-release", FFMPEG_TARBALL))
                    if os.path.isfile(p)), None)
    if not tarball or o.sha256(tarball) != FFMPEG_SHA256:
        o.die("download %s into %s" % (FFMPEG_URL, FFMPEG_HOME))
    # Git for Windows' bash: the one in System32 is WSL's
    sh, d = "", os.path.dirname(shutil.which("git") or "")
    while not os.path.isfile(sh) and d != os.path.dirname(d):
        d = os.path.dirname(d)
        sh = os.path.join(d, "bin", "bash.exe")
    env = dict(os.environ)
    if args.mingw:
        env["PATH"] = os.path.join(os.path.abspath(args.mingw), "bin") + os.pathsep + env["PATH"]
    missing = [t for t in ("gcc", "nasm", "mingw32-make") if not shutil.which(t, path=env["PATH"])]
    if missing or not os.path.isfile(sh):
        o.die("not on PATH: %s (a MinGW-w64 build with nasm: --mingw)" % (", ".join(missing) or "Git's bash"))
    src = os.path.join(FFMPEG_HOME, "ffmpeg-" + FFMPEG_VERSION)
    if not os.path.isfile(os.path.join(src, "configure")):
        with tarfile.open(tarball, "r:xz") as t:
            t.extractall(FFMPEG_HOME, filter="data")
    tmp = os.path.join(FFMPEG_HOME, "tmp")
    os.makedirs(tmp, exist_ok=True)
    env["TMPDIR"] = "/%s%s" % (tmp[0].lower(), tmp[2:].replace("\\", "/"))   # configure wants a POSIX path
    for cmd in ("./configure " + " ".join(FFMPEG_CONFIGURE), "mingw32-make -j%d" % o.free_jobs(400)):
        if o.run([sh, "-c", cmd], cwd=src, env=env):
            o.die("failed: " + cmd[:40])
    for lib, dll in FFMPEG_DLLS:
        shutil.copy2(os.path.join(src, lib, dll), FFMPEG_HOME)
    shutil.copy2(os.path.join(src, "COPYING.LGPLv2.1"), FFMPEG_HOME)
    shutil.copy2(tarball, os.path.join(FFMPEG_HOME, FFMPEG_TARBALL)) if os.path.dirname(tarball) != FFMPEG_HOME else None
    gcc = subprocess.run([shutil.which("gcc", path=env["PATH"]), "--version"], stdout=subprocess.PIPE, text=True).stdout.splitlines()[0]
    with open(os.path.join(FFMPEG_HOME, "FFmpeg-build.txt"), "w", encoding="utf-8") as f:
        f.write("FFmpeg %s, unchanged, from %s\nSHA-256 of that file: %s\n\nBuilt with %s:\n\n./configure %s\nmake\n"
                % (FFMPEG_VERSION, FFMPEG_URL, FFMPEG_SHA256, gcc, " ".join(FFMPEG_CONFIGURE)))
    return 0


# ---------------------------------------------------------------------------
# the Kit's folder
# ---------------------------------------------------------------------------

def python_files(entries, folder):
    """The .py files of folder that entries import or name, and what those do."""
    seen, todo = [], list(entries)
    while todo:
        p = todo.pop()
        if p in seen:
            continue
        seen.append(p)
        with open(p, encoding="utf-8") as f:
            tree = ast.parse(f.read(), p)
        for node in ast.walk(tree):
            names = []
            if isinstance(node, ast.Import):
                names = [a.name.split(".")[0] for a in node.names]
            elif isinstance(node, ast.ImportFrom) and node.module and node.level == 0:
                names = [node.module.split(".")[0]]
            elif isinstance(node, ast.Constant) and isinstance(node.value, str) and re.fullmatch(r"[\w.-]+\.py", node.value):
                names = [node.value[:-3]]
            for n in names:
                if os.path.isdir(os.path.join(folder, n)) and not os.path.isfile(os.path.join(folder, n + ".py")):
                    o.die("%s imports the package %s: the Kit takes single files" % (p, n))
                if os.path.isfile(os.path.join(folder, n + ".py")):
                    todo.append(os.path.join(folder, n + ".py"))
    return seen


def kit_headers():
    """The files of this tree clang includes for the sources of the DLLs, those lifted here."""
    llvm = kit.llvm_bin()
    resource = os.path.normcase(os.path.join(os.path.dirname(llvm), "lib", "clang"))
    made = tuple(os.path.normcase(p) + os.sep for p in (o.RECOMPILED, o.SPU, o.BUILD))
    root = os.path.normcase(o.ROOT) + os.sep

    def includes(s):
        r = subprocess.run([os.path.join(llvm, "clang-cl.exe")] + kit.flags(s[0], s[2], s[1]) + ["/E", "/showIncludes", s[2]],
                           stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
        text = r.stderr.decode("utf-8", "replace")
        if r.returncode:
            o.die("%s does not preprocess: %s" % (s[2], text[-1500:]))
        return re.findall(r"Note: including file:\s*(.+?)\r?\n", text)

    seen, src = {}, []
    for s in kit.sources(o.BUILD):   # a program's lifted files all include the same: the first ones and the last
        seen[s[:2]] = seen.get(s[:2], 0) + 1
        if s[0] == "spu" or seen[s[:2]] <= 6:
            src.append(s)
    keep = set()
    with concurrent.futures.ThreadPoolExecutor(max_workers=os.cpu_count() or 4) as ex:
        for paths in ex.map(includes, src):
            for p in paths:
                p = os.path.abspath(p)
                low = os.path.normcase(p)
                if low.startswith(resource) or low.startswith(made):
                    continue
                if not low.startswith(root):
                    o.die("%s is included from outside this tree and clang" % p)
                keep.add(p[len(root):].replace(os.sep, "/"))
    return keep


def digest(folder):
    """The Kit's id: the path and SHA-256 of each file in it."""
    import hashlib
    h = hashlib.sha256()
    for r in sorted(os.path.relpath(os.path.join(d, f), folder).replace(os.sep, "/") for d, _, fs in os.walk(folder) for f in fs):
        if r != kit.KIT_ID and "__pycache__" not in r:
            h.update(("%s %s\n" % (r, o.sha256(os.path.join(folder, r)))).encode())
    return h.hexdigest()


def llvm_version(llvm):
    text = subprocess.run([os.path.join(llvm, "clang-cl.exe"), "--version"], stdout=subprocess.PIPE, text=True).stdout
    m = re.search(r"clang version (\S+)(?: \(\S+ ([0-9a-f]{40})\))?", text)
    return m.group(1), m.group(2) or "?"


def kit_tree(out):
    rel = kit_headers() | set(KIT_FILES)
    rel |= set(os.path.relpath(p, o.ROOT).replace(os.sep, "/") for p in python_files([os.path.join(o.TOOLS, t) for t in KIT_TOOLS], o.TOOLS))
    rel |= set(os.path.relpath(p, o.ROOT).replace(os.sep, "/") for p in kit.files_in(kit.KIT_DIR, "**/*", True) if os.path.isfile(p))
    for r in sorted(rel):
        os.makedirs(os.path.dirname(os.path.join(out, r)), exist_ok=True)
        shutil.copyfile(os.path.join(o.ROOT, r), os.path.join(out, r))
    py = o.beside("python-embed", PYTHON)
    if not os.path.isfile(os.path.join(py, PYTHON_PTH)):
        o.die("no embeddable Python in %s: python.org's python-%s-embed-amd64.zip, unpacked" % (py, PYTHON))
    os.makedirs(os.path.join(out, "python"))
    for n in os.listdir(py):
        if os.path.isfile(os.path.join(py, n)) and n != PYTHON_PTH:
            shutil.copyfile(os.path.join(py, n), os.path.join(out, "python", n))
    # its search path, and nothing else of the player's: with this file Python ignores any other one and the environment
    with open(os.path.join(out, "python", PYTHON_PTH), "w", encoding="utf-8", newline="\r\n") as f:
        f.write("python314.zip\n.\n..\\scripts\n..\\ps3recomp\\tools\n")
    llvm = kit.llvm_bin()
    os.makedirs(os.path.join(out, "llvm", "bin"))
    for t in LLVM_PROGRAMS:
        shutil.copyfile(os.path.join(llvm, t), os.path.join(out, "llvm", "bin", t))
    inc = kit.files_in(os.path.join(os.path.dirname(llvm), "lib", "clang"), "*/include")
    if len(inc) != 1:
        o.die("not one clang resource folder: %s" % inc)
    shutil.copytree(inc[0], os.path.join(out, "llvm", os.path.relpath(inc[0], os.path.dirname(llvm))))
    value = digest(out)
    with open(os.path.join(out, kit.KIT_ID), "w", encoding="ascii") as f:
        f.write(value + "\n")
    o.say("kit: %d files of this tree, id %s" % (len(rel), value[:16]))
    return value


# ---------------------------------------------------------------------------
# what must not be in it
# ---------------------------------------------------------------------------

BAD_NAMES = {"eboot.bin", "param.sfo", "local.json", "built.txt", "lifted.txt", "disc.txt"}
BAD_TYPES = {".elf", ".self", ".sprx", ".prx", ".pkg", ".rap", ".rif", ".edat", ".sdat", ".psarc", ".iso", ".pup", ".bik", ".pam",
             ".at3", ".dds", ".gtf", ".png", ".jpg", ".pad", ".map", ".obj", ".lib", ".pdb", ".exp", ".stamp", ".wad"}
BAD_FOLDERS = {"analysis", "game-code", "gamedata", "generated_spu", "logs", "recompiled", "spu", "vfs", "work", "mods", "module"}
# How much of the decrypted programs a file may share. This port's own files: less than 256 bytes in a row, 1 KB in all.
# The makers' binaries have the tables of libraries the games use too (zlib, the C library): 16 KB and 64 KB.
OURS, THEIRS = (256, 1024), (16384, 65536)


def elf_windows():
    """Every 64 bytes at every 32nd offset of the three programs, but padding: window -> (program, offset)."""
    index, data = {}, {}
    for prog in o.PROGRAMS:
        with open(o.need_elf(prog), "rb") as f:
            data[prog] = b = f.read()
        for i in range(0, len(b) - 64, 32):
            w = b[i:i + 64]
            if len(set(w)) > 8:
                index.setdefault(w, (prog, i))
    return index, data


def shared_runs(path, index, data):
    """[(offset, length)] of what the file has in common with a program: a run of 96 bytes or more cannot be missed."""
    with open(path, "rb") as f:
        b = f.read()
    runs, i, n, get = [], 0, len(b), index.get
    while i <= n - 64:
        hit = get(b[i:i + 64])
        if hit is None:
            i += 1
            continue
        d, t = data[hit[0]], hit[1]
        s, e, u = i, i + 64, t + 64
        while s > 0 and t > 0 and b[s - 1] == d[t - 1]:
            s, t = s - 1, t - 1
        while e < n and u < len(d) and b[e] == d[u]:
            e, u = e + 1, u + 1
        runs.append((s, e - s))
        i = e
    return runs


_INDEX = None


def _runs_of(path):
    global _INDEX
    if _INDEX is None:
        _INDEX = elf_windows()
    return path, shared_runs(path, *_INDEX)


def audit(stage):
    """Every file of the release, looked at for the game, a key and this PC. Returns (what was found, problems)."""
    files = sorted(os.path.join(d, f) for d, _, fs in os.walk(stage) for f in fs)
    makers = tuple(os.path.join(stage, "kit", d) + os.sep for d in ("python", "llvm"))

    def theirs(p):
        return p.startswith(makers) or (os.path.dirname(p) == stage and p.lower().endswith(".dll"))
    needles = {}
    for n in filter(None, (o.ROOT, os.path.expanduser("~"), os.environ.get("USERNAME", ""), git(o.ROOT, "log", "-1", "--format=%ae"),
                           git(o.ROOT, "log", "-1", "--format=%an"))):
        for v in (n, n.replace("\\", "/")):
            for enc in ("utf-8", "utf-16-le"):
                needles[v.lower().encode(enc)] = n
    system32 = kit.SYSTEM32
    readobj = os.path.join(os.path.dirname(shutil.which("clang-cl", path=o.toolchain_env()["PATH"])), "llvm-readobj.exe")
    bad, marks = [], 0
    for p in files:
        rel = os.path.relpath(p, stage)
        parts = [x.lower() for x in rel.split(os.sep)]
        ext = os.path.splitext(parts[-1])[1]
        folders = parts[1:-1] if parts[0] == "kit" else parts[:-1]
        if (folders and folders[0] in BAD_FOLDERS) or parts[-1] in BAD_NAMES or ext in BAD_TYPES or re.match(r"origins_\w+\.dll", parts[-1]):
            bad.append("%s: by its name, a file of the game or made from it" % rel)
        with open(p, "rb") as f:
            data = f.read()
        bad += ["%s: %s, by its first bytes" % (rel, what) for magic, what in check_repo.MAGIC if data.startswith(magic)]
        n = data.count(check_repo.LIFTED_MARK)
        marks = max(marks, n)
        if n > check_repo.LIFTED_MAX:
            bad.append("%s: looks like lifted code" % rel)
        if not theirs(p) and check_repo.has_key(data):
            bad.append("%s: holds a PS3 key" % rel)
        if parts[0] != "licenses":
            low = data.lower()
            for own in (b"github.com/rigaz29", "github.com/rigaz29".encode("utf-16-le")):
                low = low.replace(own, b"")
            bad += ["%s: holds %r" % (rel, n) for n in sorted(set(v for k, v in needles.items() if k in low))]
        if ext in (".exe", ".dll", ".pyd"):
            text = subprocess.run([readobj, "--coff-imports", p], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True).stdout
            for dep in sorted(set(re.findall(r"^\s*Name: (\S+)\s*$", text, re.M))):
                if not os.path.isfile(os.path.join(os.path.dirname(p), dep)) and not dep.lower().startswith(("api-ms-win-", "ext-ms-")) \
                        and (NOT_SYSTEM.match(dep) or not os.path.isfile(os.path.join(system32, dep))):
                    bad.append("%s needs %s, which is not beside it" % (rel, dep))
    # the big ones first: they take the longest
    with concurrent.futures.ProcessPoolExecutor(max_workers=o.free_jobs(900)) as ex:
        found = dict(ex.map(_runs_of, sorted(files, key=lambda p: -os.path.getsize(p)), chunksize=1))
    said = []
    for group, limit, who in ((False, OURS, "this port's files"), (True, THEIRS, "the makers' binaries")):
        best, total = (0, ""), 0
        for p, runs in found.items():
            if not runs or theirs(p) != group:
                continue
            rel, most, n = os.path.relpath(p, stage), max(r[1] for r in runs), sum(r[1] for r in runs)
            total += n
            best = max(best, (most, rel))
            if most >= limit[0] or n >= limit[1]:
                bad.append("%s: %d bytes of the games' programs, %d in a row" % (rel, n, most))
        said.append("%s: %d bytes%s" % (who, total, ", the longest run %d in %s" % best if total else ""))
    return {"files": len(files), "bytes": sum(map(os.path.getsize, files)), "marks": marks, "runs": said}, bad


def try_kit(kit_dir):
    """The packaged Kit, run as the launcher runs it, on this PC's disc: from a folder with [ and ] in its name into one
    with accented letters, which players have. Returns (seconds, the folder with the DLLs)."""
    root = os.path.join(o.ROOT, "logs", "kit-check")
    link = os.path.join(root, "Origins-R [kit]")
    if os.path.isjunction(link):
        os.rmdir(link)
    shutil.rmtree(root, ignore_errors=True)
    home = os.path.join(root, "Usu\u00e1rio \u00e9 [x]")
    os.makedirs(os.path.join(home, "gamedata", "elf"))
    for prog in o.PROGRAMS:   # decrypted before: the decrypting is tried by itself
        shutil.copyfile(o.need_elf(prog), os.path.join(home, "gamedata", "elf", prog + ".elf"))
    subprocess.run(["cmd", "/c", "mklink", "/J", link, kit_dir], check=True, stdout=subprocess.DEVNULL)
    env = {k: v for k, v in os.environ.items() if not k.upper().startswith(("ORIGINS_", "PYTHON", "INCLUDE", "LIB"))}
    env["PATH"] = kit.SYSTEM32
    t0, last, done = time.monotonic(), "", False
    try:
        p = subprocess.Popen([os.path.join(link, "python", "python.exe"), "-E", "-s", "-B", "-X", "utf8",
                              os.path.join(link, "scripts", "kit.py"), "build", "--game", o.disc(), "--home", home, "--keep-work"],
                             stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, encoding="utf-8", errors="replace", env=env,
                             cwd=link, creationflags=subprocess.BELOW_NORMAL_PRIORITY_CLASS)
        for line in p.stdout:
            if line.startswith("@done"):
                done = True
            elif not line.startswith("@progress"):
                last = line.strip()
        p.wait()
    finally:
        os.rmdir(link)   # the junction alone
    code = os.path.join(home, "game-code")
    if not done:
        o.die("the packaged Kit does not build the games' code: %s (%s)" % (last, os.path.join(code, "build.log")))
    return time.monotonic() - t0, code


# ---------------------------------------------------------------------------
# the release
# ---------------------------------------------------------------------------

def filled(name, **values):
    with open(os.path.join(o.ROOT, "packaging", name), encoding="utf-8") as f:
        text = f.read()
    for k, v in values.items():
        text = text.replace("@%s@" % k, v)
    return text


def manifest():
    """recomplauncher.json, for RecompLauncher, once it says of the settings what port/options.cpp does."""
    path = os.path.join(o.ROOT, "recomplauncher.json")
    with open(path, encoding="utf-8") as f:
        m = json.load(f)
    with open(os.path.join(o.ROOT, "port", "options.cpp"), encoding="utf-8") as f:
        text = f.read()
    defaults = {"%s/%s" % k[:2]: k[2] for k in re.findall(r'\{ OPT_\w+, "(\w+)", "(\w+)", "([^"]*)"', text)}
    defaults.update(("keyboard/" + k, v) for k, v in re.findall(r'\{ "(\w+)", "[^"]+", "([^"]+)" \}', text[text.index("k_keys[]"):]))
    values = set(re.findall(r'"([^"]*)"', text))
    said = {}
    for s in m["settings"]:
        said.update(s["defaults"])
        for k, v in [kv for c in s.get("choices", ()) for kv in c["set"].items()]:
            if k not in defaults or v not in values:
                o.die("recomplauncher.json: %s = %s is not in port/options.cpp" % (k, v))
    wrong = [k for k, v in defaults.items() if said.get(k) != v and k != "launcher/after"]   # the launcher's window alone has that
    if wrong:
        o.die("recomplauncher.json: not port/options.cpp's defaults: " + ", ".join(wrong))
    return path


def cmd_release(args):
    ver = version()
    name = "Origins-R-" + ver
    out = os.path.join(DIST, "test" if args.test else ver)
    if args.test:
        shutil.rmtree(out, ignore_errors=True)
    elif os.path.exists(out):
        o.die("%s exists: a version is packaged once, so change port/version.h" % out)
    if not args.test:
        wrong = git(o.ROOT, "status", "--porcelain", "--ignore-submodules=none").splitlines()
        wrong += ["%s: HEAD is not pushed" % r for r in (o.ROOT, o.PS3RECOMP) if not git(r, "branch", "-r", "--contains", "HEAD")]
        if wrong:
            o.die("not a release tree:\n  " + "\n  ".join(wrong))
    launcher_file = manifest()
    ffmpeg = FFMPEG_HOME
    if not all(os.path.isfile(os.path.join(ffmpeg, d)) for _, d in FFMPEG_DLLS):
        o.die("run `package.py ffmpeg` first")
    env = o.toolchain_env()
    dxc = os.path.join(os.environ.get("ProgramFiles(x86)", r"C:\Program Files (x86)"), "Windows Kits", "10", "Redist", "D3D", "x64")
    vc = kit.files_in(os.path.join(env.get("VCTOOLSREDISTDIR", ""), "x64"), "Microsoft.VC*.CRT")
    sdl = o.find_sdl3()
    if not vc or not os.path.isdir(dxc) or not sdl or not sdl.endswith(SDL3_VERSION):
        o.die("this takes Visual Studio's and the Windows SDK's redistributable files, and SDL3 %s in ../sdl3" % SDL3_VERSION)
    fsr = o.find_fsr()
    fsr_license = o.beside("fsr-sdk", "FidelityFX-SDK-" + FSR_VERSION, "docs", "license.md")
    if not fsr or not os.path.isfile(fsr_license) or any(o.sha256(os.path.join(fsr, f)) != h for f, h in FSR_SHA256.items()):
        o.die("this takes AMD's FSR SDK %s, unpacked in ../fsr-sdk" % FSR_VERSION)
    if o.cmd_build(argparse.Namespace(fresh=False, config="Release", define=[], jobs=None, target=None)):
        o.die("the build failed")

    stage = os.path.join(out, name)
    lic = os.path.join(stage, "licenses")
    os.makedirs(lic)
    for folder, names in ((o.BUILD, (o.EXE,)), (vc[-1], VC_DLLS), (dxc, o.DXC_DLLS), (ffmpeg, [d for _, d in FFMPEG_DLLS]),
                          (os.path.join(sdl, "lib", "x64"), ("SDL3.dll",)), (fsr, tuple(FSR_SHA256))):
        for f in names:
            shutil.copy2(os.path.join(folder, f), stage)
    shutil.copyfile(launcher_file, os.path.join(stage, "recomplauncher.json"))
    kit_dir = os.path.join(stage, "kit")
    kit_name = kit_tree(kit_dir)
    llvm = llvm_version(kit.llvm_bin())
    third = os.path.join(o.PS3RECOMP, "third_party")
    texts = [(os.path.join(o.ROOT, "LICENSE"), "Origins-R.txt"), (os.path.join(o.PS3RECOMP, "LICENSE"), "ps3recomp.txt"),
             (os.path.join(ffmpeg, "COPYING.LGPLv2.1"), "FFmpeg-LGPL-2.1.txt"), (os.path.join(ffmpeg, "FFmpeg-build.txt"), "FFmpeg-build.txt"),
             (os.path.join(sdl, "LICENSE.txt"), "SDL3.txt"), (fsr_license, "AMD-FSR-SDK.txt"), (os.path.join(o.beside("python-embed", PYTHON), "LICENSE.txt"), "Python.txt"),
             (os.path.join(third, "zstd", "LICENSE"), "Zstandard.txt"), (os.path.join(third, "smaa", "LICENSE.txt"), "SMAA.txt"),
             (os.path.join(third, "streamline", "license.txt"), "NVIDIA-Streamline.txt"),
             (os.path.join(third, "antilag2", "LICENSE.txt"), "AMD-Anti-Lag-2.txt")]
    texts += [(o.beside("llvm-license", "llvmorg-" + llvm[0], n, "LICENSE.TXT"), "LLVM-%s.txt" % n) for n in LLVM_LICENSES]
    for src, to in texts:
        shutil.copyfile(src, os.path.join(lic, to))
    with open(os.path.join(third, "fidelityfx_fsr1", "ffx_a.h"), encoding="utf-8", errors="replace") as f:
        t = f.read().splitlines()
    a = next(i for i, x in enumerate(t) if "Copyright (c) 2021 Advanced Micro Devices" in x)
    b = next(i for i in range(a, len(t)) if t[i].rstrip().endswith("THE SOFTWARE."))
    with open(os.path.join(lic, "AMD-FSR1.txt"), "w", encoding="utf-8") as f:
        f.write("\n".join(x.lstrip("/ ").rstrip() for x in t[a:b + 1]) + "\n")
    for src, to in (("README.txt", stage), ("THIRD-PARTY.txt", lic)):
        with open(os.path.join(to, src), "w", encoding="utf-8", newline="\r\n") as f:
            f.write(filled(src, VERSION=ver, FFMPEG=FFMPEG_VERSION, SDL3=SDL3_VERSION, FSR=FSR_VERSION, PYTHON=PYTHON, LLVM=llvm[0]))

    o.say("looking for the game, keys and this PC in every file")
    found, bad = audit(stage)
    if bad:
        o.die("not packaged:\n  " + "\n  ".join(bad))
    o.say("the Kit as packaged builds the games' code (some minutes)")
    secs, code = try_kit(kit_dir)
    for d, dirs, _ in os.walk(kit_dir):   # what the check's Pythons wrote
        if "__pycache__" in dirs:
            shutil.rmtree(os.path.join(d, "__pycache__"))
            dirs.remove("__pycache__")
    if digest(kit_dir) != kit_name:
        o.die("the kit folder changed while it built the games' code")

    zip_path = os.path.join(out, name + "-win64.zip")
    with zipfile.ZipFile(zip_path, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as z:
        for d, _, fs in sorted(os.walk(stage)):
            for f in sorted(fs):
                z.write(os.path.join(d, f), os.path.relpath(os.path.join(d, f), out).replace("\\", "/"))
    shutil.copy2(os.path.join(ffmpeg, FFMPEG_TARBALL), out)
    # what reading a crash log takes; these stay here
    keep = os.path.join(out, "maps")
    os.makedirs(keep)
    shutil.copy2(os.path.join(o.BUILD, "Origins-R.map"), keep)
    dlls = []
    for prog in o.PROGRAMS:
        shutil.copy2(os.path.join(code, "work", "module", "origins_%s.map" % prog), keep)
        dlls.append("origins_%s.dll %s" % (prog, o.sha256(os.path.join(code, "origins_%s.dll" % prog))))
    shutil.rmtree(os.path.join(code, "work"), ignore_errors=True)
    points = [
        "No file is the game's or made from it, by name, type, folder or first bytes: no ELF, SELF, PKG, ISO, picture, map or "
        "object, and none of the three DLLs with the games' code.",
        "The three decrypted programs' bytes were looked for in every file, 64 at a time. %s. Those are tables and strings of the C "
        "library and of other libraries the games use too. The limits are %d bytes in a row or %d in all for a file of this port, "
        "%d and %d for a maker's (Python, LLVM, the libraries beside the exe)." % (("; ".join(found["runs"]),) + OURS + THEIRS),
        "Lifted code: at most %d lines with \"ctx->gpr[\" in a file; lifted files have thousands." % found["marks"],
        "PS3 keys: none in the files of this port.",
        "No path, user name, author's name or e-mail of the PC it was made on, but in the licenses.",
        "Every program and library finds what it imports beside it or in Windows.",
        "The packaged kit folder built the games' code from a disc on the PC it was made on, in %.0f s. No path or time goes into "
        "the DLLs, so a player's should be the same files: %s." % (secs, "; ".join(dlls)),
        "kit id %s" % kit_name]
    body = ["Origins-R %s: what was looked at before it was zipped (scripts/package.py)%s" % (ver, ", A TEST PACKAGE" if args.test else ""),
            "", "%d files, %.1f MB unpacked. SHA-256 of the zip:" % (found["files"], found["bytes"] / 2**20), o.sha256(zip_path), ""]
    for p in points:
        body += textwrap.wrap(p, 116, initial_indent="- ", subsequent_indent="  ", break_long_words=False, break_on_hyphens=False)
    body += ["", "port %s, ps3recomp %s" % (git(o.ROOT, "rev-parse", "HEAD"), git(o.PS3RECOMP, "rev-parse", "HEAD")),
             "FFmpeg %s, SDL3 %s, Python %s (embeddable zip %s)," % (FFMPEG_VERSION, SDL3_VERSION, PYTHON, PYTHON_SHA256),
             "LLVM %s (llvm-project %s)" % llvm]
    with open(os.path.join(out, "audit.txt"), "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(body) + "\n")
    shutil.rmtree(stage)
    o.say("%s: %.1f MB" % (zip_path, os.path.getsize(zip_path) / 2**20))
    return 0


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    sub = ap.add_subparsers(dest="cmd", required=True)
    p = sub.add_parser("ffmpeg", help="the small FFmpeg, from its source")
    p.add_argument("--mingw", help="a MinGW-w64 with gcc, nasm and mingw32-make, if it is not on PATH")
    p = sub.add_parser("release", help="the zip, into dist/<version>/")
    p.add_argument("--test", action="store_true", help="from a tree as it is, into dist/test/")
    args = ap.parse_args()
    return {"ffmpeg": cmd_ffmpeg, "release": cmd_release}[args.cmd](args)


if __name__ == "__main__":
    sys.exit(main())
