#!/usr/bin/env python3
"""origins.py - one entry point for the God of War: Origins Collection port pipeline (BCUS98289).

    python scripts/origins.py doctor              check tools, submodule and game files
    python scripts/origins.py setup [--iso FILE]  mount the disc image and link it into vfs/
    python scripts/origins.py decrypt             the disc's three SELFs -> gamedata/elf/ (with RPCS3)
    python scripts/origins.py analyze             loader, SPU images, HLE coverage -> analysis/<program>/
    python scripts/origins.py lift                PPU -> C++ in recompiled/<program>/, SPU in spu/
    python scripts/origins.py build               configure + build with clang-cl -> build/
    python scripts/origins.py run menu|coo|gos    start the port, log to logs/

The disc holds three programs, all linked at 0x10000: EBOOT.BIN is the menu that picks a game, coo.ppu.self is Chains
of Olympus and gos.ppu.self is Ghost of Sparta. Each becomes a DLL of its own, and the one exe loads the DLL of the
program it is to run.

The disc image is only read. Everything made from the game (vfs/, gamedata/, analysis/, recompiled/, spu/, build/,
logs/) is git-ignored and must stay on your machine.

Needs Python 3.10+ with ps3recomp/requirements.txt installed.
"""
import argparse
import ctypes
import datetime
import hashlib
import json
import os
import re
import shutil
import struct
import subprocess
import sys
import time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PS3RECOMP = os.path.join(ROOT, "ps3recomp")
TOOLS = os.path.join(PS3RECOMP, "tools")
LOCAL = os.path.join(ROOT, "local.json")
# Where what is made from the game goes, and the decrypted programs: this tree's folders, or a player's (scripts/kit.py).
WORK = os.path.abspath(os.environ.get("ORIGINS_WORK") or ROOT)
ANALYSIS = os.path.join(WORK, "analysis")
RECOMPILED = os.path.join(WORK, "recompiled")
SPU = os.path.join(WORK, "spu")
BUILD = os.path.join(ROOT, os.environ.get("ORIGINS_BUILD_DIR") or "build")
VFS_GAME = os.path.join(ROOT, "vfs", "PS3_GAME")
ELFS = os.path.abspath(os.environ.get("ORIGINS_ELF_DIR") or os.path.join(ROOT, "gamedata", "elf"))
DISC_TXT = os.path.join(ROOT, "gamedata", "disc.txt")
HDD0 = os.path.join(ROOT, "gamedata", "dev_hdd0")
LOGS = os.path.join(ROOT, "logs")
EXE = "Origins-R.exe"

TITLE_ID = "BCUS98289"
APP_VER = "01.00"
# The disc's programs. A SELF that is not the one named here lifts to other addresses, so every hook and patch would be
# wrong for it: `self` and `elf` are the SHA-256 of the file on the disc and of what RPCS3 decrypts it to.
# pm: where the raw Wws_Job policy module is (see lift_policy_module).
PROGRAMS = {
    "menu": {"file": "EBOOT.BIN", "name": "the game picker", "pm": 0x533E00,
             "self": "81021189cf9c70efd1ffa3fcd45c9d7adef0b1fb9bb971a102cbaaa073339356",
             "elf": "466b50d24c710d71b9cea7b67d2ed1a34e9dd2647bb91f971a7da69a4ad8aed7"},
    "coo": {"file": "coo.ppu.self", "name": "Chains of Olympus", "pm": 0x538280,
            "self": "da6c19933d0a7456dd9974180e1a7505822f227244c42974ba35e76e6f41ace7",
            "elf": "78495ff5c322df3d7e9b663abf0144aac0225078b63215a563ca0e4b8f12499c"},
    "gos": {"file": "gos.ppu.self", "name": "Ghost of Sparta", "pm": 0x6DA000,
            "self": "e29770e950587aa3b5cb4c013273961ef53bd76c1729e93faf1ee9309b7afed3",
            "elf": "be0119900d4eab1834276b7496be09f94a357be042eb778371818cfa08a5258e"},
}
EXIT_SPAWN = 0x4F520000     # port/stubs.cpp
DXC_DLLS = ("dxcompiler.dll", "dxil.dll")
FSR_DLLS = ("amd_fidelityfx_loader_dx12.dll", "amd_fidelityfx_upscaler_dx12.dll")   # libs/video/rsx_fsr3.cpp
# This Python, for the tools: in UTF-8 mode if this one is. They write files that hold paths, read back here.
PY = [sys.executable] + (["-X", "utf8"] if sys.flags.utf8_mode else [])


def say(msg):
    print(msg, flush=True)


