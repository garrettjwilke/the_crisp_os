# Ports

Third-party programs live here. First-party apps stay in `src/apps/`.

Each port is a directory:

```
ports/<name>/
  upstream/     # git submodule of the original project
  patches/      # optional unified diffs applied at build time
  port.mk       # SRCS = files relative to this directory
  help.md       # installed to /etc/help/<name>.md
```

The parent repo tracks the submodule pointer, `port.mk`, `help.md`, and crisp patches. Upstream source stays in the submodule. Do not vendor a second copy of the original tree.

Ports are optional. If `ports/<name>/upstream` is not checked out, the Makefile skips that port and the OS still builds. Users who do not want a port can leave the submodule uninitialized.

## Clone

```sh
git submodule update --init --recursive
```

## Add a port

```sh
git submodule add <url> ports/<name>/upstream
# write ports/<name>/port.mk and ports/<name>/help.md
# add patches under ports/<name>/patches/ if needed
make
```

`port.mk` example:

```
SRCS = upstream/kilo.c
```

The top-level Makefile discovers every `ports/*/port.mk`. When the submodule is present it copies `upstream/` into the build tree, applies `patches/*.patch`, builds `/bin/<name>`, and installs `help.md`.

## kilo

`ports/kilo/upstream` tracks [garrettjwilke/kilo](https://github.com/garrettjwilke/kilo.git). Crisp-specific edits belong in `ports/kilo/patches/`, not in a unique vendored copy of `kilo.c`. If the port later needs its own maintained fork, point the submodule at that fork.

## What will not port

- `fork` / `exec` (use `crisp_spawn` / `crisp_spawnp`)
- `mmap`, pthreads, dynamic linking
- Unmodified Linux or Mac binaries
- Programs that need more than 255-character crispfs names
- Large desktop applications (4 MB RAM, 16 processes)

See `docs/porting.md` for the libc and syscall surface.

## epubReader

epubReader is not a kilo-style `ports/<name>/upstream` CLI port. The portable EPUB core lives in `ports/nugbook/src/` (`bookio`, `inflate`, `zipread`, `epub`, `layout`, `epubtrim`). The crisp GUI is `src/apps/epubReader/`, which builds `/bin/epubReader`. Host conversion stays in `ports/nugbook/epubtrim.py`.

## the crisp wiki

the crisp wiki is not a kilo-style CLI port. The packed-corpus reader lives in `ports/nugwiki/src/` (`wiki`, `layout`, `prefs`, `bookmarks`, `session`). The crisp GUI is `src/apps/crisp-wiki/`, which builds `/bin/crisp-wiki`. Host packing stays in `ports/nugwiki/pack.py`. Convert `ports/nugwiki/dumps/` into `ports/nugwiki/data/` with `make nugwiki-data`, then build `build/HD30_nugwiki.hda` with `make nugwiki-hda`. Attach that image on SCSI ID 3; boot mounts it at `/wiki`.
