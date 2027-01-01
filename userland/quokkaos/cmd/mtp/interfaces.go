package main

import "io"

// store is where copied files go: the board's filesystem, or a test's memory.
type store interface {
	// MkdirAll makes a folder and those above it.
	MkdirAll(dir string) error
	// Create starts a file; it is there under its name only once Keep returned nil.
	Create(path string) (newFile, error)
	// Size gives a file's size, and whether there is one.
	Size(path string) (int64, bool)
}

// newFile is a file being written.
type newFile interface {
	io.Writer
	// Keep ends the file and gives it its name.
	Keep() error
	// Abandon ends the file and leaves nothing of it.
	Abandon()
}

// command is one thing the program does.
type command interface {
	Run(args []string) error
}