LAST_ERROR = []   # what die() said, for kit.py's report


def die(msg):
    say("error: " + msg)
    LAST_ERROR[:] = [msg]
    sys.exit(1)


def shown(path):
    """For a message: relative to this tree, or as it is outside it (it can be on another drive)."""
    return os.path.relpath(path, ROOT) if os.path.isabs(path) and path.startswith(ROOT + os.sep) else path


def run(cmd, **kw):
    say("> " + " ".join(map(shown, cmd[:6])) + (" ..." if len(cmd) > 6 else ""))
    return subprocess.run(cmd, **kw).returncode


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for b in iter(lambda: f.read(1 << 20), b""):
            h.update(b)
    return h.hexdigest()


def load_local():
    if os.path.exists(LOCAL):
        with open(LOCAL, encoding="utf-8") as f:
            return json.load(f)
    return {}


def save_local(**kw):
    d = load_local()
    d.update(kw)
    with open(LOCAL, "w", encoding="utf-8", newline="\n") as f:
        json.dump(d, f, indent=1)


def parse_sfo(path):
    with open(path, "rb") as f:
        b = f.read()
    if b[:4] != b"\0PSF":
        return {}
    keys, data, n = struct.unpack_from("<III", b, 8)
    out = {}
    for i in range(n):
        ko, fmt, ln, _, off = struct.unpack_from("<HHIII", b, 20 + 16 * i)
        k = b[keys + ko:b.index(b"\0", keys + ko)].decode()
        v = b[data + off:data + off + ln]
        out[k] = struct.unpack("<I", v)[0] if fmt == 0x404 else v.rstrip(b"\0").decode("utf-8", "replace")
    return out


def programs(names):
    return list(names) if names else list(PROGRAMS)


def elf_path(prog):
    return os.path.join(ELFS, prog + ".elf")


def need_elf(prog):
    p = elf_path(prog)
    if not os.path.isfile(p):
        die("no %s: run `setup` and `decrypt` first" % shown(p))
    return p


def code_end(elf):
    """Where the last executable section ends: the rest of the R-X segment is read-only data and SPU images."""
    with open(elf, "rb") as f:
        b = f.read()
    shoff, = struct.unpack_from(">Q", b, 40)
    shnum, = struct.unpack_from(">H", b, 60)
    end = 0
    for i in range(shnum):
        _, _, flags, addr, _, size = struct.unpack_from(">IIQQQQ", b, shoff + 64 * i)
        if flags & 4:
            end = max(end, addr + size)
    return end


# ---------------------------------------------------------------------------
# the toolchain
# ---------------------------------------------------------------------------

def beside(*parts):
    return os.path.join(os.path.dirname(ROOT), *parts)


def toolchain_env():
    """MSVC's environment (vcvars), plus a clang-cl that may live outside it: local.json's "llvm_bin" or ../llvm/bin."""
    sys.path.insert(0, TOOLS)
    from msvc_env import environ
    env = {k.upper(): v for k, v in environ().items()}
    for cand in (load_local().get("llvm_bin"), beside("llvm", "bin")):
        if cand and os.path.isfile(os.path.join(cand, "clang-cl.exe")):
            env["PATH"] = cand + os.pathsep + env.get("PATH", "")
            break
    return env


def find_ffmpeg():
    """A shared FFmpeg build (headers and DLLs): local.json's "ffmpeg_dir", or the one folder under ../ffmpeg."""
    cands = [load_local().get("ffmpeg_dir")]
    if os.path.isdir(beside("ffmpeg")):
        cands += [beside("ffmpeg", d) for d in sorted(os.listdir(beside("ffmpeg")))]
    return next((c for c in cands if c and os.path.isfile(os.path.join(c, "include", "libavcodec", "avcodec.h"))), None)


def find_dxc():
    cands = [load_local().get("dxc_dir")]
    kits = os.path.join(os.environ.get("ProgramFiles(x86)", r"C:\Program Files (x86)"), "Windows Kits", "10", "bin")
    if os.path.isdir(kits):
        cands += [os.path.join(kits, d, "x64") for d in sorted(os.listdir(kits), reverse=True)]
    return next((c for c in cands if c and all(os.path.isfile(os.path.join(c, f)) for f in DXC_DLLS)), None)


def find_fsr():
    """AMD's signed FSR DLLs: local.json's "fsr_dir", or an FSR SDK unpacked under ../fsr-sdk."""
    cands = [load_local().get("fsr_dir")]
    if os.path.isdir(beside("fsr-sdk")):
        cands += [beside("fsr-sdk", d, "Kits", "FidelityFX", "signedbin") for d in sorted(os.listdir(beside("fsr-sdk")), reverse=True)]
    return next((c for c in cands if c and all(os.path.isfile(os.path.join(c, f)) for f in FSR_DLLS)), None)


