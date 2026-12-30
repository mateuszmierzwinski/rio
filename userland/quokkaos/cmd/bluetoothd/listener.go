package main

import (
	"context"
	"errors"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/hci"
)

var (
	passiveScan = []byte{0x00, 0x10, 0x00, 0x10, 0x00, 0x00, 0x00} // passive, 10 ms of every 10, our public address, anyone
	scanOn      = []byte{1, 0}                                     // every report, repeats too
	scanOff     = []byte{0, 0}
)

// tally counts what listening hears.
type tally struct {
	heard
	seen map[hci.Address]struct{}
}

// note counts one event: its advertising reports, or a classic device found.
func (t *tally) note(e hci.Event) {
	ads, _ := hci.ParseAdvertisements(e)
	for _, ad := range ads {
		t.Advertisements++
		t.seen[ad.Address] = struct{}{}
	}
	switch e.Code {
	case hci.EventInquiryResult, hci.EventInquiryResultRSSI, hci.EventExtendedInquiryResult:
		t.Classic++
	}
	t.Advertisers = len(t.seen)
}

// listen has the controller scan for low-energy advertisers and inquire for
// classic devices for `d`, and says what answered. The check that the radio
// hears at all: nothing is connected to.
func (c *controller) listen(ctx context.Context, d time.Duration) (heard, error) {
	t := &tally{seen: map[hci.Address]struct{}{}}
	c.other = t.note
	defer func() { c.other = dropEvent }()
	if err := c.startListening(ctx, d); err != nil {
		return t.heard, err
	}
	ctx, cancel := context.WithTimeout(ctx, d)
	defer cancel()
	for {
		event, err := c.nextEvent(ctx)
		if errors.Is(err, errNoAnswer) {
			break
		}
		if err != nil {
			return t.heard, err
		}
		t.note(event)
	}
	_, err := c.ask(context.WithoutCancel(ctx), hci.OpLESetScanEnable, scanOff)
	return t.heard, err
}

// startListening turns the scan and the inquiry on.
func (c *controller) startListening(ctx context.Context, d time.Duration) error {
	inquiry := []byte{0x33, 0x8b, 0x9e, inquiryUnits(d), 0} // the general inquiry code, then how long
	steps := []struct {
		op         hci.Opcode
		parameters []byte
	}{
		{hci.OpLESetScanParameters, passiveScan},
		{hci.OpLESetScanEnable, scanOn},
		{hci.OpInquiry, inquiry},
	}
	for _, s := range steps {
		if _, err := c.ask(ctx, s.op, s.parameters); err != nil {
			return err
		}
	}
	return nil
}

// inquiryUnits is how long an inquiry of `d` is in the command's units of
// 1.28 s: at least one, at most the 0x30 the command allows.
func inquiryUnits(d time.Duration) byte {
	units := min(max(d.Milliseconds()/1280+1, 1), 0x30)
	return byte(units) // #nosec G115 -- between 1 and 0x30 by the line above
}
