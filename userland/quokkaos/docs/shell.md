# The QuokkaOS shell (`/bin/sh`)

`internal/shell` is a POSIX shell (XCU chapter 2) written for QuokkaOS: the
interpreter that runs OpenRC-style init scripts (`#!/sbin/openrc-run`, Gentoo
and Alpine style) and their `/etc/conf.d` fragments, and the board's login
shell over SSH. `cmd/sh` is its binary. It is written here in Go, with no
third-party code; it does not fork.

## Using it

```
sh [-eux] [-i]                      interactive (a prompt when stdin is a terminal, or with -i)
sh [-eux] script [args…]            run a script; $0 is its name
sh [-eux] -c 'commands' [name [args…]]
```

`help` lists the built-in commands.

### On a terminal: line editing and TAB completion

When standard input is a terminal (the serial console, or an SSH login that
asked for one — `ssh host` does, `ssh host cmd` does not) the shell edits its
own command lines (`internal/shell/lineedit`), with the terminal in raw mode
only while a line is typed:

| Key | Does |
|---|---|
| TAB | completes the word before the cursor: a command name (built-ins, functions, programs on `$PATH`) where a command goes, else a path (`~/` included; a directory ends in `/`). Several matches complete to what they share; a second TAB lists them |
| ← → Home End, ^A ^E ^B ^F | move the cursor |
| ↑ ↓, ^P ^N | history (500 lines, this session) |
| Backspace, Delete, ^D on text | delete |
| ^K ^U ^W | delete to the end, to the start, the word before |
| ^L | clear the screen |
| ^C | abandon the line (status 130) |
| ^D on an empty line | end the session |

**^C while a command runs stops the command, never the shell**: the shell
catches SIGINT and SIGQUIT (caught, not ignored, so the program it starts
gets the default action back at exec), and the line is abandoned with status
130 — built-ins such as `sleep` included. Background jobs are not stopped.
The shell has no job control yet, so **^Z is turned off** (`VSUSP` 0) while a
command runs: a stopped command would be waited for for ever.

Over a pipe (`ssh -T host`, a script) lines are read as before, unedited.

## How it is built

| Package | Responsibility |
|---|---|
| `internal/shell/syntax` | lexer (`lexer.go`, `words.go`, `params.go`, `heredoc.go`) → recursive-descent parser (`parser.go`, `compound.go`) → syntax tree (`ast.go`). Runs nothing. Every error has a line number; nesting depth is bounded |
| `internal/shell/arith` | `$((…))`: lexer, precedence-climbing parser, evaluator |
| `internal/shell/pattern` | pattern matching (`case`, `${x#p}`, pathname expansion) — linear-time backtracking |
| `internal/shell/port` | the ports: `ProcessRunner`, `FileSystem`, `SignalSource`, `Terminal` |
| `internal/shell/lineedit` | the interactive line editor: keys (`keys.go`), one handler per action (`handlers.go`), TAB (`complete.go`), drawing (`output.go`). Knows nothing of the shell: a `Completer` answers what a word becomes (`completion.go` in the shell) |
| `internal/shell` | the evaluator: word expansion (`expand*.go`, `fields.go`, `glob.go`), execution (`exec*.go`, `subshell.go`, `jobs.go`, `traps.go`, `redirect.go`) and the built-ins (`builtins*.go`, `testcmd.go`, `printf.go`) |
| `internal/adapters/shellos` | the OS side of the ports: `os/exec`, `os`, `os/signal`, termios (`terminal.go`) |

A script is parsed and run **one complete command (one line) at a time**, as
bash and dash do, so a syntax error on line 50 stops the script there and the
first 49 lines have run.

**Nothing forks.** Subshells `( … )`, command substitutions, every element of
a multi-command pipeline and background jobs run in-process on a copy of the
shell's state (variables, functions, options, directory, traps). Only external
programs are processes. Pipelines are joined by real `pipe(2)`s, so programs
in them see ordinary pipes; a built-in loop writing into a pipe whose reader
has gone ends as if by SIGPIPE (status 141). The working directory is kept by
the shell and given to each program it starts, which also means the shell
never needs `chdir(2)`.

