package main

// command is one thing the program does.
type command interface {
	Run(args []string) error
}