def find_sdl3():
    base = load_local().get("sdl3_dir")
    cands = [base] if base else []
    if os.path.isdir(beside("sdl3")):
        for v in sorted(os.listdir(beside("sdl3")), reverse=True):
            cands.append(beside("sdl3", v, "SDL3-" + v))
    return next((c for c in cands if os.path.isfile(os.path.join(c, "include", "SDL3", "SDL_gamepad.h"))), None)


def find_rpcs3():
    cands = [load_local().get("rpcs3"), os.environ.get("RPCS3"), r"C:\Data\PS3\rpcs3\rpcs3.exe", shutil.which("rpcs3")]
    return next((c for c in cands if c and os.path.isfile(c)), None)


class MemoryStatus(ctypes.Structure):
    _fields_ = [("n", ctypes.c_uint32), ("load", ctypes.c_uint32)] + [
        (k, ctypes.c_uint64) for k in ("total", "free", "tp", "fp", "tv", "fv", "ev")]


def free_mb():
    """The memory a new process can have: the free, or what Windows can still promise (fp, the page file with it), which
    runs out first on some PCs."""
    m = MemoryStatus()
    m.n = ctypes.sizeof(m)
    return min(m.free, m.fp) >> 20 if ctypes.windll.kernel32.GlobalMemoryStatusEx(ctypes.byref(m)) else 2048


def free_jobs(mb_each, want=None):
    """Parallel jobs the free memory has room for, at most the CPUs."""
    n = int(want) if want else (os.cpu_count() or 4)
    return min(n, max(1, int(free_mb() * 0.85 / mb_each)))


# ---------------------------------------------------------------------------
# the disc
# ---------------------------------------------------------------------------

def powershell(script):
    p = subprocess.run(["powershell", "-NoProfile", "-NonInteractive", "-Command", script], capture_output=True, text=True)
    return p.returncode, p.stdout.strip(), p.stderr.strip()


def find_iso():
    c = load_local().get("iso")
    if c and os.path.isfile(c):
        return c
    d = beside("iso gow origins collection")
    if os.path.isdir(d):
        for f in sorted(os.listdir(d)):
            if f.lower().endswith(".iso"):
                return os.path.join(d, f)
    return None


def mount(iso):
    """The image's drive, mounted read-only if it is not yet (Windows forgets it at a restart)."""
    q = iso.replace("'", "''")
    rc, out, err = powershell(
        "$ErrorActionPreference='Stop'; $p='%s'; if (-not (Get-DiskImage -ImagePath $p).Attached) "
        "{ Mount-DiskImage -ImagePath $p -Access ReadOnly | Out-Null }; "
        "(Get-DiskImage -ImagePath $p | Get-Volume).DriveLetter" % q)
    if rc or not re.fullmatch(r"[A-Z]", out):
        die("could not mount %s: %s" % (iso, err or out))
    return out + ":\\"


def link_disc(drive):
    """vfs/PS3_GAME, a junction to the disc's. The drive's letter may be another one after a restart."""
    target = os.path.join(drive, "PS3_GAME")
    if not os.path.isfile(os.path.join(target, "PARAM.SFO")):
        die("%s has no PS3_GAME" % drive)
    if os.path.lexists(VFS_GAME):
        try:
            if os.path.normcase(os.readlink(VFS_GAME).replace("\\\\?\\", "")) == os.path.normcase(target):
                return
        except OSError:
            die("%s is not a link; move it away" % VFS_GAME)
        os.rmdir(VFS_GAME)   # the junction alone
    os.makedirs(os.path.dirname(VFS_GAME), exist_ok=True)
    p = subprocess.run(["cmd", "/c", "mklink", "/J", VFS_GAME, target], capture_output=True, text=True)
    if p.returncode:
        die("mklink /J: " + (p.stderr or p.stdout).strip())
    say("linked vfs/PS3_GAME -> " + target)


def disc():
    """The game's folder, with the image mounted and linked."""
    folder = load_local().get("game_dir")
    if folder:
        link_disc(folder)
    else:
        iso = find_iso()
        if not iso:
            die("no disc image: run `setup --iso FILE`")
        link_disc(mount(iso))
    # for the launcher (port/session.cpp), which mounts the image again after a restart
    os.makedirs(os.path.dirname(DISC_TXT), exist_ok=True)
    with open(DISC_TXT, "w", encoding="utf-8", newline="\n") as f:
        f.write((folder or os.path.abspath(iso)) + "\n")
    return VFS_GAME


