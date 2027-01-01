package main

import "errors"

var (
	errNotAQuery   = errors.New("portald: not a name query")
	errGateRefused = errors.New("portald: the kernel did not admit the computer")
)
