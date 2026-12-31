// wifid readies the board's Wi-Fi adapter: so far it uploads the adapter's
// firmware, brings it up as a station and says which networks it hears. The beginning of RIO's own Wi-Fi (plan
// K10.6): the kernel carries USB transfers (/dev/wifi), everything else is
// here, written from the facts of the maker's driver and from the standard.
package main

import (
	"flag"
	"fmt"
	"log"
	"os"
)

var (
	devicePath  = flag.String("device", "/dev/wifi", "the adapter's device")
	firmwareDir = flag.String("firmware", "/lib/firmware/aic8800", "where the maker's firmware files are")
)

func init() {
	flag.Usage = func() {
		fmt.Fprintf(os.Stderr, "Usage: %s [options]\n\n", os.Args[0])
		fmt.Fprintf(os.Stderr, "Readies the Wi-Fi adapter (its firmware uploaded) and lists the networks it hears.\n\nOptions:\n")
		flag.PrintDefaults()
	}
}

func main() {
	flag.Parse()
	if flag.NArg() != 0 {
		flag.Usage()
		os.Exit(1)
	}
	if err := run(*devicePath, *firmwareDir); err != nil {
		fmt.Fprintln(os.Stderr, "wifid:", err)
		os.Exit(1)
	}
}

func run(path, firmware string) error {
	dev, err := openDevice(path)
	if err != nil {
		return err
	}
	defer func() { _ = dev.Close() }()
	files, logger := dirFirmware{dir: firmware}, log.New(os.Stderr, "wifid: ", log.LstdFlags)
	if err := startFirmware(dev, files, logger); err != nil {
		return err
	}
	return bringUpAndScan(dev, files, logger)
}