def cmd_setup(args):
    if args.iso:
        if not os.path.isfile(args.iso):
            die("no such file: " + args.iso)
        save_local(iso=os.path.abspath(args.iso), game_dir=None)
    elif args.game_dir:   # a folder that holds PS3_GAME, the image copied out
        save_local(game_dir=os.path.abspath(args.game_dir), iso=None)
    if args.rpcs3:
        save_local(rpcs3=os.path.abspath(args.rpcs3))
    disc()
    os.makedirs(os.path.join(HDD0, "home", "00000001", "savedata"), exist_ok=True)
    s = parse_sfo(os.path.join(VFS_GAME, "PARAM.SFO"))
    say("%s %s, version %s" % (s.get("TITLE_ID"), s.get("TITLE"), s.get("APP_VER")))
    if s.get("TITLE_ID") != TITLE_ID:
        die("this port is written against " + TITLE_ID)
    return 0


def cmd_decrypt(args):
    rpcs3 = find_rpcs3()
    if not rpcs3:
        die("no RPCS3: `setup --rpcs3 <rpcs3.exe>`")
    decrypt(rpcs3, disc(), os.path.join(ROOT, "gamedata", "decrypt"), programs(args.programs))
    return 0


def decrypted(prog):
    return os.path.isfile(elf_path(prog)) and sha256(elf_path(prog)) == PROGRAMS[prog]["elf"]


def decrypt(rpcs3, game, work, names):
    """RPCS3 --decrypt on copies, with a configuration folder of its own, so neither the disc nor the player's RPCS3 is
    written to. The folder must not be under %TEMP%: RPCS3 does not start with one there. It ends with exit code 0
    when it decrypted nothing, so what counts is the ELF."""
    shutil.rmtree(work, ignore_errors=True)
    config = os.path.join(work, "rpcs3")
    os.makedirs(config)
    os.makedirs(ELFS, exist_ok=True)
    env = dict(os.environ, RPCS3_CONFIG_DIR=config + os.sep)
    try:
        for prog in names:
            p = PROGRAMS[prog]
            if decrypted(prog):
                say("%s: decrypted already" % prog)
                continue
            src = os.path.join(work, prog + ".self")
            on_disc = os.path.join(game, "USRDIR", p["file"])
            if not os.path.isfile(on_disc):
                die("USRDIR/%s is not on this disc" % p["file"])
            shutil.copyfile(on_disc, src)
            if sha256(src) != p["self"]:
                die("%s is not the one of %s %s" % (p["file"], TITLE_ID, APP_VER))
            try:
                rc = subprocess.run([rpcs3, "--decrypt", src], env=env, cwd=config, stdin=subprocess.DEVNULL,
                                    stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=60,
                                    creationflags=0x08000000).returncode & 0xFFFFFFFF
            except (subprocess.TimeoutExpired, OSError) as e:
                say("rpcs3: %s" % e)
                rc = -1
            if rc == 0xC0000135:
                die("RPCS3 needs the Microsoft Visual C++ Redistributable (x64). Install it and try again")
            made = os.path.join(work, prog + ".elf")
            if not os.path.isfile(made):
                die("RPCS3 did not decrypt %s (exit 0x%X)" % (p["file"], rc & 0xFFFFFFFF))
            if sha256(made) != p["elf"]:
                die("%s decrypted to something else than expected" % p["file"])
            os.replace(made, elf_path(prog))
            say("%s: %s -> %s" % (prog, p["file"], shown(elf_path(prog))))
    finally:
        shutil.rmtree(work, ignore_errors=True)


# ---------------------------------------------------------------------------
# doctor
# ---------------------------------------------------------------------------

