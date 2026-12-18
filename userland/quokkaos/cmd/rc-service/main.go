// rc-service — runs a service script's command: rc-service <name> start.
// It runs openrc-run directly, on this terminal; init need not be running.
package main

import (
	"flag"
	"fmt"
	"os"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/adapters/osfs"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/rctools"
)

var (
	etc       = flag.String("etc", "/etc", "where init.d lives")
	openrcRun = flag.String("openrc-run", "/sbin/openrc-run", "the program that runs service scripts")
	list      = flag.Bool("l", false, "list the services")
	exists    = flag.Bool("e", false, "exit 0 if the named service exists")
)

func init() {
	flag.Usage = func() {
		fmt.Fprintf(os.Stderr, "Usage: %s [-l] | [-e] <service> <command> [args]\n\n", os.Args[0])
		fmt.Fprintf(os.Stderr, "Runs a service script's command (start, stop, restart, status, …).\n\nOptions:\n")
		flag.PrintDefaults()
	}
}

func main() {
	flag.Parse()
	e := rctools.Env{Etc: *etc, OpenrcRun: *openrcRun}
	switch {
	case *list:
		for _, name := range e.Services(osfs.Files{}) {
			fmt.Println(name)
		}
		return
	case *exists && flag.NArg() == 1:
		if _, err := e.Script(flag.Arg(0)); err != nil {
			os.Exit(1)
		}
		return
	case flag.NArg() < 2:
		flag.Usage()
		os.Exit(1)
	}
	os.Exit(e.RunScript(flag.Arg(0), flag.Args()[1:]))
}
