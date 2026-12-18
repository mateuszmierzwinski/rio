package sshd

import "io"

// exitStatus is the payload of the exit-status request (RFC 4254 §6.10).
type exitStatus struct {
	Status uint32
}

// execRequest is the payload of an exec request (RFC 4254 §6.5).
type execRequest struct {
	Command string
}

// envRequest is the payload of an env request (RFC 4254 §6.4).
type envRequest struct {
	Name, Value string
}

// subsystemRequest is the payload of a subsystem request (RFC 4254 §6.5).
type subsystemRequest struct {
	Name string
}

// ptyRequest is the payload of a pty-req request (RFC 4254 §6.2).
type ptyRequest struct {
	Term              string
	Cols, Rows        uint32
	WidthPx, HeightPx uint32
	Modes             string
}

// windowChange is the payload of a window-change request (RFC 4254 §6.7).
type windowChange struct {
	Cols, Rows        uint32
	WidthPx, HeightPx uint32
}

// WindowSize is a terminal's size in character cells.
type WindowSize struct {
	Rows, Cols uint16
}

// TerminalSession is what a shell on a terminal is run with: the window
// size, the client's streams, later sizes, and Hangup, closed when the
// client has gone (its channel or connection closed) while the shell runs.
type TerminalSession struct {
	Size   WindowSize
	IO     io.ReadWriter
	Resize <-chan WindowSize
	Hangup <-chan struct{}
}
