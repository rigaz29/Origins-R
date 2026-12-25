"""Play every movie on the disc through the port's own player, without the games: tools/movies.py [name part ...]

Builds ps3recomp/tests/sail_movies.c and gives a line for each movie: "ok", or "LOOK" when
pictures or sound are missing, out of order or shorter than the file says."""
import glob, os, subprocess, sys
from concurrent.futures import ThreadPoolExecutor

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "scripts"))
import origins

OUT = os.path.join(ROOT, "build", "tests")
SUB = os.path.join(ROOT, "ps3recomp")


def build(env):
    os.makedirs(OUT, exist_ok=True)
    exe = os.path.join(OUT, "sail_movies.exe")
    src = [os.path.join(SUB, "tests", "sail_movies.c")] + \
          [os.path.join(SUB, "libs", "codec", f) for f in ("sail_movie.c", "vdec_ffmpeg.c", "ffmpeg_runtime.c")]
    cmd = ["clang-cl", "/nologo", "/O2", "/MD", "/w", "/DPS3RECOMP_FFMPEG_RUNTIME", "/D_CRT_SECURE_NO_WARNINGS",
           "/I" + os.path.join(SUB, "include"), "/I" + os.path.join(origins.find_ffmpeg(), "include")] + src + \
          ["/Fo" + OUT + os.sep, "/Fe" + exe]
    p = subprocess.run(cmd, env=env, capture_output=True, text=True, shell=False, executable=origins.shutil.which("clang-cl", path=env["PATH"]))
    if p.returncode:
        sys.exit((p.stdout + p.stderr)[-3000:])
    return exe


def main():
    env = origins.toolchain_env()
    exe = build(env)
    env["PATH"] = os.path.join(origins.find_ffmpeg(), "bin") + os.pathsep + env["PATH"]
    files = [f for g in ("coo", "gos") for f in glob.glob(os.path.join(origins.VFS_GAME, "USRDIR", "data", g, "movies", "*.pam"))]
    want = sys.argv[1:]
    files = [f.replace("\\", "/") for f in files if not want or any(w in os.path.basename(f) for w in want)]
    files.sort(key=lambda f: -os.path.getsize(f))
    bad = 0

    def one(f):
        p = subprocess.run([exe, f], env=env, capture_output=True, text=True, errors="replace")
        line = [x for x in p.stdout.splitlines() if x.startswith("RESULT ")]
        return line[0][7:] if line else "%s LOOK died, exit code %#x: %s" % (os.path.basename(f), p.returncode & 0xFFFFFFFF, p.stdout[-300:])

    with ThreadPoolExecutor(max(2, (os.cpu_count() or 4) // 2)) as ex:
        for r in ex.map(one, files):
            print(r, flush=True)
            bad += " ok " not in r
    print("%d movies, %d to look at" % (len(files), bad))
    return bad != 0


if __name__ == "__main__":
    sys.exit(main())
