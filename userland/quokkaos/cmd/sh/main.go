// sh — QuokkaOS's shell: a POSIX shell that runs init scripts and is the
// board's login shell, with the file and environment commands a rescue or
// install session needs built in, on a system that has no coreutils.
package main

import (
	"flag"
	"fmt"
	"os"

	"golang.org/x/sys/unix"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/adapters/shellos"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/shell"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/shell/port"
)

var (
	command     = flag.String("c", "", "run this command string and exit; operands after it are $0, $1, …")
	interactive = flag.Bool("i", false, "interactive: print a prompt even when standard input is not a terminal (an SSH session)")
	errexit     = flag.Bool("e", false, "exit when a command fails (set -e)")
	nounset     = flag.Bool("u", false, "treat unset variables as an error (set -u)")
	xtrace      = flag.Bool("x", false, "print commands as they run (set -x)")
)

func init() {
	flag.Usage = func() {
		fmt.Fprintf(os.Stderr, "Usage: %s [-eux] [-i] [-c command [name [args…]] | script [args…]]\n\n", os.Args[0])
		fmt.Fprintf(os.Stderr, "QuokkaOS shell, a POSIX sh. Type `help` for the built-in commands.\n\n")
		fmt.Fprintf(os.Stderr, "Options:\n")
		flag.PrintDefaults()
	}
}

func main() {
	flag.Parse()
	cfg := baseConfig()
	operands := flag.Args()
	switch {
	case *command != "":
		os.Exit(runCommand(cfg, operands))
	case len(operands) > 0:
		os.Exit(runScript(cfg, operands))
	}
	cfg.Interactive = *interactive || isTerminal(os.Stdin)
	cfg.Terminal = terminalFor(cfg.Interactive, os.Stdin)
	s := newShell(cfg)
	os.Exit(s.Loop(os.Stdin, os.Stdout, os.Stderr, cfg.Interactive))
}

// baseConfig wires the shell to the operating system: the composition root.
func baseConfig() shell.Config {
	dir, err := os.Getwd()
	if err != nil {
		dir = "/"
	}
	return shell.Config{
		Dir: dir, Environ: os.Environ(), Stdin: os.Stdin, Name: "sh",
		Procs: shellos.Procs{}, FS: shellos.FS{}, Signals: shellos.Signals{},
	}
}

// newShell makes the shell and applies -e, -u and -x.
func newShell(cfg shell.Config) *shell.Shell {
	s := shell.New(cfg)
	for letter, on := range map[string]bool{"e": *errexit, "u": *nounset, "x": *xtrace} {
		if on {
			s.SetOptions(letter)
		}
	}
	return s
}

// runCommand is sh -c: the operands are $0 and the positional parameters.
func runCommand(cfg shell.Config, operands []string) int {
	if len(operands) > 0 {
		cfg.Name, cfg.Args = operands[0], operands[1:]
	}
	s := newShell(cfg)
	s.RunLine(*command, os.Stdout, os.Stderr)
	return s.Finish()
}

// runScript runs a script file; its name is $0.
func runScript(cfg shell.Config, operands []string) int {
	src, err := os.ReadFile(operands[0])
	if err != nil {
		fmt.Fprintf(os.Stderr, "sh: %s: %v\n", operands[0], err)
		return 127
	}
	cfg.Name, cfg.Args = operands[0], operands[1:]
	s := newShell(cfg)
	s.RunScript(string(src), os.Stdout, os.Stderr)
	return s.Finish()
}

// isTerminal is true when f is a terminal.
// terminalFor is the terminal an interactive shell edits its lines on: its
// standard input when that is a terminal, else none (plain lines over a
// pipe, as an SSH session without a pseudo-terminal gives).
func terminalFor(interactive bool, in *os.File) port.Terminal {
	if !interactive {
		return nil
	}
	term, err := shellos.NewTerminal(in)
	if err != nil {
		return nil
	}
	return term
}

func isTerminal(f *os.File) bool {
	_, err := unix.IoctlGetTermios(int(f.Fd()), unix.TCGETS)
	return err == nil
}