def cmd_doctor(args):
    ok = True

    def check(label, good, detail=""):
        nonlocal ok
        ok &= bool(good)
        say("  [%s] %-22s %s" % ("ok" if good else "!!", label, detail))

    say("tools")
    check("python >= 3.10", sys.version_info >= (3, 10), sys.version.split()[0])
    try:
        import capstone
        check("requirements", True, "capstone " + capstone.__version__)
    except ImportError:
        check("requirements", False, "pip install -r ps3recomp/requirements.txt")
    for exe in ("git", "cmake", "ninja"):
        check(exe, shutil.which(exe), shutil.which(exe) or "not on PATH")
    env = toolchain_env()
    clang = shutil.which("clang-cl", path=env.get("PATH"))
    check("clang-cl", clang, clang or "extract a portable LLVM to ../llvm")
    check("MSVC environment", env.get("INCLUDE"), "found" if env.get("INCLUDE") else "install VS Build Tools with C++")
    for name, found in (("DXC", find_dxc()), ("FFmpeg", find_ffmpeg()), ("SDL3", find_sdl3()), ("FSR SDK", find_fsr()),
                        ("RPCS3", find_rpcs3())):
        check(name, found, found or "not found")
    branch = subprocess.run(["git", "-C", PS3RECOMP, "log", "-1", "--format=%h %cs %D"], capture_output=True, text=True)
    check("ps3recomp", branch.returncode == 0, branch.stdout.strip())
    free = shutil.disk_usage(ROOT).free >> 30
    check("free disk space", free >= 10, "%d GB" % free)

    say("game")
    try:
        game = disc()
    except SystemExit:
        game = None
    sfo = parse_sfo(os.path.join(game, "PARAM.SFO")) if game else {}
    check("disc", sfo.get("TITLE_ID") == TITLE_ID and sfo.get("APP_VER") == APP_VER,
          "%s %s" % (sfo.get("TITLE_ID"), sfo.get("APP_VER")))
    for prog, p in PROGRAMS.items():
        f = os.path.join(game or "", "USRDIR", p["file"])
        check(p["file"], os.path.isfile(f) and sha256(f) == p["self"], p["name"])
        e = elf_path(prog)
        check(prog + ".elf", os.path.isfile(e) and sha256(e) == p["elf"], "decrypted" if os.path.isfile(e) else "run `decrypt`")
    say("all good" if ok else "something is missing, see [!!]")
    return 0 if ok else 1


# ---------------------------------------------------------------------------
# analyze and lift
# ---------------------------------------------------------------------------

def analyze(prog):
    """The program's functions and imports, which the lift reads."""
    elf, out = need_elf(prog), os.path.join(ANALYSIS, prog)
    shutil.rmtree(out, ignore_errors=True)
    os.makedirs(out)
    with open(os.path.join(out, "analyze.log"), "w") as log:
        if run(PY + [os.path.join(TOOLS, "ppu_loader.py"), elf, "-o", out], stdout=log, stderr=subprocess.STDOUT):
            die("ppu_loader failed: " + log.name)
    return elf, out


def cmd_analyze(args):
    for prog in programs(args.programs):
        elf, out = analyze(prog)
        with open(os.path.join(out, "analyze.log"), "a") as log:
            if run(PY + [os.path.join(TOOLS, "extract_spu_images.py"), elf, "--output", os.path.join(out, "spu")],
                   stdout=log, stderr=subprocess.STDOUT):
                die("extract_spu_images failed: " + log.name)
        report = os.path.join(out, "hle_coverage.txt")
        with open(report, "w") as f:
            run(PY + [os.path.join(ROOT, "tools", "hle_coverage.py"), "--imports",
                 os.path.join(out, prog + ".imports.json")], stdout=f, stderr=subprocess.STDOUT)
        with open(report) as f:
            say("%s: %s" % (prog, f.readline().strip()))
    return 0


# The Wws_Job SPURS workload's policy module, which streams the sound system's (SCREAM on BoomRangBuss) job code: a raw
# SPU image, no ELF header, between the fifth and the sixth embedded SPU program. The same bytes in all three programs;
# a pair in .data has its address and size (coo: at 0x650C60, with a second image of 0x220 bytes after it). The runtime
# finds a workload's lifted policy module by an FNV-1a-64 of exactly the bytes the game registers.
PM_SIZE = 0x2F80             # what the game passes to cellSpursAddWorkload: 0x2F40 to the next 128
PM_BASE = 0xA00              # policy modules load and enter at LS 0xA00
PM_IMAGE_ID = 0x57575350
JOB_CODE_LS = 0x4000         # where it streams a job's code


def fnv1a64(data):
    h = 1469598103934665603
    for b in data:
        h = ((h ^ b) * 1099511628211) & 0xFFFFFFFFFFFFFFFF
    return h


def policy_module(prog):
    with open(need_elf(prog), "rb") as f:
        f.seek(PROGRAMS[prog]["pm"] - 0x10000)
        return f.read(PM_SIZE)


