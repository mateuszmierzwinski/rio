// Package cve_test is kdl's security regression suite (CLAUDE.md Rule 25).
// kdl is a terminal client of an untrusted machine, the class of minicom,
// screen and ssh: the other end may try to act on the operator's terminal
// (escape sequences: CVE-2003-0063, CVE-2021-27135 and their class), to have
// its own commands run (injection through a command line), or to exhaust or
// hang the client.
package cve_test

import (
	"bytes"
	"context"
	"errors"
	"net"
	"testing"
	"time"

	"mattmierzwinski.com/rio/tools/kdl/internal/adapters/uart"
	"mattmierzwinski.com/rio/tools/kdl/internal/core/debugger"
)

// dial returns a Link to a server on loopback that runs serve.
func dial(t *testing.T, serve func(net.Conn)) debugger.Link {
	t.Helper()
	l, err := net.Listen("tcp", "127.0.0.1:0")
	if err != nil {
		t.Fatal(err)
	}
	t.Cleanup(func() { _ = l.Close() })
	go func() { // ends with its connection or the listener, both closed above
		if c, err := l.Accept(); err == nil {
			serve(c)
			_ = c.Close()
		}
	}()
	link, err := uart.Dial(context.Background(), l.Addr().String())
	if err != nil {
		t.Fatal(err)
	}
	t.Cleanup(func() { _ = link.Close() })
	return link
}

func readLine(c net.Conn) string {
	var line []byte
	b := make([]byte, 1)
	for {
		if _, err := c.Read(b); err != nil || b[0] == '\r' {
			return string(line)
		}
		line = append(line, b[0])
	}
}

func TestEscapeSequencesDoNotReachTheTerminal(t *testing.T) {
	evil := "\x1b]0;owned\x07\x1b[2J\x9b31m"
	link := dial(t, func(c net.Conn) {
		readLine(c)
		_, _ = c.Write([]byte("\nkdl> "))
		command := readLine(c)
		_, _ = c.Write([]byte(command + "\nKDL> " + command + "\nlog text=" + evil + "\nthread name=\"" + evil + "\"\nKDL_END rc=0\nkdl> "))
		readLine(c)
	})
	s := debugger.New(link, debugger.Config{BreakIn: []byte("\x1d\x1dkdl")})
	if _, err := s.Enter(context.Background()); err != nil {
		t.Fatal(err)
	}
	a, err := s.Run(context.Background(), "dmesg")
	if err != nil {
		t.Fatal(err)
	}
	var out bytes.Buffer
	_ = debugger.WriteAnswer(&out, a)
	_ = debugger.WriteJSON(&out, a)
	for _, b := range out.Bytes() {
		if (b < 0x20 && b != '\n') || b > 0x7e {
			t.Fatalf("byte %#x reached the output: %q", b, out.String())
		}
	}
}

func TestACommandCannotCarryASecondOne(t *testing.T) {
	for _, command := range []string{"bt\rw ! 0x0 1", "bt\nreboot", "\x1d\x1dkdl", ""} {
		if debugger.ValidCommand(command) {
			t.Errorf("%q was accepted", command)
		}
	}
}

func TestAMachineThatTalksForEverIsLeft(t *testing.T) {
	link := dial(t, func(c net.Conn) {
		readLine(c)
		_, _ = c.Write([]byte("\nkdl> "))
		command := readLine(c)
		_, _ = c.Write([]byte("KDL> " + command + "\n"))
		junk := bytes.Repeat([]byte("log text=x\n"), 4096)
		for {
			if _, err := c.Write(junk); err != nil {
				return
			}
		}
	})
	s := debugger.New(link, debugger.Config{BreakIn: []byte("\x1d\x1dkdl")})
	if _, err := s.Enter(context.Background()); err != nil {
		t.Fatal(err)
	}
	if _, err := s.Run(context.Background(), "dmesg"); !errors.Is(err, debugger.ErrTooLong) {
		t.Fatalf("err = %v, want ErrTooLong", err)
	}
}

func TestASilentMachineDoesNotHangTheClient(t *testing.T) {
	link := dial(t, func(c net.Conn) { _, _ = c.Read(make([]byte, 1)); time.Sleep(3 * time.Second) })
	ctx, cancel := context.WithCancel(context.Background())
	time.AfterFunc(200*time.Millisecond, cancel)
	began := time.Now()
	if _, err := link.Receive(ctx); err == nil {
		t.Fatal("Receive returned bytes nobody sent")
	}
	if took := time.Since(began); took > 2*time.Second {
		t.Fatalf("Receive outlived its context by %v", took)
	}
}
