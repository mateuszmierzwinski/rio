package main

import "errors"

var (
	errPrinterHTTP = errors.New("gcupsd: the printer answered with an HTTP error")
	errNotIPP      = errors.New("gcupsd: the request is not IPP")
)
