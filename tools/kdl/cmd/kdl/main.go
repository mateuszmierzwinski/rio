// Command kdl talks to minikern's kernel debugger through the board's UART
// (plan K3.9): it stops the machine, runs commands, parses what they answer,
// and lets the machine go on.
//
// Exit status: 0 every command was answered; 1 a command failed (its rc was
// not 0) or the answers of -repeat differ; 2 the debugger could not be
// reached, an answer was damaged, or the command line is wrong.
package main

import (
	"context"
	"encoding/hex"
	"errors"
	"flag"
	"fmt"
	"io"
	"os"
	"os/signal"
	"reflect"
	"strings"
	"time"

	"mattmierzwinski.com/rio/tools/kdl/internal/adapters/uart"
	"mattmierzwinski.com/rio/tools/kdl/internal/core/debugger"
)

var (
	addr    = flag.String("uart", "192.168.86.29:2323", "the bridge's UART port")
	run     = flag.String("run", "", "commands to run, separated by ';'")
	dump    = flag.Bool("dump", false, "take the standard dump instead: calls, threads, processes, interrupts, timers, log")
	repeat  = flag.Int("repeat", 1, "run the commands this many times and require the same answers each time")
	cont    = flag.Bool("cont", false, "let the machine go on afterwards (never after a panic)")
	asJSON  = flag.Bool("json", false, "write JSON instead of text")
	outPath = flag.String("o", "", "write to this file (\"\" = standard output)")
	breakIn = flag.String("break", "1d1d6b646c", "the break-in sequence in hexadecimal (minikern.kdlbreak)")
	timeout = flag.Duration("timeout", 5*time.Minute, "give up after this long")
)

var errDiffers = errors.New("a repeated command answered differently")

func init() {
	flag.Usage = func() {
		fmt.Fprintf(os.Stderr, "Usage: %s [options]\n\n", os.Args[0])
		fmt.Fprintf(os.Stderr, "Stops minikern in its kernel debugger and asks it questions over the UART.\n")
		fmt.Fprintf(os.Stderr, "The machine STAYS stopped unless -cont is given.\n\nOptions:\n")
		flag.PrintDefaults()
	}
}

func main() {
	flag.Parse()
	sequence, err := hex.DecodeString(*breakIn)
	if flag.NArg() != 0 || err != nil || len(sequence) < 2 || (*run == "") == !*dump || *repeat < 1 {
		flag.Usage()
		os.Exit(2)
	}
	ctx, cancel := context.WithTimeout(context.Background(), *timeout)
	ctx, stop := signal.NotifyContext(ctx, os.Interrupt)
	status := visit(ctx, debugger.Config{BreakIn: sequence})
	stop()
	cancel()
	os.Exit(status)
}

// visit connects, does what was asked, and returns the exit status.
func visit(ctx context.Context, config debugger.Config) int {
	link, err := uart.Dial(ctx, *addr)
	if err != nil {
		fmt.Fprintln(os.Stderr, "kdl:", err)
		return 2
	}
	defer func() { _ = link.Close() }()
	s := debugger.New(link, config)
	result, askErr := ask(ctx, s)
	err = errors.Join(askErr, write(result), goOn(ctx, s, askErr))
	if err != nil {
		fmt.Fprintln(os.Stderr, "kdl:", err)
	}
	switch {
	case err == nil && allFine(result):
		return 0
	case err == nil || errors.Is(err, errDiffers):
		return 1
	}
	return 2
}

// ask takes the dump, or runs the commands.
func ask(ctx context.Context, s debugger.Session) (debugger.Dump, error) {
	if *dump {
		return s.Dump(ctx)
	}
	entry, err := s.Enter(ctx)
	result := debugger.Dump{Entry: entry}
	if err != nil {
		return result, err
	}
	for _, command := range strings.Split(*run, ";") {
		answer, err := askRepeatedly(ctx, s, strings.TrimSpace(command))
		if err != nil {
			return result, err
		}
		result.Answers = append(result.Answers, answer)
	}
	return result, nil
}

// askRepeatedly runs command -repeat times. The machine stands still, so an
// answer that changes is one that lost something on the way.
func askRepeatedly(ctx context.Context, s debugger.Session, command string) (debugger.Answer, error) {
	first, err := s.Run(ctx, command)
	for i := 1; i < *repeat && err == nil; i++ {
		var again debugger.Answer
		again, err = s.Run(ctx, command)
		if err == nil && !reflect.DeepEqual(first, again) {
			err = fmt.Errorf("%w: %s, time %d", errDiffers, command, i+1)
		}
	}
	return first, err
}

// goOn types `cont`, also after a failed command; but never at a console where
// no debugger answered, which may be a shell.
func goOn(ctx context.Context, s debugger.Session, before error) error {
	if !*cont || errors.Is(before, debugger.ErrNoDebugger) {
		return nil
	}
	return s.Continue(ctx)
}

func allFine(d debugger.Dump) bool {
	for _, a := range d.Answers {
		if a.RC != 0 && !*dump {
			return false
		}
	}
	return true
}

// write writes the result to -o as -json says.
func write(d debugger.Dump) error {
	if *outPath == "" {
		return format(os.Stdout, d)
	}
	f, err := os.OpenFile(*outPath, os.O_WRONLY|os.O_CREATE|os.O_TRUNC, 0o600)
	if err != nil {
		return err
	}
	return errors.Join(format(f, d), f.Close())
}

func format(w io.Writer, d debugger.Dump) error {
	if *asJSON {
		return debugger.WriteJSON(w, d)
	}
	return debugger.WriteDump(w, d)
}
