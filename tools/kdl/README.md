# kdl: the host side of minikern's kernel debugger (plan K3.9)

Stops the board's kernel in its debugger, runs commands there, parses what they answer, and lets the machine
go on. It talks to the board's UART through the bridge, so it works when the network, or the kernel, does not.

```sh
bazel build //tools/kdl/cmd/kdl
K=$(bazel cquery --output=files //tools/kdl/cmd/kdl 2>/dev/null)
$K -run "threads; bt 12" -cont        # stop, ask, go on
$K -dump -o hang.txt                  # everything that is wanted from a hung board
$K -run "help; threads" -repeat 50    # the same answer every time, or exit 1
tools/hil/at_home.py $K -run procs -cont      # away from home
```

**The machine stays stopped unless `-cont` is given**, and services with it. After a panic it cannot go on.

Exit status: **0** every command was answered, **1** a command failed or `-repeat` got different answers,
**2** no debugger, a damaged answer, or a wrong command line.

## A hung board

`tools/hil/hang_dump.sh` takes the standard dump when the board's sshd is silent. `gen_goregress.sh` runs it
before it cuts the power, and again when the board does not come back. Dumps are in `.cache/kdl/`.

## Protocol

`kernel/src/kernel/kdl.h` is the other side. An answer is `KDL> <command>`, one record a line, `KDL_END rc=<n>`.
A record is an optional name and `key=value` fields; a value with blanks is in double quotes, and `text=` takes
the rest of its line. A line that does not parse is an error: that is how a lost byte shows.

## Design

Hexagonal (CLAUDE.md Rule 1): `internal/core/debugger` holds the conversation and the parser behind one port,
`Link`; `internal/adapters/uart` is the bridge's TCP stream. The board is not trusted: what it sends is bounded,
timed, and stripped of anything a terminal would act on (`test/cve`).

Tests: `bazel test //tools/kdl/...`, and `kernel/test/kdl_tool_qemu_test.sh` against a kernel in QEMU.
