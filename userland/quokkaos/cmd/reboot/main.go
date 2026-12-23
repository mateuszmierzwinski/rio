// reboot restarts or powers off a QuokkaOS machine, after a sync. The board
// it runs on has no power relay, so this is how it is restarted remotely.
package main

import (
	"flag"
	"fmt"
	"os"
	"time"
)

var poweroff = flag.Bool("poweroff", false, "power off instead of restarting")

func init() {
	flag.Usage = func() {
		fmt.Fprintf(os.Stderr, "Usage: %s [-poweroff]\n\n", os.Args[0])
		fmt.Fprintf(os.Stderr, "Syncs the filesystems, then restarts the machine (or powers it off).\n\nOptions:\n")
		flag.PrintDefaults()
	}
}

func main() {
	flag.Parse()
	action := "restart"
	if *poweroff {
		action = "poweroff"
	}
	if err := newRestarter(linuxKernel{}, newScreenFarewell(leavingPath, displayPidPath, farewellPause, time.Sleep)).Do(action); err != nil {
		fmt.Fprintf(os.Stderr, "reboot: %v\n", err)
		os.Exit(1)
	}
}
