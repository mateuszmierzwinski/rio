// hibernate saves the machine's memory and every program's state to the
// image file and powers off (or reboots, or carries on, by -mode); the next
// boot restores it. minikern's /sys/power, as on Linux.
package main

import (
	"flag"
	"fmt"
	"os"
)

var mode = flag.String("mode", "", "what follows the image: shutdown, reboot or test (default: the kernel's choice, /sys/power/disk)")

func init() {
	flag.Usage = func() {
		fmt.Fprintf(os.Stderr, "Usage: %s [-mode shutdown|reboot|test]\n\n", os.Args[0])
		fmt.Fprintf(os.Stderr, "Syncs, then hibernates: memory to /hibernate, then off. Root only.\n\nOptions:\n")
		flag.PrintDefaults()
	}
}

func main() {
	flag.Parse()
	if flag.NArg() != 0 {
		flag.Usage()
		os.Exit(2)
	}
	report, err := newHibernator(linuxPower{}).Do(*mode)
	if report != "" {
		fmt.Println(report)
	}
	if err != nil {
		fmt.Fprintf(os.Stderr, "hibernate: %v\n", err)
		os.Exit(1)
	}
}
