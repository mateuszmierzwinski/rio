// xfscheck runs minikern's live check of a mounted XFS volume — the boot
// check's passes over the volume while it is in use — and reports what it
// found. Nothing is written to the disk. Exit 0 clean, 1 damaged, 2 the check
// did not finish, 3 it did not run (not root, not XFS, a check already running).
// With -repair the kernel repairs it live (ROADMAP §3 L3): every read on the
// volume is served throughout, writers wait; exit 0 when it finished.
package main

import (
	"flag"
	"fmt"
	"os"
)

var (
	volume = flag.String("volume", "/", "a directory on the XFS volume to check")
	repair = flag.Bool("repair", false, "repair what the check finds, live: reads go on, writers wait")
)

func init() {
	flag.Usage = func() {
		fmt.Fprintf(os.Stderr, "Usage: %s [-volume DIR] [-repair]\n\n", os.Args[0])
		fmt.Fprintf(os.Stderr, "Checks the mounted XFS volume DIR is on, writing nothing; exits non-zero if anything is found.\nWith -repair, repairs it while it stays in use; exits non-zero if the repair did not finish.\n\nOptions:\n")
		flag.PrintDefaults()
	}
}

func main() {
	flag.Parse()
	if flag.NArg() != 0 || *volume == "" {
		flag.Usage()
		os.Exit(exitNotRun)
	}
	status, err := newChecker(minikernKernel{}, os.Stdout, *repair).Run(*volume)
	if err != nil {
		fmt.Fprintf(os.Stderr, "xfscheck: %v\n", err)
	}
	os.Exit(status)
}
