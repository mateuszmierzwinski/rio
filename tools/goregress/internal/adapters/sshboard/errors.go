package sshboard

import "errors"

// ErrStepTimeout is a terminal step whose WaitFor never appeared.
var ErrStepTimeout = errors.New("sshboard: the screen never showed what the step waited for")

// ErrNoExit is a program still running after its last terminal step.
var ErrNoExit = errors.New("sshboard: the program did not exit after the last step")
