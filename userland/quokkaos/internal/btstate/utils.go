package btstate

import (
	"cmp"
	"fmt"
	"slices"
	"strings"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/hci"
)

// NewTable is an empty table.
func NewTable() *Table {
	return &Table{devices: map[hci.Address]*Device{}}
}

// Note takes one advertisement heard at `now`. A device already known keeps
// its name and kind when this advertisement gives none (names come in some
// advertisements and not others). A new device when the table is full takes
// the place of the one not heard for longest.
func (t *Table) Note(ad hci.Advertisement, now time.Time) {
	heard := hci.ParseHeard(ad.Data)
	d, known := t.devices[ad.Address]
	if !known {
		if len(t.devices) >= MostDevices {
			delete(t.devices, t.stalest())
		}
		d = &Device{Address: ad.Address}
		t.devices[ad.Address] = d
	}
	d.AddressKind, d.RSSI, d.Seen = ad.AddressKind, ad.RSSI, now
	if heard.Name != "" {
		d.Name = heard.Name
	}
	if heard.Appearance != 0 {
		d.Appearance = heard.Appearance
	}
}

// stalest is the address of the device not heard for longest.
func (t *Table) stalest() hci.Address {
	var oldest hci.Address
	var when time.Time
	for a, d := range t.devices {
		if when.IsZero() || d.Seen.Before(when) {
			oldest, when = a, d.Seen
		}
	}
	return oldest
}

// Forget drops every device not heard since `before`, except connected ones.
func (t *Table) Forget(before time.Time) {
	for a, d := range t.devices {
		if d.Seen.Before(before) && !d.Connected {
			delete(t.devices, a)
		}
	}
}

// Clear drops every device but the connected ones: a search begins the
// list again, so that what it then shows was heard just now.
func (t *Table) Clear() {
	for a, d := range t.devices {
		if !d.Connected {
			delete(t.devices, a)
		}
	}
}

// MarkPaired says whether a device's keys are kept, when it is in the table.
func (t *Table) MarkPaired(a hci.Address, paired bool) {
	if d, ok := t.devices[a]; ok {
		d.Paired = paired
	}
}

// MarkConnected says whether a device is in use now, when it is in the table.
func (t *Table) MarkConnected(a hci.Address, connected bool) {
	if d, ok := t.devices[a]; ok {
		d.Connected = connected
	}
}

// PairedSince is the paired devices heard at or after `since` that are not
// connected: the ones that are asking to be taken up again.
func (t *Table) PairedSince(since time.Time) []Device {
	var out []Device
	for _, d := range t.devices {
		if d.Paired && !d.Connected && !d.Seen.Before(since) {
			out = append(out, *d)
		}
	}
	slices.SortFunc(out, func(a, b Device) int { return slices.Compare(a.Address[:], b.Address[:]) })
	return out
}

// Find is the device with this address, if it was heard.
func (t *Table) Find(a hci.Address) (Device, bool) {
	d, ok := t.devices[a]
	if !ok {
		return Device{}, false
	}
	return *d, true
}

// Listed is the devices a person would look for, at most MostListed: those
// with a name, the nearest first; ties by address so the order holds still.
func (t *Table) Listed() []Device {
	out := make([]Device, 0, len(t.devices))
	for _, d := range t.devices {
		if d.Name != "" {
			out = append(out, *d)
		}
	}
	slices.SortFunc(out, func(a, b Device) int {
		return cmp.Or(cmp.Compare(b.RSSI, a.RSSI), slices.Compare(a.Address[:], b.Address[:]))
	})
	return out[:min(len(out), MostListed)]
}

// Text writes a status as the lines the desktop reads: "present", "enabled"
// and "address" each with one word after it, an optional "note" with the
// rest of its line, then a "device" line for each: its address, 0 or 1 for
// a random address, its kind as a number, its signal, a number whose first
// bit says connected and whose second says paired, and its name to the end
// of the line.
func (s Status) Text() string {
	var b strings.Builder
	fmt.Fprintf(&b, "present %d\nenabled %d\naddress %s\n", flag(s.Present), flag(s.Enabled), s.Address.Text())
	if s.Searching {
		b.WriteString("searching 1\n")
	}
	if s.Note != "" {
		fmt.Fprintf(&b, "note %s\n", oneLine(s.Note))
	}
	for _, d := range s.Devices {
		fmt.Fprintf(&b, "device %s %d %d %d %d %s\n", d.Address.Text(), d.AddressKind&1, d.Appearance, d.RSSI, flag(d.Connected)|flag(d.Paired)<<1, oneLine(d.Name))
	}
	return b.String()
}

func flag(on bool) int {
	if on {
		return 1
	}
	return 0
}

// oneLine keeps text on its line: whatever would end the line becomes a space.
func oneLine(text string) string {
	return strings.Map(func(r rune) rune {
		if r == '\n' || r == '\r' {
			return ' '
		}
		return r
	}, text)
}

// ParseCommand reads one line the desktop wrote: "enable", "disable", or
// "search", or "connect" and an address.
func ParseCommand(line string) (Command, error) {
	words := strings.Fields(line)
	switch {
	case len(words) == 1 && (words[0] == VerbEnable || words[0] == VerbDisable || words[0] == VerbSearch):
		return Command{Verb: words[0]}, nil
	case len(words) == 2 && words[0] == VerbConnect:
		a, err := hci.AddressFromText(words[1])
		if err != nil {
			return Command{}, ErrNotACommand
		}
		return Command{Verb: VerbConnect, Address: a}, nil
	}
	return Command{}, ErrNotACommand
}
