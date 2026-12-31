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
	// searchFor is how long a search a person asked for is said to be going on.
	searchFor = 10 * time.Second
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
	pointer Pointer                   // the desktop's pointer; nil: nowhere to move one
	source  CommandSource             // the desktop's commands, while the service runs
	pending *btstate.Command          // a command taken while a mouse was followed, still to be obeyed
	tried   map[hci.Address]time.Time // when each paired device was last gone to by itself
	now     func() time.Time
	id      identity
	enabled bool
	until   time.Time // a search a person asked for goes on until then
	note    string
	said    string // the status as last written: written again only when it changes
}

// newService is a service over a controller that was brought up as `id`.
func newService(c *controller, id identity, out StatusWriter, now func() time.Time) *service {
	return &service{c: c, table: btstate.NewTable(), out: out, now: now, id: id, bonds: noBonds{}, random: noRandom{},
		tried: map[hci.Address]time.Time{}}
}

// noBonds keeps nothing: a service made without a place for keys.
type noBonds struct{}

func (noBonds) Save(hci.Address, smp.Bond) error  { return errNoBondStore }
func (noBonds) Has(hci.Address) bool              { return false }
func (noBonds) Load(hci.Address) (smp.Bond, bool) { return smp.Bond{}, false }

// noRandom gives nothing: a service made without a random source pairs with nobody.
type noRandom struct{}

func (noRandom) Key() (smp.Key, error) { return smp.Key{}, errNoBondStore }

// run serves until ctx ends: scanning on from the start, one command taken
// between turns of listening. The radio is left quiet at the end.
func (s *service) run(ctx context.Context, commands CommandSource) error {
	if err := s.scan(ctx, true); err != nil {
		return err
	}
	s.enabled = true
	s.source = commands
	for ctx.Err() == nil {
		if cmd, waiting := s.nextCommand(); waiting {
			s.obey(ctx, cmd)
		}
		if err := s.hear(ctx); err != nil && ctx.Err() == nil {
			return err
		}
		s.takeUpPaired(ctx)
		s.publish()
	}
	return s.scan(context.WithoutCancel(ctx), false)
}

// scan turns the search for devices on or off. It rests while a device is
// connected to; whether Bluetooth is "on" is the person's switch, not this.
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
	status := btstate.Status{Present: true, Enabled: s.enabled, Searching: s.enabled && s.now().Before(s.until), Address: s.id.Address, Note: s.note}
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
// Switching Bluetooth on searches for devices, as asking for a search
// does (Matt, 2026-12-31).
func (s *service) obey(ctx context.Context, cmd btstate.Command) {
	var err error
	switch cmd.Verb {
	case btstate.VerbEnable, btstate.VerbSearch:
		err = s.search(ctx)
	case btstate.VerbDisable:
		s.enabled, s.until = false, time.Time{}
		err = s.scan(ctx, false)
	case btstate.VerbConnect:
		err = s.visit(ctx, cmd.Address)
	}
	if err != nil {
		s.note = fmt.Sprintf("%s: %v", cmd.Verb, err)
	}
}

// search looks for devices afresh: Bluetooth is on from here, the list
// begins again, the scan is started anew, and for searchFor the status
// says a search is going on.
func (s *service) search(ctx context.Context) error {
	s.enabled, s.note = true, ""
	s.table.Clear()
	if err := s.scan(ctx, false); err != nil {
		return err
	}
	s.until = s.now().Add(searchFor)
	return s.scan(ctx, true)
}

// retryAfter is how long the service leaves a paired device alone after going to it by itself.
const retryAfter = 5 * time.Second

// nextCommand is the next thing the desktop asked: one taken earlier and not yet obeyed first.
func (s *service) nextCommand() (btstate.Command, bool) {
	if s.pending != nil {
		cmd := *s.pending
		s.pending = nil
		return cmd, true
	}
	return s.source.Next()
}

// interrupted says whether the desktop asked for something while a device
// is in use; the command is kept for the loop to obey.
func (s *service) interrupted() bool {
	if s.pending != nil {
		return true
	}
	if cmd, waiting := s.source.Next(); waiting {
		s.pending = &cmd
	}
	return s.pending != nil
}

// takeUpPaired goes to a paired device that was just heard asking for a
// connection: **a paired device comes back by itself** (Matt, 2026-12-28:
// his mouse on another system does not). One device a turn, each left alone
// for retryAfter after a try so a device that refuses is not hammered.
func (s *service) takeUpPaired(ctx context.Context) {
	if !s.enabled || s.pending != nil {
		return
	}
	for _, d := range s.table.PairedSince(s.now().Add(-2 * hearFor)) {
		if last, tried := s.tried[d.Address]; tried && s.now().Sub(last) < retryAfter {
			continue
		}
		s.tried[d.Address] = s.now()
		if err := s.visit(ctx, d.Address); err != nil {
			s.note = fmt.Sprintf("%s: %v", d.Name, err)
		}
		return
	}
}

// visit connects to a device heard and uses it (see use). The search for
// devices rests meanwhile.
func (s *service) visit(ctx context.Context, address hci.Address) error {
	d, heard := s.table.Find(address)
	if !heard {
		return errNotHeard
	}
	if err := s.scan(ctx, false); err != nil {
		return err
	}
	defer func() { _ = s.scan(context.WithoutCancel(ctx), s.enabled) }()
	l, err := s.c.connect(ctx, address, d.AddressKind)
	if err != nil {
		return err
	}
	err = s.use(ctx, l, d)
	return errors.Join(err, l.close(context.WithoutCancel(ctx)))
}

// use makes the link secure (pairing with the device, or taking its kept
// keys up again), readies its mouse and hands its movement to the desktop
// until the device goes away or the desktop asks for something else.
func (s *service) use(ctx context.Context, l *link, d btstate.Device) error {
	if err := s.secure(ctx, l, d); err != nil {
		return err
	}
	if s.pointer == nil {
		return errNoPointer
	}
	from, err := l.startMouse(ctx)
	if err != nil {
		return err
	}
	s.table.MarkConnected(d.Address, true)
	s.note = d.Name + " is connected."
	s.publish()
	err = l.followMouse(ctx, from, s.pointer, s.interrupted)
	s.table.MarkConnected(d.Address, false)
	s.note = d.Name + " is no longer connected."
	return err
}

// secure pairs with the device on the link and keeps its keys, or, when
// its keys are kept already, turns the link's encryption on with them.
func (s *service) secure(ctx context.Context, l *link, d btstate.Device) error {
	if bond, kept := s.bonds.Load(d.Address); kept {
		return l.encrypt(ctx, bond)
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
	s.note = d.Name + ": paired."
	return nil
}
