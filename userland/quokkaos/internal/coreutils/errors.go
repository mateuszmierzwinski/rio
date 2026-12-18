package coreutils

import "errors"

// Errors the commands share.
var (
	// ErrMissingOperand is a command given fewer operands than it needs.
	ErrMissingOperand = errors.New("missing operand")
	// ErrExtraOperand is a command given more operands than it takes.
	ErrExtraOperand = errors.New("extra operand")
	// ErrNotFound is a user or group name /etc does not list.
	ErrNotFound = errors.New("no such user or group")
)
