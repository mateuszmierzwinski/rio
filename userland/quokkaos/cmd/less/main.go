// less pages text a screen at a time: QuokkaOS's pager, installed as
// /bin/less with /bin/more linking to it. Started as more, it behaves as
// the classic more does: forward only, into the scrollback.
package main

import (
	"flag"
	"fmt"
	"os"
	"path/filepath"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/pager"
)

// versionText is what -version prints.
const versionText = "less (QuokkaOS) 1.0"

var (
	chop        = flag.Bool("S", false, "cut long lines at the screen's edge instead of wrapping them (less)")
	lineNumbers = flag.Bool("N", false, "number the lines (less)")
	ignoreCase  = flag.Bool("i", false, "make searches ignore case (less)")
	version     = flag.Bool("version", false, "print the version and exit")
)

func init() {
	flag.Usage = func() {
		fmt.Fprintf(os.Stderr, "Usage: %s [options] [file...]\n\n", filepath.Base(os.Args[0]))
		fmt.Fprintf(os.Stderr, "Shows files, or standard input, a screen at a time. h inside lists the keys; q quits.\n")
		fmt.Fprintf(os.Stderr, "Started as more, it prints forward only, into the scrollback.\n\nOptions:\n")
		flag.PrintDefaults()
	}
}

func main() {
	flag.Parse()
	if *version {
		fmt.Println(versionText)
		return
	}
	asMore := filepath.Base(os.Args[0]) == "more"
	opts := pager.Options{Chop: *chop, LineNumbers: *lineNumbers, IgnoreCase: *ignoreCase}
	os.Exit(run(flag.Args(), asMore, opts))
}
