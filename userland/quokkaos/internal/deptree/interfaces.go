// Package deptree is OpenRC's dependency tree for QuokkaOS: each
// script's depend() — run in the shell, with need, use, want, after,
// before, provide and keyword recording — turned into the service files
// internal/graph orders. Results are cached by the modification times of
// each script, its conf.d files and rc.conf, as OpenRC's deptree is, so a
// boot evaluates only what changed.
package deptree

import "mattmierzwinski.com/rio/userland/quokkaos/internal/openrc"

// Evaluator runs one script's depend (openrc.Depend in production).
type Evaluator interface {
	Depend(script string) (openrc.Deps, error)
}

// Files is the file access the tree needs.
type Files interface {
	// MTime is a file's modification time in nanoseconds, 0 when absent.
	MTime(path string) int64
	ReadFile(path string) ([]byte, error)
	WriteFile(path string, data []byte) error
}
