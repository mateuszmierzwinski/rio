// openrc — asks init to change runlevel: openrc default, openrc shutdown,
// openrc reboot.
package main

import (
	"flag"
	"fmt"
	"os"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/control"
)

var sock = flag.String("socket", control.SocketPath, "init's control socket")

func init() {
	flag.Usage = func() {
		fmt.Fprintf(os.Stderr, "Usage: %s [runlevel|shutdown|reboot|poweroff]\n\n", os.Args[0])
		fmt.Fprintf(os.Stderr, "Changes the runlevel (default: default).\n\nOptions:\n")
		flag.PrintDefaults()
	}
}

func main() {
	flag.Parse()
	lv := "default"
	if flag.NArg() > 0 {
		lv = flag.Arg(0)
	}
	resp, err := control.Ask(*sock, control.Request{Op: control.OpRunlevel, Name: lv})
	if err == nil && resp.Error != "" {
		err = fmt.Errorf("%s", resp.Error)
	}
	if err != nil {
		fmt.Fprintf(os.Stderr, " * openrc: %v\n", err)
		os.Exit(1)
	}
}
