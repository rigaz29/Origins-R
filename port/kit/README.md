# The Kit's toolchain files

What a release needs to build the games' DLLs (`origins_menu.dll`, `origins_coo.dll`, `origins_gos.dll`) on a player's
PC with clang-cl and lld-link alone: no Visual Studio, no Windows SDK, no import library of a C runtime.

- `include/`: the C library declarations the lifted code uses, each function declared the way the Universal C Runtime
  exports it, so the DLLs call the same functions (through `port/game_module.c`) as a build with Microsoft's headers.
  Written for Ascension-R, MIT like the rest. clang's own headers cover the rest.
- `prelude.h`: forced into the lifted PPU sources: the guest barriers without C++'s `<atomic>`.
- `kernel32.def`: the DLLs' one import. Windows gives a DLL's thread-locals an index only if it imports something.

`scripts/kit.py build` uses them; `scripts/package.py` puts them into the Kit.
