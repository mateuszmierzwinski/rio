package main

import (
	"context"
	"errors"
	"fmt"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/btstate"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/hci"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/smp"
)

const (
	// hearFor is how long one turn of the service listens before it looks at its commands again.
	hearFor = 300 * time.Millisecond
	// forgetAfter is how long a device stays listed once it is no longer heard.
	forgetAfter = 30 * time.Second
)

var (
	activeScan = []byte{0x01, 0x60, 0x00, 0x30, 0x00, 0x00, 0x00} // asks each advertiser for its name; 30 ms of every 60
	everyTime  = []byte{1, 0}                                     // every report, so a device's signal and "last heard" stay true
)

// service is the Bluetooth service while it runs: it listens for devices,
// tells the desktop what it hears, and does what the desktop asks. One
// goroutine (run's caller) owns the controller and all of this.
type service struct {
	c       *controller
	table   *btstate.Table
	out     StatusWriter
	bonds   BondStore
	random  Random
	now     func() time.Time
	id      identity
	enabled bool
	note    string
	said    string // the status as last written: written again only when it changes
}

// newService is a service over a controller that was brought up as `id`.
func newService(c *controller, id identity, out StatusWriter, now func() time.Time) *service {
	return &service{c: c, table: btstate.NewTable(), out: out, now: now, id: id, bonds: noBonds{}, random: noRandom{}}
}

// noBonds keeps nothing: a service made without a place for keys.
type noBonds struct{}

func (noBonds) Save(hci.Address, smp.Bond) error { return errNoBondStore }
func (noBonds) Has(hci.Address) bool             { return false }

// noRandom gives nothing: a service made without a random source pairs with nobody.
type noRandom struct{}

func (noRandom) Key() (smp.Key, error) { return smp.Key{}, errNoBondStore }

// run serves until ctx ends: scanning on from the start, one command taken
// between turns of listening. The radio is left quiet at the end.
func (s *service) run(ctx context.Context, commands CommandSource) error {
	if err := s.scan(ctx, true); err != nil {
		return err
	}
	for ctx.Err() == nil {
		if cmd, waiting := commands.Next(); waiting {
			s.obey(ctx, cmd)
		}
		if err := s.hear(ctx); err != nil && ctx.Err() == nil {
			return err
		}
		s.publish()
	}
	return s.scan(context.WithoutCancel(ctx), false)
}

// scan turns the search for devices on or off, and with it "enabled".
func (s *service) scan(ctx context.Context, on bool) error {
	if on {
		if _, err := s.c.ask(ctx, hci.OpLESetScanParameters, activeScan); err != nil {
			return err
		}
	}
	state := scanOff
	if on {
		state = everyTime
	}
	_, err := s.c.ask(ctx, hci.OpLESetScanEnable, state)
	if err == nil {
		s.enabled = on
	}
	return err
}

// hear listens for one turn and takes what was advertised into the table.
// Silence is not an error.
func (s *service) hear(ctx context.Context) error {
	s.c.other = s.note1
	defer func() { s.c.other = dropEvent }()
	ctx, cancel := context.WithTimeout(ctx, hearFor)
	defer cancel()
	for {
		event, err := s.c.nextEvent(ctx)
		if errors.Is(err, errNoAnswer) || errors.Is(err, context.Canceled) {
			return nil
		}
		if err != nil {
			return err
		}
		s.note1(event)
	}
}

// note1 takes one event's advertisements into the table.
func (s *service) note1(e hci.Event) {
	ads, _ := hci.ParseAdvertisements(e)
	for _, ad := range ads {
		s.table.Note(ad, s.now())
		s.table.MarkPaired(ad.Address, s.bonds.Has(ad.Address))
	}
}

// publish writes the status when it differs from the one last written.
func (s *service) publish() {
	s.table.Forget(s.now().Add(-forgetAfter))
	status := btstate.Status{Present: true, Enabled: s.enabled, Address: s.id.Address, Note: s.note}
	if s.enabled {
		status.Devices = s.table.Listed()
	}
	text := status.Text()
	if text == s.said {
		return
	}
	if err := s.out.Write(text); err != nil {
		s.c.log.Printf("the status could not be written: %v", err)
		return
	}
	s.said = text
}

// obey does one thing the desktop asked. What came of it is the note.
func (s *service) obey(ctx context.Context, cmd btstate.Command) {
	var err error
	switch cmd.Verb {
	case btstate.VerbEnable:
		err = s.scan(ctx, true)
	case btstate.VerbDisable:
		err = s.scan(ctx, false)
	case btstate.VerbConnect:
		err = s.visit(ctx, cmd.Address)
	}
	if err != nil {
		s.note = fmt.Sprintf("%s: %v", cmd.Verb, err)
	}
}

// visit connects to a device heard, pairs with it when its keys are not
// kept yet, and lets it go again: what this stack can do with a device
// until using one (its services read, its input taken) is built. The search
// for devices rests meanwhile.
func (s *service) visit(ctx context.Context, address hci.Address) error {
	d, heard := s.table.Find(address)
	if !heard {
		return errNotHeard
	}
	if err := s.scan(ctx, false); err != nil {
		return err
	}
	defer func() { _ = s.scan(context.WithoutCancel(ctx), true) }()
	l, err := s.c.connect(ctx, address, d.AddressKind)
	if err != nil {
		return err
	}
	err = s.befriend(ctx, l, d)
	return errors.Join(err, l.close(context.WithoutCancel(ctx)))
}

// befriend pairs with the device on the link and keeps its keys, unless
// they are kept already; the note says which.
func (s *service) befriend(ctx context.Context, l *link, d btstate.Device) error {
	if s.bonds.Has(d.Address) {
		s.note = fmt.Sprintf("%s is paired already. Using it is not built yet.", d.Name)
		return nil
	}
	random, err := s.random.Key()
	if err != nil {
		return err
	}
	bond, err := l.pair(ctx, smp.Party{Address: s.id.Address}, random)
	if err != nil {
		return err
	}
	if err = s.bonds.Save(d.Address, bond); err != nil {
		return err
	}
	s.table.MarkPaired(d.Address, true)
	s.note = fmt.Sprintf("%s: paired. Using it is not built yet.", d.Name)
	return nil
}
