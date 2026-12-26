#!/usr/bin/env python3
"""kit.py - the games' code made on a player's PC from their own disc, which the launcher runs (port/builder.cpp).

    python scripts/kit.py build --game <PS3_GAME> --home <folder> [--rpcs3 <rpcs3.exe> | --rpcs3 download]

The disc's three programs are decrypted with RPCS3 into <home>/gamedata/elf (once), lifted, and compiled with clang-cl
and lld-link alone into <home>/game-code: origins_menu.dll, origins_coo.dll, origins_gos.dll. port/kit's headers stand in
for a C runtime's, so nothing of Visual Studio or the Windows SDK is needed. In a release this file is in the Kit
(scripts/package.py), beside the Python, the clang and the lifter it runs.

On its own output it writes only lines for the launcher: "@progress <per mille> <seconds left, or -1> <what>",
"@error <why>", after "@wrong game" or "@wrong rpcs3" if the player's file is why, "@done <seconds>". Everything else goes
to <home>/game-code/build.log. A stopped build goes on from the programs it lifted and the objects it made.
"""
import argparse
import collections
import concurrent.futures
import glob
import hashlib
import os
import platform
import re
import shutil
import subprocess
import sys
import threading
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import origins as o  # noqa: E402

KIT_DIR = os.path.join(o.ROOT, "port", "kit")
KIT_ID = "kit-id.txt"
# clang-cl takes the version of the Visual C++ it finds; one fixed version gives the same objects on every PC.
MSVC = "19.51.36247"
COMPILE_MB = 420        # free memory for each compile at a time (the most one took: module-stats.tsv)
NEED_MB = 2600          # disk space a build takes at most, with what it makes on the way
SPU_DEFINES = ("SPU_USE_DISPATCH_MT", "SPU_INLINE_MFC_PARAMS", "PS3_GAME_MODULE", "SPU_LS_NO_DIAG", "SPU_FLOAT_RZ_ONLY")
# The version of RPCS3 this was tried with, for a player who has none.
RPCS3_URL = ("https://github.com/RPCS3/rpcs3-binaries-win/releases/download/"
             "build-b42e424bfda29b12c35a9f7f704d5a4edb304e01/rpcs3-v0.0.44-20697-b42e424b_win64_msvc.7z")
RPCS3_SHA256 = "6c40066cccda88dfe6e51a9d1b37a8a6bc462b97efa75489407630927c1590fb"
SYSTEM32 = os.path.join(os.environ.get("SystemRoot", r"C:\Windows"), "System32")


def kit_id():
    """The Kit this is, or "dev" in a source tree."""
    p = os.path.join(o.ROOT, KIT_ID)
    if not os.path.isfile(p):
        return "dev"
    with open(p, encoding="ascii") as f:
        return f.read().strip()


def module_abi():
    with open(os.path.join(o.ROOT, "port", "game_module.h"), encoding="utf-8") as f:
        return int(re.search(r"#define\s+GAME_MODULE_ABI\s+(\d+)", f.read()).group(1))


# ---------------------------------------------------------------------------
# how far it is
# ---------------------------------------------------------------------------

class Progress:
    """The launcher's lines. Each phase's share is its time on a Ryzen 5 4600H, the compiling's shared by the compiles
    at a time; through a phase that does not say how far it is, the bar moves by the time it should take, up to 90%."""
    SECONDS = collections.OrderedDict((("check", 1), ("rpcs3", 30), ("decrypt", 5), ("lift", 48), ("spu", 9), ("compile", 1650),
                                       ("link", 5)))

    def __init__(self, out, jobs, skip=()):
        self.out = out
        self.w = collections.OrderedDict((k, float(v)) for k, v in self.SECONDS.items() if k not in skip)
        self.w["compile"] /= max(1, jobs)
        self.total = sum(self.w.values())
        self.cur, self.frac, self.text, self.quiet = "check", 0.0, "", True
        self.blame = None      # the player's file a failure is because of: "game", "rpcs3"
        self.t0 = self.at = time.monotonic()
        self.shown, self.closed = 0.0, False
        self.samples = collections.deque()
        self.lock = threading.RLock()
        threading.Thread(target=self.tick, daemon=True).start()

    def tick(self):
        while not self.closed:
            self.emit()
            time.sleep(0.5)

    def phase(self, name, text, quiet=True):
        with self.lock:
            now = time.monotonic()
            o.say("[kit] %s at %.0f s" % (name, now - self.t0))
            self.cur, self.frac, self.text, self.quiet, self.at = name, 0.0, text, quiet, now

    def part(self, done, total, text=None):
        with self.lock:
            self.frac = min(1.0, done / total) if total else 0.0
            self.text = text or self.text

    def emit(self):
        with self.lock:
            if self.closed:
                return
            now, f = time.monotonic(), self.frac
            if self.quiet:
                f = max(f, min(0.9, (now - self.at) / self.w.get(self.cur, 1.0)))
            base = 0.0
            for k, v in self.w.items():
                if k == self.cur:
                    base += v * f
                    break
                base += v
            self.shown = frac = max(self.shown, min(0.999, base / self.total))
            self.samples.append((now, frac))
            while len(self.samples) > 2 and now - self.samples[1][0] >= 90:
                self.samples.popleft()
            t, g = self.samples[0]
            left = int((1.0 - frac) * (now - t) / (frac - g)) if now - t >= 15 and frac - g > 0.003 else -1
            self.line("@progress %d %d %s" % (int(frac * 1000), left, self.text))

    def line(self, s, last=False):
        with self.lock:
            if self.closed:
                return
            self.closed = last
            self.out.write(s + "\n")
            self.out.flush()


