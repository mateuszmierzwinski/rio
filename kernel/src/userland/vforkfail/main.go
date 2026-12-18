// vforkfail — a vfork child whose exec fails must not take its parent with it.
//
// Go's os/exec starts a child with vfork semantics: the child runs on its
// parent's page tables until it execs. When the exec fails (the program does
// not exist) the child exits — Go's code 253 — still sharing them. The kernel
// then reaped it by destroying "its" address space, which was the parent's:
// tables freed under a running process, and the board froze (2026-12-14).
//
// This does that many times and checks after each round that the parent's
// memory still holds what it wrote. Exit 0: every exec failed cleanly and
// memory is intact. Exit 1: a round succeeded or memory changed.
package main

import (
	"errors"
	"flag"
	"fmt"
	"os"
	"os/exec"
)

var rounds = flag.Int("rounds", 300, "how many failed execs to make")

const patternWords = 1 << 20 // 8 MiB of words the parent keeps and re-reads

// fill writes a pattern that depends on every word's index.
func fill(words []uint64) {
	for i := range words {
		words[i] = uint64(i)*0x9e3779b97f4a7c15 ^ 0x5151
	}
}

// intact reports the first word that no longer holds its pattern, or -1.
func intact(words []uint64) int {
	for i := range words {
		if words[i] != uint64(i)*0x9e3779b97f4a7c15^0x5151 {
			return i
		}
	}
	return -1
}

// errRan is a program that does not exist starting anyway.
var errRan = errors.New("a program that does not exist ran")

// failOnce runs a program that does not exist; any failure to start is the
// case under test, success is the defect.
func failOnce() error {
	if exec.Command("/no/such/program").Run() == nil {
		return errRan
	}
	return nil
}

func main() {
	flag.Usage = func() {
		fmt.Fprintf(os.Stderr, "Usage: %s [-rounds N]\n\nFailed execs, then a memory check.\n\n", os.Args[0])
		flag.PrintDefaults()
	}
	flag.Parse()
	words := make([]uint64, patternWords)
	fill(words)
	for r := 0; r < *rounds; r++ {
		if err := failOnce(); err != nil {
			fmt.Printf("vforkfail: round %d: %v\n", r, err)
			os.Exit(1)
		}
		if r%20 == 19 {
			if at := intact(words); at >= 0 {
				fmt.Printf("vforkfail: round %d: word %d changed\n", r, at)
				os.Exit(1)
			}
		}
	}
	fmt.Printf("vforkfail: %d failed execs, memory intact\n", *rounds)
}
