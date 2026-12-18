package coretest

import (
	"context"
	"strings"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
)

// Result is what one command run printed and returned.
type Result struct {
	Out, Err string
	Status   int
}

// Bench is a file system and a machine to run commands on.
type Bench struct {
	FS      *MemFS
	Sys     *Sys
	Environ []string
}

// NewBench is a fresh MemFS and Sys, with PATH and HOME set.
func NewBench() *Bench {
	return &Bench{FS: NewMemFS(), Sys: NewSys(), Environ: []string{"PATH=/bin:/sbin", "HOME=/root"}}
}

// Run runs t with stdin as standard input.
func (b *Bench) Run(t coreutils.Tool, stdin string, args ...string) Result {
	var out, errOut strings.Builder
	env := &coreutils.Env{Stdin: strings.NewReader(stdin), Stdout: &out, Stderr: &errOut, Environ: b.Environ,
		FS: b.FS, Sys: b.Sys}
	st := t.Run(context.Background(), env, args)
	return Result{Out: out.String(), Err: errOut.String(), Status: st}
}