class Room:
    """Lets a compile start when the memory has room for it, or when none is running: what other programs leave free changes
    over the minutes this takes. One that just started has not taken its memory yet, so it is counted in."""
    SETTLED = 4.0   # seconds

    def __init__(self):
        self.lock = threading.Lock()
        self.started = {}
        self.most = 0

    def __enter__(self):
        while True:
            with self.lock:
                now = time.monotonic()
                young = sum(1 for t in self.started.values() if now - t < self.SETTLED)
                if not self.started or o.free_mb() * 0.85 >= COMPILE_MB * (young + 1):
                    self.started[threading.get_ident()] = now
                    self.most = max(self.most, len(self.started))
                    return self
            time.sleep(0.25)

    def __exit__(self, *_):
        with self.lock:
            del self.started[threading.get_ident()]


# ---------------------------------------------------------------------------
# RPCS3, for the decrypting
# ---------------------------------------------------------------------------

def ascii_folder(path, name):
    """RPCS3 crashes on a path that is not ASCII, which a Windows account's name can be: the folder's short name, or one
    under ProgramData."""
    os.makedirs(path, exist_ok=True)
    import ctypes
    buf = ctypes.create_unicode_buffer(1024)
    if ctypes.windll.kernel32.GetShortPathNameW(path, buf, 1024) and buf.value.isascii():
        return buf.value
    if os.environ.get("RECOMPLAUNCHER_DATA"):    # everything stays in the folder it gave
        o.die("RPCS3 cannot work in a folder with letters like \u00e9 in its path. Move the game to another library folder")
    other = os.path.join(os.environ.get("ProgramData", r"C:\ProgramData"), "Origins-R", name)
    os.makedirs(other, exist_ok=True)
    return other


def fetch_rpcs3(folder, progress):
    """RPCS3's official build, downloaded and unpacked with Windows' own curl and tar. Returns rpcs3.exe."""
    shutil.rmtree(folder, ignore_errors=True)
    os.makedirs(folder)
    name = "rpcs3.7z"
    file = os.path.join(folder, name)
    size = 0
    cmd = [os.path.join(SYSTEM32, "curl.exe"), "--location", "--fail", "--silent", "--show-error", "--retry", "5",
           "--retry-all-errors", "--connect-timeout", "20", "--speed-limit", "1000", "--speed-time", "30", "--output", name,
           "--dump-header", "headers.txt", RPCS3_URL]
    try:
        p = subprocess.Popen(cmd, cwd=folder, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=None)
    except OSError:
        o.die("RPCS3 could not be downloaded. Choose your own rpcs3.exe instead")
    while p.poll() is None:
        time.sleep(0.5)
        if not size:
            try:
                with open(os.path.join(folder, "headers.txt"), encoding="latin-1") as f:
                    n = [int(x) for x in re.findall(r"(?im)^content-length:\s*(\d+)", f.read())]
                size = n[-1] if n and n[-1] > 1000000 else 0
            except OSError:
                pass
        if size and os.path.isfile(file):
            progress.part(os.path.getsize(file), size * 1.15)
    if p.returncode or not os.path.isfile(file):
        o.die("RPCS3 could not be downloaded. Is the internet reachable? You can also choose your own rpcs3.exe")
    if o.sha256(file) != RPCS3_SHA256:
        o.die("The download of RPCS3 is not the expected file. Try again, or choose your own rpcs3.exe")
    rc = subprocess.run([os.path.join(SYSTEM32, "tar.exe"), "-xf", name], cwd=folder, stdin=subprocess.DEVNULL,
                        stdout=subprocess.DEVNULL).returncode
    exe = os.path.join(folder, "rpcs3.exe")
    if rc or not os.path.isfile(exe):
        o.die("RPCS3 could not be unpacked here. Install it yourself and choose its rpcs3.exe")
    return exe


