// coreutils is QuokkaOS's classic Unix commands in one binary — the
// coreutils set, grep and sed — chosen by the name it is run as:
// /bin/coreutils with a link for each command, as busybox is installed.
// Run as coreutils itself, the first argument names the command, and
// `coreutils --list` prints every name (what the installer links).
package main

import (
	"bufio"
	"context"
	"flag"
	"fmt"
	"os"
	"os/signal"
	"path/filepath"
	"sort"
	"syscall"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/adapters/coreos"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/adapters/rawterm"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils/codec"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils/fields"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils/fileinfo"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils/fileops"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils/lines"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils/sysinfo"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/grep"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/sed"
)

// outputBuffer is standard output's buffer when it is not a terminal: GNU
// tools buffer a pipe or a file the same way.
const outputBuffer = 64 << 10

// listFlag prints the command names, one a line.
var listFlag = flag.Bool("list", false, "print every command name this binary answers to")

func init() {
	flag.Usage = func() {
		fmt.Fprintf(os.Stderr, "Usage: coreutils <command> [args]  (or run as the command's name)\n\n")
		fmt.Fprintf(os.Stderr, "QuokkaOS's classic commands; `<command> --help` lists a command's options.\n\nOptions:\n")
		flag.PrintDefaults()
	}
}

func main() {
	tools := allTools()
	name, args := filepath.Base(os.Args[0]), os.Args[1:]
	if _, ok := tools[name]; !ok {
		flag.Parse()
		if *listFlag {
			printNames(tools)
			return
		}
		if flag.NArg() == 0 || tools[flag.Arg(0)] == nil {
			flag.Usage()
			os.Exit(2)
		}
		name, args = flag.Arg(0), flag.Args()[1:]
	}
	os.Exit(run(tools[name], args))
}

// run runs one command over the real kernel, with ^C and SIGTERM ending
// its context, and standard output buffered unless it is a terminal.
func run(tool coreutils.Tool, args []string) int {
	ctx, stop := signal.NotifyContext(context.Background(), os.Interrupt, syscall.SIGTERM)
	defer stop()
	env := &coreutils.Env{Stdin: os.Stdin, Stdout: os.Stdout, Stderr: os.Stderr, Environ: os.Environ(),
		FS: coreos.NewFS(), Sys: coreos.NewSystem()}
	var out *bufio.Writer
	if !rawterm.IsTerminal(os.Stdout) {
		out = bufio.NewWriterSize(os.Stdout, outputBuffer)
		env.Stdout = out
	}
	status := tool.Run(ctx, env, args)
	if out != nil && out.Flush() != nil && status == 0 {
		status = 1 // the output did not reach its destination
	}
	return status
}

// allTools is every package's commands.
func allTools() map[string]coreutils.Tool {
	all := map[string]coreutils.Tool{}
	for _, set := range []map[string]coreutils.Tool{lines.Tools(), fields.Tools(), codec.Tools(), fileinfo.Tools(),
		fileops.Tools(), sysinfo.Tools(), grep.Tools(), sed.Tools()} {
		for name, t := range set {
			all[name] = t
		}
	}
	return all
}

// printNames lists the commands, sorted.
func printNames(tools map[string]coreutils.Tool) {
	names := make([]string, 0, len(tools))
	for n := range tools {
		names = append(names, n)
	}
	sort.Strings(names)
	for _, n := range names {
		fmt.Println(n)
	}
}
