# sh
> Interactive POSIX shell and script interpreter.

- Start an interactive shell:
`sh`

- Run a script (with optional positional arguments `$1`, `$2`, ...):
`sh /home/user/scripts/myscript.sh arg1 arg2`

- Run a command string:
`sh -c "for i in 1 2 3; do echo \$i; done"`

## Features
- **Quoting & Expansions:** `'...'`, `"..."`, `\`, `$VAR`, `$?`, `$$`, `$#`, `$0`–`$9`, `$@`, `$*`, `${VAR:-def}`, `${VAR:=def}`, `${VAR:+alt}`, `${#VAR}`, `${VAR%pat}`, `${VAR#pat}`, `$(cmd)`, `` `cmd` ``, `$((arith))`, `~`, `*`/`?`/`[...]` globs.
- **Control Flow:** `if`/`elif`/`else`/`fi`, `for`/`in`/`do`/`done`, `while`/`until`, `case`/`in`/`;;`/`esac`, `break`, `continue`, shell functions (`name() { ... }`) with `return`.
- **Redirections & Pipelines:** `|`, `<`, `>`, `>>`, `2>`, `2>>`, `2>&1`, `&>`, `;`, `&&`, `||`, `&`.
- **Builtins:** `cd` (`cd -`), `pushd`, `popd`, `dirs`, `pwd`, `echo` (`-n`, `-e`), `printf`, `export`, `unset`, `env`, `set` (`-e`, `-x`, `--`), `test`/`[`, `which`, `type`, `command -v`, `basename`, `dirname`, `whoami`, `seq`, `alias`/`unalias`, `source`/`.`, `eval`, `read` (`-p`), `shift`, `history`, `help`, `exit`.
- **Startup files:** `~/.profile` (sourced once per session) and `~/.bashrc` (prompt `PS1`, `CURSOR=underline|block`, `PATH`, aliases).