# ---------------------------------------------------------------------------
# the DLLs, with clang-cl and lld-link alone
# ---------------------------------------------------------------------------

def llvm_bin():
    """The Kit's own, or this tree's (local.json's "llvm_bin", ../llvm/bin)."""
    for c in (os.path.join(o.ROOT, "llvm", "bin"), o.load_local().get("llvm_bin"), o.beside("llvm", "bin")):
        if c and all(os.path.isfile(os.path.join(c, t)) for t in ("clang-cl.exe", "lld-link.exe")):
            return c
    o.die("The Kit's compiler is missing: unpack the whole download again")


def files_in(folder, pattern, recursive=False):
    """glob, with the folder taken as it is: a player's can have [ and ] in its name."""
    return sorted(glob.glob(os.path.join(glob.escape(folder), pattern), recursive=recursive))


def flags(kind, src, prog):
    """clang-cl's options for one source: CMakeLists.txt's for the DLLs, and no header but the Kit's and clang's own.
    No source line under a diagnostic: the log may go into a player's report, and the lifted code stays out of it."""
    cxx = src.endswith(".cpp")
    rt = os.path.join(o.PS3RECOMP, "runtime")
    f = ["/nologo", "/X", "-fms-compatibility-version=" + MSVC, "/clang:-fno-caret-diagnostics", "/TP" if cxx else "/TC",
         "/DWIN32", "/D_WINDOWS"] + (["/EHsc"] if cxx else [])
    f += ["/O2", "/Ob2", "/DNDEBUG", "-std:c++20" if cxx else "/std:c17", "-MD", "-fno-strict-aliasing", "-fwrapv", "-w", "/GS-"]
    inc = [o.PS3RECOMP, os.path.join(o.PS3RECOMP, "include")]
    inc += [os.path.join(rt, d) for d in ("ppu", "spu", "memory", "syscalls", "platform")]
    inc += [os.path.join(o.PS3RECOMP, "libs", "video"), os.path.join(o.ROOT, "port")]
    if kind == "spu":
        f += ["-O2", "-msse4.1", "-mavx2", "-mfma", "-ffp-contract=off"] + ["-D" + d for d in SPU_DEFINES]
    else:
        f += ["/bigobj", "/clang:-ffp-contract=off", "/clang:-mfma", "-DPPU_MM_LEAN"] + (["/Zc:tlsGuards-"] if cxx else [])
        inc = [os.path.join(o.RECOMPILED, prog)] + inc
        if cxx:
            f += ["/FI" + os.path.join(KIT_DIR, "prelude.h")]
    return f + ["-I" + d for d in inc] + ["/imsvc" + os.path.join(KIT_DIR, "include")]


def sources(out):
    """(kind, program or None for all three, path) of every source of the DLLs."""
    with open(os.path.join(out, "generated_spu", "sources.cmake"), encoding="utf-8") as f:
        gen = [os.path.normpath(p) for p in re.findall(r"\[==\[(.+?)\]==\]", f.read())]
    out = [("spu", None, p) for p in gen + files_in(os.path.join(o.SPU, "wwspm"), "*.c")]
    for prog in o.PROGRAMS:
        out += [("ppu", prog, os.path.join(o.ROOT, "port", "game_module.c")),
                ("ppu", prog, os.path.join(o.SPU, prog, "job_regions.c"))]
        out += [("ppu", prog, p) for p in files_in(os.path.join(o.RECOMPILED, prog), "*.cpp")]
    return out