## What is supported

- **Words and quoting**: `'…'`, `"…"`, backslash escapes and line continuation,
  comments, tilde expansion (`~`, `~user` from `/etc/passwd`, and after `:` in
  assignments).
- **Parameters**: assignment, prefix assignments (`FOO=1 cmd`: exported to the
  command only; persistent before special built-ins), `export`, `readonly`,
  `unset`, `local`. Expansion forms `$x ${x} ${x-w} ${x:-w} ${x=w} ${x:=w}
  ${x+w} ${x:+w} ${x?w} ${x:?w} ${#x} ${x#p} ${x##p} ${x%p} ${x%%p}`, with
  glob patterns and quoted pattern parts matching literally.
- **Special parameters**: `$? $# $@ $* $0 $1… ${10} $$ $! $-` and `LINENO`;
  `"$@"` gives one field per parameter (none for no parameters), `"$*"` joins
  with the first byte of `IFS`.
- **Field splitting** on `IFS` (white space and non-white-space delimiters as
  XCU 2.6.5 says), **pathname expansion** (`* ? [...]`, classes, `!`/`^`
  negation, hidden files only by an explicit leading dot, `set -f`).
- **Command substitution** `$(…)` and backquotes, **arithmetic** `$((…))`:
  64-bit wrapping integers, all C operators plus `**`, assignment operators,
  `++`/`--`, `?:`, `,`, hex/octal/`base#n` constants, variables by name.
- **Commands**: simple commands; `if/elif/else`, `case` (patterns joined by
  `|`, optional `(`), `for … in` / `for name`, `while`, `until`, `{ …; }`,
  `( … )`, `break [n]`, `continue [n]`; `&&`, `||`, `!`, `;`, newlines;
  pipelines; functions `name() compound-command [redirections]` with
  positional parameters, `local` (dynamic scoping) and `return`.
- **Redirections**: `< > >> >| <> <& >& n>&- 2>&1 >/dev/null` on any
  descriptor 0–9, on simple and compound commands; `exec` with only
  redirections keeps them; here-documents `<<` and `<<-`, quoted delimiters
  making the body literal.
