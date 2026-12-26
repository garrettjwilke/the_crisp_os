# Porting software to the crisp OS

the crisp OS is POSIX-enough for small C programs. It is not a full POSIX.1 system, and it cannot run unmodified Linux or Mac binaries.

## What works

- Cross-compile with `m68k-elf-gcc` against `libcrisp.a`
- Standard headers: `stdio.h`, `stdlib.h`, `string.h`, `unistd.h`, `fcntl.h`, `termios.h`, `signal.h`, `time.h`, `dirent.h`, sockets
- Per-process file descriptors, `dup` / `dup2`, pipes, `waitpid`
- `spawn` inheritance of cwd, environment, and open files

## Constraints

- No `fork` / `exec`. Use `crisp_spawn()` / `crisp_spawnp()` (or a thin `posix_spawn` wrapper).
- No `mmap`, pthreads, or dynamic linking.
- Binaries are CRX1, not ELF, at runtime.
- crispfs filenames are at most 255 characters.
- 4 MB RAM, 16 processes, 16 file descriptors per process.
- `signal()` stores handlers; default `SIGINT` / `SIGTERM` terminate the process. Custom handlers are recorded but not yet invoked on the user stack.
- Keep ports small. Large desktop programs will not fit.

## Layout

First-party apps live in `src/apps/<name>/`. Third-party ports live in `ports/<name>/` as optional git submodules plus local patches. See `ports/README.md`. Headless emulator tests: `python3 scripts/crisp-emu.py doctor` then `smoke`.