def headers_digest(out):
    """One digest of every header a source can see, so an object is made again when one changes."""
    h = hashlib.sha256()
    for folder, pat in ((KIT_DIR, "**/*.h"), (os.path.join(o.ROOT, "port"), "*.h"), (o.RECOMPILED, "**/*.h"), (o.SPU, "**/*.h"),
                        (os.path.join(out, "generated_spu"), "**/*.h"), (os.path.join(o.PS3RECOMP, "include"), "**/*.h"),
                        (os.path.join(o.PS3RECOMP, "runtime"), "**/*.h"), (os.path.join(o.PS3RECOMP, "libs", "video"), "*.h")):
        for p in files_in(folder, pat, True):
            h.update((os.path.relpath(p, folder) + " " + o.sha256(p) + "\n").encode())
    return h.hexdigest()


def peak_mb(proc):
    """The most memory a finished process had committed, in MB."""
    import ctypes
    from ctypes import wintypes
    buf = (ctypes.c_size_t * 9)()     # PROCESS_MEMORY_COUNTERS: two DWORDs, then eight SIZE_Ts
    ctypes.cast(buf, ctypes.POINTER(ctypes.c_uint32))[0] = ctypes.sizeof(buf)
    k = ctypes.windll.kernel32
    k.K32GetProcessMemoryInfo.argtypes = [wintypes.HANDLE, ctypes.c_void_p, wintypes.DWORD]
    return buf[8] >> 20 if k.K32GetProcessMemoryInfo(int(proc._handle), buf, ctypes.sizeof(buf)) else 0


def tool(what, cmd, env=None):
    o.say("> " + " ".join(cmd[:4]) + " ...")
    r = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL, env=env)
    text = r.stdout.decode("utf-8", "replace")
    o.say(text[-6000:].rstrip())
    if r.returncode:
        o.die("%s failed; the log says more" % what)


def compile_all(out, jobs, progress):
    """Every object of the three DLLs, the ones made before with the same command, source and headers kept."""
    llvm = llvm_bin()
    clang = os.path.join(llvm, "clang-cl.exe")
    env = {"SystemRoot": os.path.dirname(SYSTEM32), "TEMP": os.environ.get("TEMP", out), "TMP": os.environ.get("TMP", out),
           "PATH": llvm + os.pathsep + SYSTEM32}
    headers = headers_digest(out)
    os.makedirs(os.path.join(out, "obj"), exist_ok=True)
    work, todo = [], []
    for kind, prog, src in sources(out):
        name = "_".join((prog or "spu", os.path.basename(os.path.dirname(src))[:24], os.path.basename(src)))
        obj = os.path.join(out, "obj", name + ".obj")
        cmd = [clang] + flags(kind, src, prog) + ["/c", src, "/Fo" + obj]
        digest = hashlib.sha256(("%s\n%s\n%s" % (" ".join(cmd), headers, o.sha256(src))).encode("utf-8", "surrogatepass")).hexdigest()
        w = (prog, src, obj, cmd, digest)
        work.append(w)
        stamp = obj + ".stamp"
        if not os.path.isfile(obj) or not os.path.isfile(stamp) or open(stamp).read() != digest:
            todo.append(w)
    if len(set(w[2] for w in work)) != len(work):
        o.die("two sources have one object's name")
    o.say("[kit] %d sources, %d to compile, up to %d at a time" % (len(work), len(todo), jobs))
    total = sum(os.path.getsize(w[1]) for w in work)     # the time goes with the size
    done = [total - sum(os.path.getsize(w[1]) for w in todo)]
    progress.part(done[0], total)
    lock, failed, stats, room = threading.Lock(), [], [], Room()

    def one(w):
        if failed:
            return
        with room:
            t = time.monotonic()
            p = subprocess.Popen(w[3], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL, env=env, cwd=out)
            text = p.communicate()[0].decode("utf-8", "replace")
            mb = peak_mb(p)
        with lock:
            if text.strip():
                o.say(text.rstrip()[-3000:])
            if p.returncode:
                o.say("exit 0x%X: %s" % (p.returncode & 0xFFFFFFFF, w[1]))
                failed.append(w[1])
                return
            with open(w[2] + ".stamp", "w") as f:
                f.write(w[4])
            stats.append((time.monotonic() - t, mb, w[1]))
            done[0] += os.path.getsize(w[1])
            progress.part(done[0], total)

    todo.sort(key=lambda w: -os.path.getsize(w[1]))      # the big ones first: no long one alone at the end
    with concurrent.futures.ThreadPoolExecutor(max_workers=jobs) as ex:
        list(ex.map(one, todo))
    if failed:
        o.die("%s did not compile; the log says more" % os.path.basename(failed[0]))
    if stats:
        o.say("[kit] %.0f s of compiler time; the most memory one took: %d MB; at most %d ran at a time"
              % (sum(s[0] for s in stats), max(s[1] for s in stats), room.most))
    return work, env


