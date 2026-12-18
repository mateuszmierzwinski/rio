// nanog edits a text file in the terminal, nano-style: QuokkaOS's editor,
// installed as /bin/nanog with /bin/nano linking to it.
package main

import (
	"flag"
	"fmt"
	"os"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/adapters/rawterm"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/nanog"
)

var version = flag.Bool("version", false, "print the version and exit")

func init() {
	flag.Usage = func() {
		fmt.Fprintf(os.Stderr, "Usage: %s [file]\n\n", os.Args[0])
		fmt.Fprintf(os.Stderr, "Edits a text file in the terminal. ^G inside lists the keys; ^X exits.\n\nOptions:\n")
		flag.PrintDefaults()
	}
}

func main() {
	flag.Parse()
	if *version {
		fmt.Println(nanog.Version)
		return
	}
	if flag.NArg() > 1 {
		flag.Usage()
		os.Exit(2)
	}
	os.Exit(run(flag.Arg(0)))
}

// run edits path on the terminal and gives the terminal back as it was.
func run(path string) int {
	term, err := rawterm.Open(os.Stdin, os.Stdout, rawterm.Options{AltScreen: true})
	if err != nil {
		fmt.Fprintf(os.Stderr, "nanog: standard input is not a terminal: %v\n", err)
		return 1
	}
	defer term.Restore()
	session, err := nanog.New(term, osFiles{}, path)
	if err != nil {
		term.Restore()
		fmt.Fprintf(os.Stderr, "nanog: %s: %v\n", path, err)
		return 1
	}
	if err := session.Run(); err != nil {
		term.Restore()
		fmt.Fprintf(os.Stderr, "nanog: %v\n", err)
		return 1
	}
	return 0
}
