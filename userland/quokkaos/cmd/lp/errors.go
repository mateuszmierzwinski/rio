package main

import "errors"

var (
	errNoService = errors.New("the print service does not answer (is gcupsd running?)")
	errRefused   = errors.New("refused")
	errUsage     = errors.New("usage")
)
