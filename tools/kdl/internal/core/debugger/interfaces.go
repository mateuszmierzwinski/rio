// Package debugger is the core of kdl: a conversation with minikern's kernel
// debugger (kernel/src/kernel/kdl.h) over a byte stream, and the parsing of
// what it answers. It knows nothing of sockets or serial ports: the stream is
// an adapter behind Link (CLAUDE.md Rule 1.2).
package debugger

import "context"

// Link is the board's console: bytes both ways.
type Link interface {
	// Send writes all of p.
	Send(ctx context.Context, p []byte) error
	// Receive returns the next bytes that arrive, at least one, or ctx's error
	// when none came in its time.
	Receive(ctx context.Context) ([]byte, error)
	// Close ends the connection.
	Close() error
}

// Session is one visit to the debugger. It is used by one goroutine.
type Session interface {
	// Enter gets to the prompt: the board may already be there after a panic,
	// else the break-in sequence is sent. It returns what the debugger said on
	// entry.
	Enter(ctx context.Context) (Entry, error)
	// Run runs one command and returns its parsed answer. A command the
	// debugger refuses is an Answer with RC other than 0, not an error.
	Run(ctx context.Context, command string) (Answer, error)
	// Continue lets the machine go on. After a panic it cannot, which is
	// ErrStaysStopped.
	Continue(ctx context.Context) error
	// Dump runs the standard set of commands: what is wanted from a hung board
	// before its power is cut. Commands that fail are kept in the dump.
	Dump(ctx context.Context) (Dump, error)
}
