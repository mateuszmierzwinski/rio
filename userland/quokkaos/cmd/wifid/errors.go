package main

import "errors"

var (
	errOutsideDirectory = errors.New("a firmware file's name that leaves its directory")
	errNothingCame      = errors.New("nothing came from the adapter in time")
	errNoAdapter        = errors.New("no Wi-Fi adapter is there")
)