def lift_policy_module():
    pms = {prog: policy_module(prog) for prog in PROGRAMS}
    if len(set(pms.values())) != 1:
        die("the three programs' policy modules differ")
    pm = pms["menu"]
    out = os.path.join(SPU, "wwspm")
    shutil.rmtree(out, ignore_errors=True)
    os.makedirs(out)
    os.makedirs(ANALYSIS, exist_ok=True)
    raw, elf = os.path.join(ANALYSIS, "wwsjob_pm.bin"), os.path.join(ANALYSIS, "wwsjob_pm.elf")
    with open(raw, "wb") as f:
        f.write(pm)
    if run(PY + [os.path.join(TOOLS, "wrap_spu_elf.py"), raw, "--out", elf, "--base", hex(PM_BASE),
            "--entry", hex(PM_BASE)], stdout=subprocess.DEVNULL):
        die("wrap_spu_elf failed")
    if run(PY + [os.path.join(TOOLS, "spu_lifter.py"), elf, "--auto-functions", elf, "--symbol-prefix",
            "wwspm_", "--merge-chunks", "-o", out], stdout=subprocess.DEVNULL):
        die("spu_lifter failed on the policy module")
    sys.path.insert(0, TOOLS)
    from build_spu_workloads import debase_includes
    for f in ("spu_recomp.h", "spu_recomp.c"):
        debase_includes(os.path.join(out, f))
    entry = "wwspm_spu_func_%08X" % PM_BASE
    with open(os.path.join(out, "wwspm_register.c"), "w", newline="\n") as f:
        f.write("/* Generated by scripts/origins.py lift: the lifted Wws_Job policy module, under the fingerprint of its\n"
                " * raw bytes, which is what cellSpursAddWorkload looks it up by. */\n"
                "#include \"spu_workload.h\"\n\n"
                "extern void spu_begin_image(int image_id);\n"
                "extern void %s(spu_context*);\n"
                "extern void wwspm_spu_recomp_register(void);\n\n"
                "__attribute__((constructor)) static void origins_register_wws_pm(void)\n{\n"
                "    spu_begin_image(%d);\n    wwspm_spu_recomp_register();\n"
                "    spu_workload_register_img(0x%016XULL, %s, %d, \"wwsjob_pm\");\n    spu_begin_image(0);\n}\n"
                % (entry, PM_IMAGE_ID, fnv1a64(pm), entry, PM_IMAGE_ID))
    say("policy module: fnv 0x%016X -> spu/wwspm/" % fnv1a64(pm))


def write_job_regions(prog):
    """The policy module streams job code with plain GETs from the program's copy of each embedded SPU ELF linked at its
    code buffer. The runtime's SPU pipeline lifts those under image ids of their own; registering each code segment
    makes whichever one is resident run its lifted code instead of the interpreter. The addresses are the program's."""
    sys.path.insert(0, TOOLS)
    from spu_elf import scan_spu_candidates
    with open(need_elf(prog), "rb") as f:
        buf = f.read()
    lines = []
    for off, info, err in scan_spu_candidates(buf):
        if err or len(info["executable"]) != 1 or info["executable"][0]["addr"] != JOB_CODE_LS:
            continue
        seg = info["executable"][0]
        # The code alone: a job DMAs its own data into the segment's tail.
        end = max([s["addr"] + s["size"] for s in info["sections"] if s["flags"] & 4] or [seg["addr"] + seg["filesz"]])
        digest = hashlib.sha256(buf[off:off + info["size"]]).hexdigest()
        lines.append("    spu_overlay_register_region(0x%08XU, 0x%X, %d);  /* spu_%s */\n"
                     % (0x10000 + off + seg["off"], end - seg["addr"], 0x10000000 | int(digest[:7], 16), digest[:16]))
    out = os.path.join(SPU, prog)
    os.makedirs(out, exist_ok=True)
    with open(os.path.join(out, "job_regions.c"), "w", newline="\n") as f:
        f.write("/* Generated by scripts/origins.py lift: where %s keeps the job code the policy module streams. */\n"
                "#include <stdint.h>\n\n"
                "extern void spu_overlay_register_region(uint32_t content_ea, uint32_t span, int image_id);\n\n"
                "__attribute__((constructor)) static void origins_register_job_regions(void)\n{\n%s}\n"
                % (PROGRAMS[prog]["file"], "".join(lines)))
    say("%s: %d job modules" % (prog, len(lines)))


def sync_dir(src, dst):
    """src's files over dst's, the unchanged ones left alone, so the build after it is incremental."""
    os.makedirs(dst, exist_ok=True)
    new = set(os.listdir(src))
    for f in set(os.listdir(dst)) - new:
        os.remove(os.path.join(dst, f))
    changed = 0
    for f in new:
        a, b = os.path.join(src, f), os.path.join(dst, f)
        if not os.path.isfile(b) or os.path.getsize(a) != os.path.getsize(b) or sha256(a) != sha256(b):
            os.replace(a, b)
            changed += 1
    shutil.rmtree(src)
    return changed, len(new)


CHUNKS = "96"   # source files a program is split into: the same on every PC


