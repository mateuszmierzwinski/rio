package main

import (
	"os"

	"golang.org/x/sys/unix"
)

// ttyTerminal is the terminal top runs on: standard input put in
// character-at-a-time mode (no ICANON, no ECHO) when it is a terminal, so
// one q quits without Enter; a pipe is read as it comes.
type ttyTerminal struct {
	in    *os.File
	saved *unix.Termios // nil when stdin is not a terminal
	keys  chan byte
}

// newTTYTerminal takes over in and starts the key reader. The reader
// goroutine lives as long as the process: it ends when in reaches its end
// or fails, closing the channel, and nothing waits for it, because top
// exits by returning from main while it may still be blocked in a read.
func newTTYTerminal(in *os.File) terminal {
	t := &ttyTerminal{in: in, keys: make(chan byte)}
	t.enterKeyMode()
	go t.readKeys()
	return t
}

// enterKeyMode turns line editing and echo off, remembering the old mode.
func (t *ttyTerminal) enterKeyMode() {
	old, err := unix.IoctlGetTermios(int(t.in.Fd()), unix.TCGETS) // #nosec G115 -- a descriptor
	if err != nil {
		return
	}
	raw := *old
	raw.Lflag &^= unix.ICANON | unix.ECHO
	raw.Cc[unix.VMIN], raw.Cc[unix.VTIME] = 1, 0
	if unix.IoctlSetTermios(int(t.in.Fd()), unix.TCSETS, &raw) == nil { // #nosec G115 -- a descriptor
		t.saved = old
	}
}

// readKeys forwards each byte read until the input ends.
func (t *ttyTerminal) readKeys() {
	defer close(t.keys)
	buf := make([]byte, 1)
	for {
		n, err := t.in.Read(buf)
		if err != nil {
			return
		}
		if n == 1 {
			t.keys <- buf[0]
		}
	}
}

func (t *ttyTerminal) Keys() <-chan byte { return t.keys }

// Rows is the window height from TIOCGWINSZ on standard output, 24 when
// that is not a terminal or says 0.
func (t *ttyTerminal) Rows() int {
	ws, err := unix.IoctlGetWinsize(int(os.Stdout.Fd()), unix.TIOCGWINSZ) // #nosec G115 -- a descriptor
	if err != nil || ws.Row == 0 {
		return 24
	}
	return int(ws.Row)
}

func (t *ttyTerminal) Restore() {
	if t.saved != nil {
		_ = unix.IoctlSetTermios(int(t.in.Fd()), unix.TCSETS, t.saved) // #nosec G115 -- a descriptor
	}
}
