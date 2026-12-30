// bluetoothd readies the board's Bluetooth controller and, so far, says who
// it is and what it hears. The beginning of RIO's own Bluetooth stack (plan
// K10.5): the kernel carries packets (/dev/bluetooth), everything else is
// here, written from the Bluetooth specification.
package main

import (
	"context"
	"errors"
	"flag"
	"fmt"
	"log"
	"os"
	"os/signal"
	"syscall"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/adapters/inputarea"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/btstate"
)

var (
	device      = flag.String("device", "/dev/bluetooth", "the controller's device")
	firmwareDir = flag.String("firmware", "/lib/firmware", "where makers' firmware files are (a Realtek controller's patch is rtl_bt/... under it)")
	listenFor   = flag.Duration("listen", 0, "after the controller is ready, scan and inquire this long, say what was heard, and leave")
	peer        = flag.String("services", "", "after the controller is ready, connect to this low-energy device (aa:bb:cc:dd:ee:ff), list its services, and leave")
	statusPath  = flag.String("status", "/run/bluetoothd.status", "where the service writes what it hears, for the desktop")
	commandPath = flag.String("commands", "/run/bluetoothd.cmd.d", "the directory the desktop puts its commands into, one a file (made empty at start)")
	bondsDir    = flag.String("bonds", "/var/lib/bluetooth", "where paired devices' keys are kept (root only)")
	inputPath   = flag.String("input", "/dev/area/core.servers.display.input", "the desktop's input area, for a Bluetooth mouse's movement")
	peerRandom  = flag.Bool("random", false, "with -services: the address is a random one, not a public one")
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
	task, err := taskFrom(*listenFor, *peer, *peerRandom)
	if err != nil {
		fmt.Fprintln(os.Stderr, "bluetoothd:", err)
		flag.Usage()
		os.Exit(1)
	}
	ctx, stop := signal.NotifyContext(context.Background(), os.Interrupt, syscall.SIGTERM)
	defer stop()
	if err := run(ctx, *device, *firmwareDir, task); err != nil {
		fmt.Fprintln(os.Stderr, "bluetoothd:", err)
		stop()
		os.Exit(1) //nolint:gocritic // stop is called above; the deferred one is for the other path
	}
}

// run opens the device, readies the controller, and then does the one
// thing asked for, or holds the controller until told to stop.
func run(ctx context.Context, device, firmwareDir string, t task) error {
	dev, err := openDevice(device)
	if err != nil {
		return err
	}
	defer func() { _ = dev.Close() }()
	logger := log.New(os.Stderr, "bluetoothd: ", log.LstdFlags)
	c := newController(dev, dirFirmware{dir: firmwareDir}, logger)
	id, err := c.bringUp(ctx)
	if err != nil {
		return err
	}
	logger.Printf("ready: Bluetooth HCI version %d, maker %04x, address %02x:%02x:%02x:..:..:..%s", id.Version.HCIVersion,
		id.Version.Manufacturer, id.Address[5], id.Address[4], id.Address[3], patchedNote(id))
	switch {
	case t.listenFor != 0:
		return listenOnce(ctx, c, logger, t.listenFor)
	case t.connect:
		return listServices(ctx, c, logger, t)
	}
	return serve(ctx, c, id, logger)
}

// serve runs the service proper: the search for devices, the status for the
// desktop and the desktop's commands, until told to stop.
func serve(ctx context.Context, c *controller, id identity, logger Logger) error {
	commands, err := newSpool(*commandPath)
	if err != nil {
		return err
	}
	out := fileStatus{path: *statusPath}
	defer func() { _ = out.Write(btstate.Status{}.Text()) }() // gone: the desktop's icon goes with it
	logger.Printf("serving: status in %s, commands from %s", *statusPath, *commandPath)
	s := newService(c, id, out, time.Now)
	s.bonds, s.random = dirBonds{dir: *bondsDir}, systemRandom{}
	if mover, err := inputarea.OpenMover(*inputPath); err == nil {
		defer func() { _ = mover.Close() }()
		s.pointer = mover
	} else {
		logger.Printf("no desktop pointer (%v): a mouse will be paired but not used", err)
	}
	return s.run(ctx, commands)
}

// listenOnce scans and inquires for a while and says what answered.
func listenOnce(ctx context.Context, c *controller, logger Logger, d time.Duration) error {
	h, err := c.listen(ctx, d)
	logger.Printf("heard in %s: %d low-energy advertisement(s) from %d device(s), %d classic device(s)", d, h.Advertisements,
		h.Advertisers, h.Classic)
	return err
}

// listServices connects to one device, says what it calls itself and which
// services it has, and ends the connection.
func listServices(ctx context.Context, c *controller, logger Logger, t task) error {
	l, err := c.connect(ctx, t.peer, t.peerKind)
	if err != nil {
		return err
	}
	logger.Printf("connected: asked every %d x 1.25 ms", l.conn.Interval)
	found, err := l.services(ctx)
	for _, s := range found {
		logger.Printf("service %s, handles %04x to %04x", s.Name, s.Start, s.End)
	}
	if err == nil {
		logger.Printf("%d service(s); it calls itself %q", len(found), l.name(ctx))
	}
	return errors.Join(err, l.close(context.WithoutCancel(ctx)))
}

// patchedNote says which chip was patched, for the log line.
func patchedNote(id identity) string {
	if id.Chip == "" {
		return ""
	}
	return ", a " + id.Chip + " with its patch loaded"
}
