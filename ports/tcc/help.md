# tcc

Tiny C Compiler for the crisp OS (MC68000 / CRX1).

## Usage

```sh
tcc [options] file.c ... -o output
```

## Options

- `-o <file>` — write CRX1 executable (or `.o` with `-c`)
- `-c` — compile to ELF object file without linking
- `-I<dir>` — add header search directory
- `-D<name>[=val]` — define preprocessor macro
- `-mcrisp-gui` — mark CRX1 binary as a GUI app (`flags=1`, 32 KB stack)
- `-mcrisp-cli` — force console app (`flags=0`)
- `-mcrisp-stack=<bytes>` — set CRX1 stack size (2048..65536)
- `-nostdlib` — do not link `crt0.o`, `libcrisp.a`, `libgcc.a`

## Examples

```sh
tcc hello.c -o hello
./hello

tcc -mcrisp-gui myapp.c -o myapp
./myapp
```
