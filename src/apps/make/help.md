# make

Lightweight POSIX-subset `make` for building C projects on the crisp OS with `tcc`.

## Usage

```
make [-f file] [-C dir] [-n] [-B] [-s] [VAR=val ...] [target ...]
```

- `-f file`: use `file` instead of `Makefile`
- `-C dir`: change into `dir` before reading the Makefile
- `-n`: print commands without executing them
- `-B`: unconditionally rebuild targets
- `-s`: silent mode (do not echo recipe commands)

## Supported Features

- Variable assignments (`=`, `:=`, `?=`, `+=`) and `$(VAR)` expansion
- Explicit rules (`target: deps`), pattern rules (`%.o: %.c`), and `.PHONY`
- Automatic variables `$@`, `$<`, `$^`
- Recipe prefixes `@` (quiet) and `-` (ignore error)
