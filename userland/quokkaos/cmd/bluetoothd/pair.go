package main

import (
	"context"
	"fmt"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/att"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/hci"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/l2cap"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/smp"
)

// pairWait is how long a whole pairing may take: the security manager's own
// limit between its steps is thirty seconds (Vol 3 Part H, 3.4).
const pairWait = 30 * time.Second

// pair pairs with the device at the other end of the link, without a
// passkey: the exchange of internal/smp, the link's encryption turned on
// with the short-term key it gives, and the device's keys taken once the
// link is encrypted. `us` is this controller's address; `random` is sixteen
// bytes fresh from the system, used for this pairing only. What comes back
// is what to keep so that the device connects again by itself.
func (l *link) pair(ctx context.Context, us smp.Party, random smp.Key) (smp.Bond, error) {
	them := smp.Party{Address: l.conn.Peer, AddressKind: l.conn.PeerKind}
	pairing, first := smp.Start(us, them, random)
	if err := l.send(l2cap.ChannelSecurity, first); err != nil {
		return smp.Bond{}, err
	}
	ctx, cancel := context.WithTimeout(ctx, l.c.pairs)
	defer cancel()
	for {
		step, err := l.pairingStep(ctx, pairing)
		if err != nil {
			return smp.Bond{}, fmt.Errorf("pairing: %w", err)
		}
		if step.Done {
			return step.Bond, nil
		}
	}
}

// pairingStep waits for the next thing that moves the pairing (a unit on
// the security channel, or the controller saying the link is encrypted) and
// does what it calls for.
func (l *link) pairingStep(ctx context.Context, pairing *smp.Pairing) (smp.Step, error) {
	for {
		packet, err := l.c.nextPacket(ctx)
		if err != nil {
			return smp.Step{}, err
		}
		if l.ended(packet) {
			return smp.Step{}, errDisconnected
		}
		if on, changed, err := l.encryptionChanged(packet); changed {
			return whenEncrypted(pairing, on, err)
		}
		if step, moved, err := l.securityUnit(ctx, pairing, packet); moved {
			return step, err
		}
	}
}

// whenEncrypted is the pairing's step once the controller has said whether the link is encrypted.
func whenEncrypted(pairing *smp.Pairing, on bool, err error) (smp.Step, error) {
	if err != nil || !on {
		return smp.Step{}, errNotEncrypted
	}
	return pairing.Encrypted(), nil
}

// securityUnit takes a packet of the link's data: a whole unit on the
// security channel moves the pairing (true); anything else the other
// device asks meanwhile is answered and the pairing waits on.
func (l *link) securityUnit(ctx context.Context, pairing *smp.Pairing, packet []byte) (smp.Step, bool, error) {
	frame, whole := l.frameOf(packet)
	if !whole {
		return smp.Step{}, false, nil
	}
	if frame.Channel != l2cap.ChannelSecurity {
		l.answerUnasked(frame)
		return smp.Step{}, false, nil
	}
	step, err := l.applyUnit(ctx, pairing, frame.Payload)
	return step, true, err
}

// encryptionChanged reads a packet as the controller's word about this
// link's encryption: whether it is that word at all, and what it says.
func (l *link) encryptionChanged(packet []byte) (on, changed bool, err error) {
	event, parseErr := hci.ParseEvent(packet)
	if parseErr != nil {
		return false, false, nil
	}
	handle, status, on, ok := hci.ParseEncryptionChange(event)
	if !ok || handle != l.conn.Handle {
		return false, false, nil
	}
	if status != 0 {
		return false, true, refusedError{op: hci.OpLEStartEncryption, status: status}
	}
	return on, true, nil
}

// frameOf takes a packet of this link's data into its assembler; a whole frame comes back when the packet completes one.
func (l *link) frameOf(packet []byte) (l2cap.Frame, bool) {
	data, err := hci.ParseData(packet)
	if err != nil || data.Handle != l.conn.Handle {
		return l2cap.Frame{}, false
	}
	frame, whole, _ := l.in.Feed(data.First, data.Payload)
	return frame, whole
}

// answerUnasked answers what the other device asks on the attribute channel while something else is going on.
func (l *link) answerUnasked(frame l2cap.Frame) {
	if frame.Channel != l2cap.ChannelAttribute {
		return
	}
	if reply := att.AnswerWithNothingToServe(frame.Payload); reply != nil {
		_ = l.send(l2cap.ChannelAttribute, reply)
	}
}

// applyUnit gives one security unit to the pairing and does what it says:
// units sent back, and the link's encryption started when the key is ready.
// A unit that ends the pairing is an error; what the pairing wants said to
// the other device about it is still sent.
func (l *link) applyUnit(ctx context.Context, pairing *smp.Pairing, unit []byte) (smp.Step, error) {
	step, err := pairing.Handle(unit)
	for _, reply := range step.Send {
		if sendErr := l.send(l2cap.ChannelSecurity, reply); sendErr != nil && err == nil {
			err = sendErr
		}
	}
	if err != nil {
		return step, err
	}
	if step.Encrypt {
		_, err = l.c.ask(ctx, hci.OpLEStartEncryption, hci.LEStartEncryption(l.conn.Handle, [8]byte{}, 0, step.ShortTermKey))
	}
	return step, err
}
