package main

import (
	"context"
	"errors"
	"fmt"
	"io/fs"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/hci"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/rtlbt"
)

// answerWait is how long one command may take: the specification's own
// examples answer within a second, and a patch's piece takes far less.
const answerWait = 2 * time.Second

// controller is one Bluetooth controller behind a transport: it is asked
// things one at a time, and events that are not the answer go to `other`.
type controller struct {
	t     Transport
	fw    Firmware
	log   Logger
	wait  time.Duration   // how long one command may take
	pairs time.Duration   // how long a whole pairing may take
	other func(hci.Event) // what came while an answer was waited for; never nil
}

// newController is a controller that drops the events nobody asked for.
func newController(t Transport, fw Firmware, log Logger) *controller {
	return &controller{t: t, fw: fw, log: log, wait: answerWait, pairs: pairWait, other: dropEvent}
}

// dropEvent is what is done with an event nobody asked for while nothing listens.
func dropEvent(hci.Event) {
	// Nothing: an event without a taker is let go by.
}

// ask sends one command and waits for its answer: what the command
// returned, errNoAnswer after c.wait, or a refusedError.
func (c *controller) ask(ctx context.Context, op hci.Opcode, parameters []byte) ([]byte, error) {
	packet, err := hci.Command(op, parameters)
	if err != nil {
		return nil, err
	}
	if err = c.t.Send(packet); err != nil {
		return nil, fmt.Errorf("command %04x: %w", uint16(op), err)
	}
	ctx, cancel := context.WithTimeout(ctx, c.wait)
	defer cancel()
	for {
		answer, err := c.nextAnswer(ctx)
		if err != nil {
			return nil, fmt.Errorf("command %04x: %w", uint16(op), err)
		}
		if answer.Opcode != op {
			continue
		}
		if answer.Status != 0 {
			return nil, refusedError{op: op, status: answer.Status}
		}
		return answer.Return, nil
	}
}

// nextAnswer waits for the next event that answers a command; others are
// handed to c.other, and packets that are not events are let go by.
func (c *controller) nextAnswer(ctx context.Context) (hci.Answer, error) {
	for {
		event, err := c.nextEvent(ctx)
		if err != nil {
			return hci.Answer{}, err
		}
		if answer, ok := hci.AnswerOf(event); ok {
			return answer, nil
		}
		c.other(event)
	}
}

// nextPacket waits for the next packet of any kind; a deadline is errNoAnswer.
func (c *controller) nextPacket(ctx context.Context) ([]byte, error) {
	packet, err := c.t.Receive(ctx)
	if errors.Is(err, context.DeadlineExceeded) {
		return nil, errNoAnswer
	}
	return packet, err
}

// nextEvent waits for the next whole event; what is not one is let go by.
func (c *controller) nextEvent(ctx context.Context) (hci.Event, error) {
	for {
		packet, err := c.nextPacket(ctx)
		if err != nil {
			return hci.Event{}, err
		}
		if event, err := hci.ParseEvent(packet); err == nil {
			return event, nil
		}
	}
}

// version asks the controller who it is.
func (c *controller) version(ctx context.Context) (hci.LocalVersion, error) {
	ret, err := c.ask(ctx, hci.OpReadLocalVersion, nil)
	if err != nil {
		return hci.LocalVersion{}, err
	}
	return hci.ParseLocalVersion(ret)
}

// bringUp makes the controller ready from whatever state it is in: reset,
// its maker's patch loaded when it is a chip that needs one, and its
// identity read.
func (c *controller) bringUp(ctx context.Context) (identity, error) {
	var id identity
	if _, err := c.ask(ctx, hci.OpReset, nil); err != nil {
		return id, err
	}
	v, err := c.version(ctx)
	if err != nil {
		return id, err
	}
	if chip, ok := rtlbt.ChipFor(v); ok {
		if v, err = c.patch(ctx, chip); err != nil {
			return id, fmt.Errorf("%s: %w", chip.Name, err)
		}
		id.Chip = chip.Name
	}
	if err = c.wantEvents(ctx); err != nil {
		return id, err
	}
	ret, err := c.ask(ctx, hci.OpReadAddress, nil)
	if err != nil {
		return id, err
	}
	id.Version = v
	id.Address, err = hci.ParseAddress(ret)
	return id, err
}

var (
	everyEvent      = []byte{0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x3f}
	lowEnergyEvents = []byte{0x1f, 0, 0, 0, 0, 0, 0, 0} // connections made and updated, advertising reports, features, keys asked for
)

// wantEvents tells the controller which events to send. After a reset it
// sends no low-energy event at all (they travel inside one event that is
// off by default), so without this a connection is made and nobody is told.
func (c *controller) wantEvents(ctx context.Context) error {
	if _, err := c.ask(ctx, hci.OpSetEventMask, everyEvent); err != nil {
		return err
	}
	_, err := c.ask(ctx, hci.OpLESetEventMask, lowEnergyEvents)
	return err
}

// patch loads a Realtek chip's patch and resets it into the patched state:
// the version it reports afterwards.
func (c *controller) patch(ctx context.Context, chip rtlbt.Chip) (hci.LocalVersion, error) {
	data, err := c.patchFor(ctx, chip)
	if err != nil {
		return hci.LocalVersion{}, err
	}
	for _, piece := range rtlbt.Fragments(data) {
		if _, err = c.ask(ctx, rtlbt.OpDownload, piece); err != nil {
			return hci.LocalVersion{}, err
		}
	}
	v, err := c.version(ctx)
	if err != nil {
		return v, err
	}
	if _, still := rtlbt.ChipFor(v); still {
		return v, errStillInROM
	}
	c.log.Printf("%s: patch loaded, %d bytes; it reports revision %04x subversion %04x", chip.Name, len(data), v.HCIRevision, v.LMPSubversion)
	_, err = c.ask(ctx, hci.OpReset, nil)
	return v, err
}

// patchFor is what is to be sent to this chip: the patch its ROM version
// calls for out of the maker's file, then the configuration file when the
// board has one.
func (c *controller) patchFor(ctx context.Context, chip rtlbt.Chip) ([]byte, error) {
	rom, err := c.romVersion(ctx)
	if err != nil {
		return nil, err
	}
	file, err := c.fw.Read(chip.PatchFile)
	if err != nil {
		return nil, err
	}
	if project, err := rtlbt.ProjectOf(file); err != nil || project != chip.Project {
		return nil, errors.Join(rtlbt.ErrWrongProject, err)
	}
	patch, err := rtlbt.SelectPatch(file, rom)
	if err != nil {
		return nil, err
	}
	config, err := c.fw.Read(chip.ConfigFile)
	if err != nil && !errors.Is(err, fs.ErrNotExist) {
		return nil, err
	}
	return append(patch.Body, config...), nil
}

// romVersion asks a Realtek controller which version of its ROM it has.
func (c *controller) romVersion(ctx context.Context) (byte, error) {
	ret, err := c.ask(ctx, rtlbt.OpROMVersion, nil)
	if err != nil {
		return 0, err
	}
	if len(ret) < 1 {
		return 0, hci.ErrShort
	}
	return ret[0], nil
}