- **Background** `cmd &` with `$!` and `wait [pid]`; `kill $!`.
- **Built-ins**: `. source : true false echo printf test [ cd pwd shift set
  exit return break continue eval exec command type read trap wait kill
  getopts umask export readonly unset local hash help`, and — because the
  system has no coreutils — `ls cat cp mv rm mkdir rmdir touch chmod ln env
  which sleep df uname head tail ps uptime write clear` (`uptime -s`: when it
  booted). `head` and `tail` take GNU's options: `-n N`, `-N`, `-c N`, `-q`,
  `-v`, several files with `==> name <==` headers; `tail` also `-n +N`/`+N`
  (from line N on) and `-f`, which follows each file by name (a rotated log is
  picked up, a truncated one printed again) until ^C. `tail` reads a regular
  file from its end, so the last lines of a large log cost a few blocks.
  `clear` clears the screen and the scrollback.
  `top` is a program (`/bin/top`, `cmd/top`): it takes the terminal raw to
  read `q`, and ^C stops it as any command. The editor is `nanog`
  (`/bin/nanog`, `cmd/nanog`, `internal/nanog`; `/bin/nano` links to it):
  nano's keys — ^O write, ^X exit (asks about changes), ^K/^U cut and paste
  lines, ^W search, ^G help, ^C position, ^Y/^V pages. The pager is `less`
  (`/bin/less`, `cmd/less`, `internal/pager`): full-screen, less's keys
  (Space/b pages, j/k lines, g/G ends, `/` and `?` regular-expression search
  with n/N, `:n`/`:p` files, h help, q quit), `-N` line numbers, `-S` cut long
  lines, `-i` case-blind search. It reads a pipe while it is still being
  written (`ls | less`, keys from `/dev/tty`). `/bin/more` links to it and
  pages as the classic more does: forward only, into the scrollback, with a
  `--More--(n%)` prompt. Both copy the text through unchanged when the output
  is not a terminal, and draw every control character as text (`^[`,
  `<U+009B>`), so a file cannot drive the terminal.
  The network tools are one program, `/bin/nettools` (`cmd/nettools`,
  `internal/nettools`), run by the name it is linked as: `ifconfig [-a]
  [iface]`, `route [-n]`, `netstat [-tulanp] | -r | -i`, `arp [-a] [-n]
  [-i iface] [host]` and `ping [-4|-6] [-c n] [-i s] [-W s] [-s size] [-q] host`,
  with net-tools' and iputils' output. They read netlink and `/proc/net`; ping
  uses a ping socket and prints each reply's `ttl=`, over IPv6 too (the link
  only: `ping -6 fe80::1%eth0`); `netstat -p` names each socket's process
  (`-` for the kernel's own ports). As root they change the network through
  netlink: `ifconfig eth0 10.0.0.5 netmask 255.0.0.0` (or `10.0.0.5/8`; no
  mask is the class's), `ifconfig eth0 0.0.0.0` to take the address away,
  `route add|del default gw G`, `route add|del -net N netmask M [gw G] [dev
  eth0]`, `route add|del -host H gw G`. A hand-set address stops DHCP until
  the next boot, nothing is saved across a reboot, and `ifconfig eth0 down`,
  MTUs and metrics are refused (the kernel has none of them). Changing the
  address over SSH ends that session, as on any machine.
  `date [-u] [+FORMAT]` prints the clock (strftime's `%Y %m %d %H %M %S %s
  %F %T %a %b %e %Z` and the rest of the common set); timesyncd sets it at
  boot, before the default runlevel starts.
  The classic commands are one program, `/bin/coreutils` (`cmd/coreutils`), linked
  under each name as busybox is: the coreutils set (ls, cp, mv, rm, mkdir,
  chmod, chown, ln, touch, stat, du, df, cat, head, tail, wc, nl, sort,
  uniq, cut, paste, tr, tee, fold, seq, od, base64, the sha*sum family,
  date, id, uname, hostname, env, expr, kill and the rest — `coreutils --list`),
  plus grep (egrep, fgrep) and sed, with GNU's options, output and exit
  statuses. Patterns are POSIX BRE/ERE compiled to Go's RE2 (`internal/posixre`):
  linear time on any input, and back-references are refused. The shell's own
  `ls cat cp mv rm mkdir rmdir touch chmod ln env sleep df uname head tail
  date` are fallbacks: each runs only when no program of that name is on
  `PATH`, so a board without coreutils still has them. `printf`, `echo`,
  `test`, `kill`, `pwd`, `true` and `false` stay built-ins, as in bash.
- **`set`**: `-e` (with POSIX's exemptions: `if`/`while`/`until` conditions,
  all but the last of an `&&`/`||` list, `!`, and everything called from an
  exempt place), `-u`, `-x` (`PS4`), `-f`, `-a`, `-C`, `-n`, `-o name`,
  `set --`, `set args`.
- **Traps**: `EXIT` (also in subshells), ignoring a signal (`trap '' INT`),
  actions for signals (run between commands), `trap -` to reset, `trap` to list.
- **Interactive use**: a command continues over lines until it is complete
  (`PS2`) — a line ending in an unescaped backslash too (POSIX 2.2.1; it ran
  the two halves as two commands until 2026-12-15) — errors do not end the
  session, `PS1` or the default `<directory> $|#` prompt.

## Hardening

Scripts are untrusted input (a package's init script, a conf.d edited by
hand). `Config.Limits` bound what one can make the shell do:

| Limit | Default | Bounds |
|---|---|---|
| `MaxDepth` | 1000 | function calls, `eval`, `.`, substitutions and subshells nested in each other; also the parser's nesting |
| `MaxValue` | 64 MiB | one expanded word, one variable, one command substitution's output, the total size of one command's arguments |
| `MaxFields` | 1 Mi | fields one command's words may expand to |
| `MaxSteps` | unlimited | commands run (the fuzzer sets it) |

Past a limit the script stops with an error, as for any fatal error. `printf`
widths are clamped to 65536. Arithmetic recursion through variables stops at
128 levels. The pattern matcher is linear-backtracking (no exponential
patterns). No input can make the parser or the evaluator panic:
`FuzzShell` runs arbitrary scripts in a sandbox with no programs, files or
signals, and `syntax.FuzzParse`, `arith.FuzzEval` and `pattern.FuzzMatch` fuzz
the pieces.

## Checked against bash

There is no dash on the build host, so the reference is **`bash --posix`
under `LC_ALL=C`**. `internal/shell/testdata/diff/*.cases` holds 500+ cases
(every feature above, error cases, and 16 init-script-shaped programs: a
miniature openrc-run harness with `depend()` and `need`/`use`/`after`,
`ebegin`/`eend`, conf.d defaults, `checkpath`, `yesno`, a start-stop-daemon
argument parser with `getopts`, dispatch on `"$1"`, `extra_commands`, state
values, dependency ordering). `./gen_shell_goldens.sh` (project root, bash
and awk only) runs each through bash and records stdout, stderr and status
in the `.golden` files; `TestDifferentialCorpus` runs them through this shell
and compares byte for byte. Bazel never runs bash. A case may say `#@
stderr-differs: why`, and then only whether stderr is empty is compared — two
cases do, both for an extra line bash prints.

## Deviations

Where bash's POSIX mode and POSIX differ, this shell follows **bash** unless
said otherwise:

- **`echo`** behaves as bash's: `-n`, `-e`, `-E`, no escapes without `-e`.
  POSIX/XSI `echo` (and dash's) always interprets escapes. Portable scripts
  use `printf`.
- **No brace expansion** (`{a,b}`): bash does it even in POSIX mode; POSIX
  has none, and this shell follows POSIX.
- **Errors in special built-ins** follow bash case by case: a readonly
  assignment, `unset` of a readonly, `export`/`readonly` of a bad name, a
  non-numeric `shift` count, `.` of a missing file, `return` outside a
  function and a redirection error on a special built-in end a script; an
  out-of-range `shift` or a bad `break` count do not. `break`/`continue`
  outside a loop are ignored.
- **Prefix assignments before a function** do not persist (bash's POSIX
  mode; POSIX leaves it unspecified).
- **Function names** may be any unquoted word, as in bash.
- **`read` with no name** sets `REPLY` to the whole line, untrimmed (bash).
- **Bad substitutions** (`${x/a/b}`, `${x:1:2}` and other bash extensions)
  fail when they are expanded, with bash's message, as bash does — the rest
  of the script runs.
- **Bytes, not characters**: `${#x}`, `?` and bracket expressions count
  bytes, as in the C locale.
- **`umask`** applies to the files the shell itself creates (redirections,
  symbolic `chmod`). The board's kernel has no `umask(2)`, so a program the
  shell starts keeps the shell's own process umask.
- **In-process jobs**: `$!` of a background job that is not a single external
  command is a synthetic id above Linux's `pid_max` (2²²); `kill` of it ends
  the job at its next command with status 128+signal. `wait` works on both.
- **Trap actions in subshells** are recorded (and `trap` lists them) but do
  not install OS signal handlers; `EXIT` traps of subshells run.
- **`test -t n`** reports whether descriptor n is a character device.
- **Descriptors 3–9** opened with `exec` are the shell's own; programs it
  starts receive 0, 1 and 2.
- `type` of a function does not print its body.
- **Error wording** is bash 5.3's (`case.sh: line 3: x: command not found`).
  For end of file inside `$(` or a backquote bash prints a second line that
  this shell does not.

## Not implemented

`alias`/`unalias`, job control (`jobs`, `fg`, `bg`, `%n`, ^Z), `times`,
`ulimit`, `fc`, `set -v` (accepted, no effect), `read -d/-t/-n`, and the bash
extensions `[[ ]]`, `(( ))`, arrays, `function name`, `$'…'`, `<<<`, `&>`,
`${x/…}`, `${x:off:len}`, `${!x}`. Init scripts written for openrc-run are
POSIX sh and need none of them.
