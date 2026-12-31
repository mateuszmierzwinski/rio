package main

import (
	"fmt"
	"log"
	"sort"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/aicboot"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/aicfmac"
)

const (
	confirmWithin = 4 * time.Second
	scanWithin    = 15 * time.Second
	keptMessages  = 256 // messages that came unasked and wait to be read
)

// messenger speaks to the running firmware: requests on the messages'
// endpoint, each waited for; what comes unasked is kept in order.
type messenger struct {
	dev    device
	kept   []aicboot.Reply
	frames [][]byte          // data frames that came, oldest first
	say    func(text string) // what the firmware writes of itself is handed here; nil: dropped
}

// take reads the device once and keeps every message in what came.
func (m *messenger) take(within time.Duration) error {
	p, err := m.dev.Read(within)
	if err != nil {
		return err
	}
	if p.kind == packetWent {
		return errNoAdapter
	}
	switch {
	case p.kind != packetBytes:
	case isFirmwareText(p.bytes):
		if m.say != nil {
			m.say(firmwareText(p.bytes))
		}
	case aicfmac.IsData(p.bytes):
		if len(m.frames) < keptMessages {
			m.frames = append(m.frames, p.bytes)
		}
	case len(m.kept) < keptMessages:
		m.kept = append(m.kept, aicboot.Replies(p.bytes)...)
	}
	return nil
}

// pull takes the first kept message with this id out of the kept ones.
func (m *messenger) pull(id uint16) (aicboot.Reply, bool) {
	for i, r := range m.kept {
		if r.ID == id {
			m.kept = append(m.kept[:i], m.kept[i+1:]...)
			return r, true
		}
	}
	return aicboot.Reply{}, false
}

func (m *messenger) Ask(request []byte, confirm uint16) ([]byte, error) {
	if err := m.dev.Write(toMessages, request); err != nil {
		return nil, err
	}
	for deadline := time.Now().Add(confirmWithin); ; {
		if r, ok := m.pull(confirm); ok {
			return r.Params, nil
		}
		if err := m.take(time.Until(deadline)); err != nil {
			return nil, fmt.Errorf("%w (waiting for message %04x)", err, confirm)
		}
	}
}

// Send and Receive make the messenger the link a chip is identified over
// (aicboot.Link): the running firmware answers the same memory reads.
func (m *messenger) Send(transfer []byte) error { return m.dev.Write(toMessages, transfer) }

func (m *messenger) Receive(within time.Duration) ([]byte, error) {
	for deadline := time.Now().Add(within); ; {
		p, err := m.dev.Read(time.Until(deadline))
		if err != nil || p.kind == packetBytes {
			return p.bytes, err
		}
	}
}

// chipFix gives the memory writes this chip wants before its firmware is
// brought up: for most none, for one revision the ROM's mending.
func chipFix(m *messenger, files aicboot.FileReader) ([][]byte, error) {
	chip, err := aicboot.NewUploader(m, files, realSleep{}).Identify()
	if err != nil || !aicboot.NeedsRomFix(chip) {
		return nil, err
	}
	fix, err := files.ReadFirmware(aicboot.RomFixName)
	if err != nil {
		return nil, err
	}
	return aicboot.RomFixRequests(fix)
}

// gather moves every kept scan result into heard: each network once, by
// its access point's address, as it was heard strongest.
func (m *messenger) gather(heard map[aicfmac.Address]aicfmac.Network) {
	for {
		r, ok := m.pull(aicfmac.MsgScanResult)
		if !ok {
			return
		}
		n, err := aicfmac.ScanResult(r.Params)
		if err == nil && (heard[n.BSSID].MHz == 0 || n.RSSI > heard[n.BSSID].RSSI) {
			heard[n.BSSID] = n
		}
	}
}

// scan asks for one scan and gathers what is heard until the firmware says
// it is done: each network once, by its access point's address, as it was
// heard strongest.
func scan(m *messenger, b aicfmac.Bringup) ([]aicfmac.Network, error) {
	request, confirm := aicfmac.ScanRequest(b)
	if _, err := m.Ask(request, confirm); err != nil {
		return nil, err
	}
	heard := map[aicfmac.Address]aicfmac.Network{}
	for deadline := time.Now().Add(scanWithin); time.Now().Before(deadline); {
		m.gather(heard)
		if _, done := m.pull(aicfmac.MsgScanDone); done {
			break
		}
		if err := m.take(time.Until(deadline)); err != nil {
			break
		}
	}
	return strongestFirst(heard), nil
}

func strongestFirst(heard map[aicfmac.Address]aicfmac.Network) []aicfmac.Network {
	out := make([]aicfmac.Network, 0, len(heard))
	for _, n := range heard {
		out = append(out, n)
	}
	sort.Slice(out, func(i, j int) bool {
		if out[i].RSSI != out[j].RSSI {
			return out[i].RSSI > out[j].RSSI
		}
		return string(out[i].BSSID[:]) < string(out[j].BSSID[:])
	})
	return out
}

// bringUp makes the running adapter a station.
func bringUp(dev device, files aicboot.FileReader, logger *log.Logger) (*messenger, aicfmac.Bringup, error) {
	m := &messenger{dev: dev}
	fix, err := chipFix(m, files)
	if err != nil {
		return nil, aicfmac.Bringup{}, fmt.Errorf("the chip's revision: %w", err)
	}
	b, err := aicfmac.BringUp(m, fix)
	if err != nil {
		return nil, b, fmt.Errorf("bringing the adapter up: %w", err)
	}
	logger.Printf("station ready: firmware %q, address %02x:%02x:%02x:..:..:.., 5 GHz %v", b.Firmware, b.Address[0], b.Address[1], b.Address[2], b.Has5G)
	return m, b, nil
}

// listNetworks says what the station hears, strongest first.
func listNetworks(m *messenger, b aicfmac.Bringup, logger *log.Logger) error {
	nets, err := scan(m, b)
	if err != nil {
		return fmt.Errorf("scanning: %w", err)
	}
	logger.Printf("%d networks heard", len(nets))
	for _, n := range nets {
		fmt.Printf("%4d dBm  ch %3d  %-10s  %s\n", n.RSSI, aicfmac.ChannelNumber(n.MHz), n.Security, displayName(n.SSID))
	}
	return nil
}