def link(out, work, env):
    lld = os.path.join(llvm_bin(), "lld-link.exe")
    lib = os.path.join(out, "kernel32.lib")
    tool("lld-link /lib", [lld, "/lib", "/nologo", "/machine:x64", "/def:" + os.path.join(KIT_DIR, "kernel32.def"), "/out:" + lib], env)
    for prog in o.PROGRAMS:
        rsp = os.path.join(out, prog + ".rsp")
        with open(rsp, "w", encoding="utf-8") as f:
            f.write("".join('"%s"\n' % w[2] for w in work if w[0] in (None, prog)))
        # /Brepro: the time stamps are a hash of the file, so the same sources give the same DLL on every PC
        tool("lld-link", [lld, "/nologo", "/dll", "/NODEFAULTLIB", "/NOENTRY", "/MANIFEST:NO", "/machine:x64", "/INCREMENTAL:NO",
                          "/Brepro", "/MAP:" + os.path.join(out, "origins_%s.map" % prog),
                          "/OUT:" + os.path.join(out, "origins_%s.dll" % prog), "@" + rsp, lib], env)


def put_on_disk(src, to):
    """A copy that is whole or not there. Returns (size, SHA-256)."""
    shutil.copyfile(src, to + ".new")
    with open(to + ".new", "rb+") as f:
        os.fsync(f.fileno())
    os.replace(to + ".new", to)
    return os.path.getsize(to), o.sha256(to)


