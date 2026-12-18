// Command qmc is the Quokka Management Console: a text-mode console for a
// VisionFive 2 running minikern, in the spirit of the Solaris Management
// Console and wearing Lazurite's clothes — the same termkit widgets, the
// same grey-on-blue text desktop, keys adapted to a program that watches a
// machine instead of editing files.
//
// It shows the board's processors, memory and temperature, refreshes on
// its own, and keeps retrying a board that has gone away: a development
// board is power-cycled and reflashed constantly, so being unreachable is
// ordinary and the console treats it that way — the figures stay on screen
// with their age showing, the status line says what went wrong and when
// the next attempt is due, and an answer puts it straight back.
//
// This file is the process half of the composition root (Rule 7.3):
// flags, the real terminal, signals, and the one place a concrete adapter
// is named.
package main

import (
	"context"
	"flag"
	"fmt"
	"io"
	"log"
	"os"
	"os/signal"
	"syscall"
	"time"

	"mattmierzwinski.com/rio/lib/go/termkit/tty"
	"mattmierzwinski.com/rio/tools/qmc/internal/adapters/boardapi"
	"mattmierzwinski.com/rio/tools/qmc/internal/console"
	"mattmierzwinski.com/rio/tools/qmc/internal/version"
)

// brand is what the window and the About box are titled.
const brand = "QMC"

// defaultBoard is the operator's VisionFive 2 on the bench. It is a
// default rather than a constant used anywhere: -addr replaces it, and so
// does F3 while the console is running.
const defaultBoard = "192.168.86.247:" + defaultPort

// defaultPort is qmcd's port. It is written out here rather than imported
// so that this line reads as a whole address; proto.DefaultPort is the
// same number and the client parses either form.
const defaultPort = "9910"

var (
	addr     = flag.String("addr", defaultBoard, "host:port of the board's qmcd")
	interval = flag.Duration("interval", 2*time.Second, "how often to read the board")
	timeout  = flag.Duration("timeout", 3*time.Second, "how long one reading may take")
	retry    = flag.Duration("retry", time.Second, "how long to wait before the first retry")
	backoff  = flag.Duration("backoff", 15*time.Second, "the longest wait between retries")
	once     = flag.Bool("once", false, "print one reading as text and exit (no terminal needed)")
	logPath  = flag.String("log", "", "write diagnostics to this file (they are discarded otherwise)")
	show     = flag.Bool("version", false, "print the version and exit")
)

func init() {
	flag.Usage = func() {
		fmt.Fprintf(os.Stderr, "Usage: %s [options]\n\n", os.Args[0])
		fmt.Fprintf(os.Stderr, "%s — the Quokka Management Console.\n", brand)
		fmt.Fprintf(os.Stderr, "Watches a VisionFive 2 running qmcd: processors, memory, temperature.\n")
		fmt.Fprintf(os.Stderr, "F2 reads now, F3 changes the board, F5 pauses, F10 opens the menu,\n")
		fmt.Fprintf(os.Stderr, "Alt+X leaves. A board that goes away is retried until it comes back.\n\n")
		fmt.Fprintf(os.Stderr, "The link to the board is NOT authenticated and NOT encrypted.\n\n")
		fmt.Fprintf(os.Stderr, "Options:\n")
		flag.PrintDefaults()
	}
}

func main() {
	flag.Parse()
	if *show {
		fmt.Println(brand, version.String())
		return
	}
	if err := validate(); err != nil {
		fmt.Fprintln(os.Stderr, "qmc:", err)
		flag.Usage()
		os.Exit(1)
	}
	if err := run(); err != nil {
		fmt.Fprintln(os.Stderr, "qmc:", err)
		os.Exit(1)
	}
}

// validate checks the flags that have no sensible wrong value. The
// durations are the ones worth checking: a zero interval would read the
// board as fast as the network allows, which on a board with four cores
// and a from-scratch kernel is a denial of service aimed at the thing
// being measured.
func validate() error {
	switch {
	case *addr == "":
		return errNoAddress
	case *interval <= 0, *timeout <= 0, *retry <= 0:
		return errNonPositive
	case *backoff < *retry:
		return errBackoffTooShort
	}
	return nil
}

// run reads the board once, or opens the console.
func run() error {
	if *once {
		return reportOnce()
	}
	return interactive()
}

// reportOnce prints one reading as text. It needs no terminal, which is
// what makes it the thing to run from a script, from a pipe, or when the
// question is whether the board answers at all.
func reportOnce() error {
	ctx, cancel := context.WithTimeout(context.Background(), *timeout)
	defer cancel()
	snap, err := boardapi.New(*addr, *timeout).Snapshot(ctx)
	if err != nil {
		return err
	}
	return console.Report(os.Stdout, *addr, snap)
}

// interactive opens the terminal and runs the console on it.
func interactive() error {
	closeLog, err := diagnostics(*logPath)
	if err != nil {
		return err
	}
	defer closeLog()
	ctx, stop := signal.NotifyContext(context.Background(), syscall.SIGTERM, syscall.SIGHUP)
	defer stop()
	screen, closeScreen := tty.Output(os.Stdout)
	defer closeScreen()
	terminal, restore, err := tty.Open(os.Stdin, screen)
	if err != nil {
		return err
	}
	defer restore()
	return console.New(ctx, deps(terminal)).Run()
}

// deps wires the adapters into the console's ports.
func deps(terminal console.Terminal) console.Deps {
	return console.Deps{
		Terminal: terminal,
		Dial:     func(at string) console.Board { return boardapi.New(at, *timeout) },
		Clock:    wallClock{},
		Address:  *addr,
		Interval: *interval,
		Retry:    console.Retry{First: *retry, Max: *backoff},
		Brand:    brand,
		Version:  version.String(),
	}
}

// wallClock is the console's own clock — a real one, unlike the board's.
type wallClock struct{}

// Now is the time here, which is what stamps a reading's arrival: the
// board cannot say when it took one.
func (wallClock) Now() time.Time { return time.Now() }

// diagnostics points the log at a file, or at nothing: the screen belongs
// to the console, and a line written to it by a library would be drawn
// over the window. It answers the function that closes the file.
func diagnostics(path string) (func(), error) {
	if path == "" {
		log.SetOutput(io.Discard)
		return nothingToClose, nil
	}
	f, err := os.OpenFile(path, os.O_CREATE|os.O_WRONLY|os.O_APPEND, 0o600)
	if err != nil {
		return nil, err
	}
	log.SetOutput(f)
	return func() { _ = f.Close() }, nil
}

// nothingToClose is what closes a log that goes nowhere.
func nothingToClose() {
	// No file was opened.
}