def lift(prog, jobs=None, chunks=CHUNKS):
    elf, an = need_elf(prog), os.path.join(ANALYSIS, prog)
    funcs, imports = (os.path.join(an, "%s.%s.json" % (prog, k)) for k in ("functions", "imports"))
    if not (os.path.isfile(funcs) and os.path.isfile(imports)):
        die("run `analyze` first")
    stage = os.path.join(RECOMPILED, prog + ".new")
    shutil.rmtree(stage, ignore_errors=True)
    cmd = PY + [os.path.join(TOOLS, "ppu_lifter.py"), elf, "--functions", funcs, "--hle-stubs", imports,
                "--output", stage, "--jobs", str(free_jobs(128, jobs)), "--chunks", chunks,
                "--code-end", hex(code_end(elf)), "--lazy-flags", "on"]
    hooks = os.path.join(ROOT, "scripts", "hooks_%s.json" % prog)
    if os.path.isfile(hooks):
        cmd += ["--insn-hooks", hooks]
    with open(os.path.join(an, "lift.log"), "w") as log:
        if run(cmd, stdout=log, stderr=subprocess.STDOUT):
            die("ppu_lifter failed: " + log.name)
    changed, total = sync_dir(stage, os.path.join(RECOMPILED, prog))
    say("%s: %d files, %d changed" % (prog, total, changed))
    write_job_regions(prog)


def cmd_lift(args):
    for prog in programs(args.programs):
        lift(prog, args.jobs, args.chunks)
    lift_policy_module()
    return 0


# ---------------------------------------------------------------------------
# build and run
# ---------------------------------------------------------------------------

def cmd_build(args):
    for prog in PROGRAMS:
        if not os.path.isfile(os.path.join(RECOMPILED, prog, "ppu_recomp.h")):
            die("no lifted code of %s: run `lift` first" % prog)
    env = toolchain_env()
    if not shutil.which("clang-cl", path=env.get("PATH")):
        die("clang-cl not found; see `doctor`")
    if args.fresh:
        shutil.rmtree(BUILD, ignore_errors=True)
    ffmpeg, sdl3 = find_ffmpeg(), find_sdl3()
    opts = ["-DPS3RECOMP_FFMPEG_RUNTIME=" + ("ON" if ffmpeg else "OFF")]
    if ffmpeg:
        opts.append("-DPS3RECOMP_FFMPEG_INCLUDE_DIR=" + os.path.join(ffmpeg, "include"))
    if sdl3:
        opts.append("-DPS3RECOMP_SDL3_INCLUDE_DIR=" + os.path.join(sdl3, "include"))
    if run(["cmake", "-S", ROOT, "-B", BUILD, "-G", "Ninja", "-DCMAKE_BUILD_TYPE=" + args.config,
            "-DCMAKE_C_COMPILER=clang-cl", "-DCMAKE_CXX_COMPILER=clang-cl", "-DPORT_SPU_INPUT=" + need_elf("menu"),
            "-DPython3_EXECUTABLE=" + sys.executable] + opts + ["-D" + d for d in args.define], env=env):
        die("cmake configure failed")
    cmd = ["cmake", "--build", BUILD, "-j", str(free_jobs(900, args.jobs))]
    if args.target:
        cmd += ["--target"] + args.target
    if run(cmd, env=env):
        die("the build failed")
    # Beside the exe, for a start without this script. FFmpeg's are the two it loads and what they need.
    ff = ffmpeg and os.path.join(ffmpeg, "bin")
    ff_dlls = [f for f in os.listdir(ff) if re.match(r"(avcodec|avutil|swresample)-\d+\.dll$", f)] if ff else []
    for src, names in ((find_dxc(), DXC_DLLS), (sdl3 and os.path.join(sdl3, "lib", "x64"), ("SDL3.dll",)), (ff, ff_dlls),
                       (find_fsr(), FSR_DLLS)):
        for f in names if src else ():
            a, b = os.path.join(src, f), os.path.join(BUILD, f)
            if os.path.isfile(a) and (not os.path.isfile(b) or os.path.getmtime(a) != os.path.getmtime(b)):
                shutil.copy2(a, b)
    return 0


def run_env(verbose=False):
    env = dict(os.environ)
    env.setdefault("PS3_VFS_ROOT", os.path.join(ROOT, "vfs"))
    env.setdefault("PS3_HDD0_ROOT", HDD0)
    env.setdefault("ORIGINS_ELF_DIR", ELFS)
    env.setdefault("D3D12_SHADER_CACHE", os.path.join(BUILD, "d3d12_shader_cache.bin"))
    env.setdefault("PS3_VERBOSE", "1" if verbose else "0")
    env.setdefault("ORIGINS_SETTINGS", os.path.join(ROOT, "origins-r.ini"))
    ffmpeg = find_ffmpeg()
    if ffmpeg:
        env["PATH"] = os.path.join(ffmpeg, "bin") + os.pathsep + env.get("PATH", "")
    return env


