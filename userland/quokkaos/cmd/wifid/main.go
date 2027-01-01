// wifid is the board's Wi-Fi: it uploads the adapter's firmware, brings it
// up as a station, and either says which networks it hears or joins one
// and carries the system's network over it, joining again when the link is lost. The beginning of RIO's own Wi-Fi (plan
// K10.6): the kernel carries USB transfers (/dev/wifi), everything else is
// here, written from the facts of the maker's driver and from the standard.
package main

import (
	"bufio"
	"context"
	"flag"
	"fmt"
	"log"
	"os"
	"os/signal"
	"strings"
	"syscall"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/aicboot"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/wpa"
)

var (
	devicePath  = flag.String("device", "/dev/wifi", "the adapter's device")
	firmwareDir = flag.String("firmware", "/lib/firmware/aic8800", "where the maker's firmware files are")
	keysDir     = flag.String("keys", "/var/lib/wifi", "where networks' keys are kept (root only)")
	password    = flag.String("password", "", "keep the key of the network of this name: its password is read from the standard input, and only the key it makes is kept")
	joinName    = flag.String("join", "", "join the network of this name (its key kept by -password before) and carry the system's network over it, joining again whenever the link is lost")
	keepAddress = flag.Bool("keep-address", false, "with -join: the computer's set address stays in force over Wi-Fi (the same network reached without the cable); without it the network is asked for an address")
	asService   = flag.Bool("service", false, "run as the system's service: the network to keep and whether the set address stays are read from -settings; with no network named there it listens for networks and waits")
	settingsAt  = flag.String("settings", "/etc/rio/wifi.conf", "with -service: the settings file (network=<name>, address=keep|dhcp, band=5|2.4, wifi=on|off, hotspot=on|off, hotspot_name=<name>, hotspot_channel=1..13), followed as it changes")
	statusDir   = flag.String("status", "/run/wifi", "with -service: the directory where the service's status is written, and where a file named scan asks for a fresh list")
	onlyBand    = flag.String("band", "", "with -join: join only on this band, 5 or 2.4 (any when not given)")
	off         = flag.Bool("off", false, "send the adapter back to where it waits for its firmware: its radio is then off")
	sharingAt   = flag.String("sharing", "/etc/rio/sharing.conf", "with -service: Internet sharing's settings, put in force anew when the adapter becomes an access point and when it stops being one (empty: not)")
	gateTold    = flag.String("gate-kernel", "/proc/net/portal", "with -sharing: where the kernel's gate for an open hotspot's welcome page is told")
	sharingTold = flag.String("sharing-kernel", "/proc/net/sharing", "with -sharing: where the kernel is told")
	hold        = flag.Duration("hold", 0, "with -join: leave after this long, the network back on the wired card (0: stay until stopped)")
)

func init() {
	flag.Usage = func() {
		fmt.Fprintf(os.Stderr, "Usage: %s [options]\n\n", os.Args[0])
		fmt.Fprintf(os.Stderr, "The Wi-Fi adapter: lists the networks it hears, or with -join carries the system's network over one.\n\nOptions:\n")
		flag.PrintDefaults()
	}
}

func main() {
	flag.Parse()
	if flag.NArg() != 0 {
		flag.Usage()
		os.Exit(1)
	}
	var err error
	if *password != "" {
		err = keepPassword(dirKeys{dir: *keysDir}, *password, bufio.NewReader(os.Stdin))
	} else {
		err = run(*devicePath, *firmwareDir)
	}
	if err != nil {
		fmt.Fprintln(os.Stderr, "wifid:", err)
		os.Exit(1)
	}
}

// keepPassword reads a network's password, one line, and keeps the key it
// makes with the network's name. The password itself is kept nowhere.
func keepPassword(keys keyStore, ssid string, in *bufio.Reader) error {
	line, _ := in.ReadString('\n')
	psk, err := wpa.PSK(strings.TrimRight(line, "\r\n"), ssid)
	if err != nil {
		return err
	}
	return keys.Save(ssid, psk)
}

func run(path, firmware string) error {
	dev, err := openDevice(path)
	if err != nil {
		return err
	}
	defer func() { _ = dev.Close() }()
	files, logger := dirFirmware{dir: firmware}, log.New(os.Stderr, "wifid: ", log.LstdFlags)
	if *off {
		return radioOff(dev, logger)
	}
	ctx, stop := signal.NotifyContext(context.Background(), os.Interrupt, syscall.SIGTERM)
	defer stop()
	var d desk = flagDesk{told: settings{network: *joinName, keepAddress: *keepAddress, only: parseBand(*onlyBand)}}
	if *asService {
		d = &fileDesk{settingsPath: *settingsAt, dir: *statusDir}
	} else if *joinName == "" {
		return listOnce(dev, files, logger)
	}
	s := &service{dev: dev, files: files, keys: dirKeys{dir: *keysDir}, random: systemRandom{}, sleep: realSleep{}, logger: logger,
		desk: d, hold: *hold, oneWish: !*asService}
	if *asService && *sharingAt != "" {
		files := sharingFiles{conf: *sharingAt, kernel: *sharingTold, gate: *gateTold, logger: logger}
		s.afterHotspot, s.gate = files.Apply, files.Gate
	}
	return s.serve(ctx)
}

// listOnce readies the adapter and says what it hears.
func listOnce(dev device, files aicboot.FileReader, logger *log.Logger) error {
	if err := startFirmware(dev, files, logger); err != nil {
		return err
	}
	m, b, err := bringUp(dev, files, logger)
	if err != nil {
		return err
	}
	return listNetworks(m, b, logger)
}
