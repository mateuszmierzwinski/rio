// bluetoothd readies the board's Bluetooth controller and, so far, says who
// it is and what it hears. The beginning of RIO's own Bluetooth stack (plan
// K10.5): the kernel carries packets (/dev/bluetooth), everything else is
// here, written from the Bluetooth specification.
package main

import (
	"context"
	"flag"
	"fmt"
	"log"
	"os"
	"os/signal"
	"syscall"
	"time"
)

var (
	device      = flag.String("device", "/dev/bluetooth", "the controller's device")
	firmwareDir = flag.String("firmware", "/lib/firmware", "where makers' firmware files are (a Realtek controller's patch is rtl_bt/... under it)")
	listenFor   = flag.Duration("listen", 0, "after the controller is ready, scan and inquire this long, say what was heard, and leave")
)

func init() {
	flag.Usage = func() {
		fmt.Fprintf(os.Stderr, "Usage: %s [options]\n\n", os.Args[0])
		fmt.Fprintf(os.Stderr, "Readies the Bluetooth controller (its maker's patch included) and keeps it.\n\nOptions:\n")
		flag.PrintDefaults()
	}
}

func main() {
	flag.Parse()
	if *listenFor < 0 || *listenFor > time.Minute {
		fmt.Fprintln(os.Stderr, "bluetoothd: -listen is between 0 and one minute")
		flag.Usage()
		os.Exit(1)
	}
	ctx, stop := signal.NotifyContext(context.Background(), os.Interrupt, syscall.SIGTERM)
	defer stop()
	if err := run(ctx, *device, *firmwareDir, *listenFor); err != nil {
		fmt.Fprintln(os.Stderr, "bluetoothd:", err)
		stop()
		os.Exit(1) //nolint:gocritic // stop is called above; the deferred one is for the other path
	}
}

// run opens the device, readies the controller, and either listens once or
// holds the controller until told to stop.
func run(ctx context.Context, device, firmwareDir string, listenFor time.Duration) error {
	t, err := openDevice(device)
	if err != nil {
		return err
	}
	defer func() { _ = t.Close() }()
	logger := log.New(os.Stderr, "bluetoothd: ", log.LstdFlags)
	c := newController(t, dirFirmware{dir: firmwareDir}, logger)
	id, err := c.bringUp(ctx)
	if err != nil {
		return err
	}
	logger.Printf("ready: Bluetooth HCI version %d, maker %04x, address %02x:%02x:%02x:..:..:..%s", id.Version.HCIVersion,
		id.Version.Manufacturer, id.Address[5], id.Address[4], id.Address[3], patchedNote(id))
	if listenFor == 0 {
		<-ctx.Done()
		return nil
	}
	h, err := c.listen(ctx, listenFor)
	logger.Printf("heard in %s: %d low-energy advertisement(s) from %d device(s), %d classic device(s)", listenFor, h.Advertisements,
		h.Advertisers, h.Classic)
	return err
}

// patchedNote says which chip was patched, for the log line.
func patchedNote(id identity) string {
	if id.Chip == "" {
		return ""
	}
	return ", a " + id.Chip + " with its patch loaded"
}