def cmd_run(args):
    exe = os.path.join(BUILD, EXE)
    if not os.path.isfile(exe):
        die("no build; run `build` first")
    need_elf(args.program)
    disc()
    os.makedirs(LOGS, exist_ok=True)
    log = os.path.join(LOGS, "%s-%s.log" % (datetime.datetime.now().strftime("%Y%m%d-%H%M%S"), args.program))
    for n in range(2, 10):                      # another run may have started in the same second
        try:
            open(log, "xb").close()
            break
        except FileExistsError:
            log = re.sub(r"(-\d)?\.log$", "-%d.log" % n, log)
    env = run_env(args.verbose)
    env["ORIGINS_SUPERVISED"] = "1"
    for e in args.env:
        k, _, v = e.partition("=")
        env[k] = v
    say("log: " + os.path.relpath(log, ROOT))
    names, prog = list(PROGRAMS), args.program
    end = time.monotonic() + args.seconds if args.seconds else None
    with open(log, "wb") as f:
        while True:
            p = subprocess.Popen([exe, "--game", prog] + args.extra, cwd=ROOT, env=env, stdout=f, stderr=subprocess.STDOUT)
            say("pid: %d" % p.pid)
            try:
                rc = p.wait(max(0.1, end - time.monotonic()) if end else None) & 0xFFFFFFFF
            except subprocess.TimeoutExpired:
                p.kill()
                rc = p.wait() & 0xFFFFFFFF
                say("stopped after %d s" % args.seconds)
                break
            if not EXIT_SPAWN <= rc < EXIT_SPAWN + len(names):
                break
            prog = names[rc - EXIT_SPAWN]   # the program asked for another one: port/stubs.cpp, exitspawn2
            say("exitspawn: " + prog)
    say("exit code 0x%X, %s of log" % (rc & 0xFFFFFFFF, "%.1f MB" % (os.path.getsize(log) / 2**20)))
    return 0


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    sub = ap.add_subparsers(dest="cmd", required=True)
    sub.add_parser("doctor", help="check tools, submodule and game files")
    p = sub.add_parser("setup", help="mount the disc image and link it into vfs/")
    p.add_argument("--iso", help="the disc image (default: the one in ../iso gow origins collection)")
    p.add_argument("--game-dir", help="or a folder that holds the disc's PS3_GAME")
    p.add_argument("--rpcs3", help="rpcs3.exe, for `decrypt`")
    for name, text in (("decrypt", "the disc's SELFs -> gamedata/elf/"), ("analyze", "-> analysis/"),
                       ("lift", "-> recompiled/ and spu/")):
        p = sub.add_parser(name, help=text)
        p.add_argument("programs", nargs="*", choices=[[], *PROGRAMS], help="default: all three")
        if name == "lift":
            p.add_argument("--jobs", help="lifter worker processes (default: the CPUs, as memory allows)")
            p.add_argument("--chunks", default=CHUNKS, help="source files a program is split into")
    p = sub.add_parser("build", help="configure + build with clang-cl")
    p.add_argument("--jobs", help="parallel compile jobs (default: the CPUs, as memory allows)")
    p.add_argument("--config", default="Release", choices=["Release", "RelWithDebInfo", "Debug"])
    p.add_argument("--fresh", action="store_true", help="delete build/ first")
    p.add_argument("--target", nargs="*", help="only these, e.g. origins_coo")
    p.add_argument("-D", dest="define", action="append", default=[], help="a CMake variable")
    p = sub.add_parser("run", help="start the port")
    p.add_argument("program", choices=list(PROGRAMS))
    p.add_argument("--seconds", type=int, default=0, help="stop it after this many seconds")
    p.add_argument("--verbose", action="store_true", help="log every lv2 wait and SPURS poll (slow)")
    p.add_argument("--env", action="append", default=[], metavar="K=V", help="a variable for the port")
    p.add_argument("extra", nargs="*", help="more arguments for the exe, after --")
    args = ap.parse_args()
    return {"doctor": cmd_doctor, "setup": cmd_setup, "decrypt": cmd_decrypt, "analyze": cmd_analyze, "lift": cmd_lift,
            "build": cmd_build, "run": cmd_run}[args.cmd](args)


if __name__ == "__main__":
    sys.exit(main())