def build(args, out, jobs, progress):
    t0 = time.monotonic()
    progress.phase("check", "Checking the game")
    if not all(o.decrypted(p) for p in o.PROGRAMS):
        for p in o.PROGRAMS.values():
            f = os.path.join(args.game, "USRDIR", p["file"])
            if not os.path.isfile(f) or o.sha256(f) != p["self"]:
                progress.blame = "game"
                o.die("%s is not the one of %s %s: this disc image is another version, or damaged" % (p["file"], o.TITLE_ID, o.APP_VER))
    made = sum(os.path.getsize(os.path.join(d, f)) for d, _, fs in os.walk(o.WORK) for f in fs)
    need, free = max(300, NEED_MB - (made >> 20)), shutil.disk_usage(out).free >> 20
    if free < need:
        o.die("Needs %.1f GB free on %s, has %.1f GB" % (need / 1024, os.path.splitdrive(out)[0], free / 1024))

    if not all(o.decrypted(p) for p in o.PROGRAMS):
        fetched = None
        rpcs3 = args.rpcs3
        if rpcs3 == "download":
            progress.phase("rpcs3", "Downloading RPCS3", quiet=False)
            fetched = ascii_folder(os.path.join(args.home, "gamedata", "rpcs3-download"), "rpcs3-download")
            rpcs3 = fetch_rpcs3(fetched, progress)
        if not rpcs3 or not os.path.isfile(rpcs3):
            progress.blame = "rpcs3"
            o.die("RPCS3 is needed once, to decrypt the games' programs")
        progress.phase("decrypt", "Decrypting the games' programs")
        work = ascii_folder(os.path.join(args.home, "gamedata", "decrypt"), "decrypt")
        progress.blame = "rpcs3"
        try:
            o.decrypt(rpcs3, args.game, work, list(o.PROGRAMS))
            progress.blame = None
        finally:
            if fetched:
                shutil.rmtree(fetched, ignore_errors=True)

    kit, abi = kit_id(), module_abi()
    lifted = os.path.join(o.WORK, "lifted.txt")
    if not os.path.isfile(lifted) or open(lifted).read() != kit or kit == "dev":
        progress.phase("lift", "Translating the games' code", quiet=False)
        names = list(o.PROGRAMS)
        weight = [os.path.getsize(o.elf_path(p)) for p in names]
        for i, p in enumerate(names):
            o.analyze(p)
            progress.part(sum(weight[:i]) + weight[i] * 0.1, sum(weight))
            o.lift(p)
            progress.part(sum(weight[:i + 1]), sum(weight))
        progress.phase("spu", "Translating the SPU programs")
        o.lift_policy_module()
        with open(lifted, "w") as f:
            f.write(kit)
    mod = os.path.join(o.WORK, "module")
    gen = os.path.join(mod, "generated_spu")
    if not os.path.isfile(os.path.join(gen, "done.txt")) or open(os.path.join(gen, "done.txt")).read() != kit or kit == "dev":
        progress.phase("spu", "Translating the SPU programs")
        os.makedirs(gen, exist_ok=True)
        tool("build_spu_workloads", o.PY + [os.path.join(o.TOOLS, "build_spu_workloads.py"), "--lifted", gen, "--out",
                                            os.path.join(gen, "spu_workloads.c"), "--constructor", "--merge-chunks", "--input",
                                            o.elf_path("menu")])
        with open(os.path.join(gen, "done.txt"), "w") as f:
            f.write(kit)

    progress.phase("compile", "Compiling the games' code", quiet=False)
    work, env = compile_all(mod, jobs, progress)
    progress.phase("link", "Linking")
    link(mod, work, env)

    # The DLLs first, then what they were made from: the launcher takes them only with that.
    lines = ["abi=%d" % abi, "kit=%s" % kit]
    for p in o.PROGRAMS:
        size, digest = put_on_disk(os.path.join(mod, "origins_%s.dll" % p), os.path.join(out, "origins_%s.dll" % p))
        lines.append("origins_%s.dll=%d %s" % (p, size, digest))
    built = os.path.join(out, "built.txt")
    with open(built + ".new", "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(lines) + "\n")
        f.flush()
        os.fsync(f.fileno())
    os.replace(built + ".new", built)
    if not args.keep_work:
        shutil.rmtree(o.WORK, ignore_errors=True)
    secs = int(time.monotonic() - t0)
    o.say("built in %d:%02d" % (secs // 60, secs % 60))
    progress.line("@done %d" % secs, True)


def cmd_build(args):
    args.home, args.game = os.path.abspath(args.home), os.path.abspath(args.game)
    out = os.path.join(args.home, "game-code")
    # origins.py's folders, this player's
    o.WORK = os.path.join(out, "work")
    o.ANALYSIS, o.RECOMPILED, o.SPU = (os.path.join(o.WORK, d) for d in ("analysis", "recompiled", "spu"))
    o.ELFS = os.path.join(args.home, "gamedata", "elf")
    os.makedirs(o.WORK, exist_ok=True)
    report = os.fdopen(os.dup(1), "w", encoding="utf-8", errors="replace")
    fd = os.open(os.path.join(out, "build.log"), os.O_WRONLY | os.O_CREAT | os.O_TRUNC | getattr(os, "O_BINARY", 0))
    os.dup2(fd, 1)
    os.dup2(fd, 2)
    os.close(fd)
    jobs = int(args.jobs) if args.jobs else os.cpu_count() or 4
    skip = set() if args.rpcs3 == "download" else {"rpcs3"}
    if all(o.decrypted(p) for p in o.PROGRAMS):
        skip |= {"rpcs3", "decrypt"}
    progress = Progress(report, o.free_jobs(COMPILE_MB, jobs), skip)
    o.say("kit %s, Python %s, %d CPUs, %d MB of memory free" % (kit_id()[:16], platform.python_version(), os.cpu_count() or 0, o.free_mb()))
    try:
        build(args, out, jobs, progress)
        return 0
    except SystemExit:
        if progress.blame:
            progress.line("@wrong " + progress.blame)
        progress.line("@error " + (o.LAST_ERROR[0] if o.LAST_ERROR else "stopped"), True)
    except BaseException as e:   # what nobody foresaw: in one line, with its trace in the log
        import traceback
        traceback.print_exc()
        progress.line("@error %s: %s" % (type(e).__name__, e), True)
    return 1


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    sub = ap.add_subparsers(dest="cmd", required=True)
    p = sub.add_parser("build", help="the disc -> <home>/game-code/origins_*.dll")
    p.add_argument("--game", required=True, help="the disc's PS3_GAME")
    p.add_argument("--home", required=True, help="the player's data folder")
    p.add_argument("--rpcs3", help="rpcs3.exe, or \"download\" for its official build; not needed once the programs are decrypted")
    p.add_argument("--jobs", help="compiles at a time at most (default: the CPUs); fewer while memory is short")
    p.add_argument("--keep-work", action="store_true", help="leave the lifted code and the objects")
    return cmd_build(ap.parse_args())


if __name__ == "__main__":
    sys.exit(main())
