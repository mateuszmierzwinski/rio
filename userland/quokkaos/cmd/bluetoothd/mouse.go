package main

import (
	"context"
	"errors"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/att"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/hci"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/smp"
)

// mostCharacteristicAsks bounds the reading of one service's characteristics: each ask must move forward.
const mostCharacteristicAsks = 32

// encrypt turns the link's encryption on with a kept bond's long-term key
// and waits for the controller to say it is on: how a paired device is
// taken up again without pairing.
func (l *link) encrypt(ctx context.Context, bond smp.Bond) error {
	parameters := hci.LEStartEncryption(l.conn.Handle, bond.Rand, bond.EDIV, bond.LongTermKey)
	if _, err := l.c.ask(ctx, hci.OpLEStartEncryption, parameters); err != nil {
		return err
	}
	ctx, cancel := context.WithTimeout(ctx, l.c.wait)
	defer cancel()
	for {
		packet, err := l.c.nextPacket(ctx)
		if err != nil {
			return err
		}
		if l.ended(packet) {
			return errDisconnected
		}
		if on, changed, err := l.encryptionChanged(packet); changed {
			if err != nil || !on {
				return errNotEncrypted
			}
			return nil
		}
	}
}

// characteristics lists the characteristics declared between two handles,
// asked for in as many answers as the device takes to give them.
func (l *link) characteristics(ctx context.Context, start, end uint16) ([]att.Characteristic, error) {
	var all []att.Characteristic
	for range mostCharacteristicAsks {
		pdu, err := l.request(ctx, att.CharacteristicsRequest(start, end), att.OpReadByTypeResponse)
		var refusal att.Refusal
		if errors.As(err, &refusal) && refusal.Code == att.CodeAttributeNotFound {
			return all, nil
		}
		if err != nil {
			return all, err
		}
		found, err := att.ParseCharacteristics(pdu)
		if err != nil || found[len(found)-1].Declared < start {
			return all, errors.Join(att.ErrMalformed, err)
		}
		all = append(all, found...)
		if start = found[len(found)-1].Declared + 1; start > end || start == 0 {
			return all, nil
		}
	}
	return all, errEndlessList
}

// notifySwitch finds the descriptor that turns a characteristic's notices
// on: among the attributes after its value, up to `end`.
func (l *link) notifySwitch(ctx context.Context, value, end uint16) (uint16, error) {
	if value >= end {
		return 0, errNoMouse
	}
	pdu, err := l.request(ctx, att.FindInfoRequest(value+1, end), att.OpFindInfoResponse)
	if err != nil {
		return 0, err
	}
	described, err := att.ParseFindInfo(pdu)
	if err != nil {
		return 0, err
	}
	for _, d := range described {
		if d.Type.Is(att.TypeNotifySwitch) {
			return d.Handle, nil
		}
	}
	return 0, errNoMouse
}

// hidRange is the handles of the device's human-interface service.
func hidRange(services []att.Service) (start, end uint16, ok bool) {
	for _, s := range services {
		if s.Name.Is(att.ServiceHID) {
			return s.Start, s.End, true
		}
	}
	return 0, 0, false
}

// bootMouseOf picks out of a service's characteristics the boot protocol's
// mouse report and the protocol switch, and where the report's own
// attributes end (the next characteristic's declaration, or the service's end).
func bootMouseOf(found []att.Characteristic, serviceEnd uint16) (report att.Characteristic, mode uint16, end uint16, ok bool) {
	end = serviceEnd
	for i, c := range found {
		if c.Name.Is(att.NameProtocolMode) {
			mode = c.Value
		}
		if c.Name.Is(att.NameBootMouse) && c.Properties&att.PropertyNotify != 0 {
			report, ok = c, true
			if i+1 < len(found) {
				end = found[i+1].Declared - 1
			}
		}
	}
	return report, mode, end, ok
}

// startMouse readies a connected, encrypted mouse: its human-interface
// service found, the boot protocol chosen (three bytes a report: buttons
// and movement, which needs no reading of the device's own report format),
// and the report's notices turned on. The handle its notices come from.
func (l *link) startMouse(ctx context.Context) (uint16, error) {
	services, err := l.services(ctx)
	if err != nil {
		return 0, err
	}
	start, end, ok := hidRange(services)
	if !ok {
		return 0, errNoMouse
	}
	found, err := l.characteristics(ctx, start, end)
	if err != nil {
		return 0, err
	}
	report, mode, reportEnd, ok := bootMouseOf(found, end)
	if !ok {
		return 0, errNoMouse
	}
	if mode != 0 {
		if err = l.send(attChannel, att.WriteCommand(mode, []byte{0})); err != nil {
			return 0, err
		}
	}
	cccd, err := l.notifySwitch(ctx, report.Value, reportEnd)
	if err != nil {
		return 0, err
	}
	_, err = l.request(ctx, att.WriteRequest(cccd, att.NotifyOn()), att.OpWriteResponse)
	return report.Value, err
}

// motionOf reads a boot-protocol mouse report: the buttons, how far it
// moved, and the wheel when the device adds a fourth byte for it. False
// for anything shorter than a report.
func motionOf(report []byte) (buttons uint8, dx, dy, wheel int, ok bool) {
	if len(report) < 3 {
		return 0, 0, 0, 0, false
	}
	if len(report) > 3 {
		wheel = int(int8(report[3])) // #nosec G115 -- a signed byte, as the report gives it
	}
	return report[0] & 0x07, int(int8(report[1])), int(int8(report[2])), wheel, true // #nosec G115 -- signed bytes, as the report gives them
}

// followMouse hands the mouse's reports to the desktop until the link
// ends, ctx ends, or `stop` says something else wants doing (looked at
// between reports, at least every hearFor). A link that ended is not an error.
func (l *link) followMouse(ctx context.Context, from uint16, to Pointer, stop func() bool) error {
	for ctx.Err() == nil && !stop() {
		turn, cancel := context.WithTimeout(ctx, hearFor)
		frame, err := l.nextFrame(turn)
		cancel()
		if errors.Is(err, errDisconnected) {
			return nil
		}
		if errors.Is(err, errNoAnswer) || errors.Is(err, context.Canceled) {
			continue
		}
		if err != nil {
			return err
		}
		l.handMotion(frame.Channel, frame.Payload, from, to)
	}
	return nil
}

// handMotion passes one frame on when it is the mouse's report; what else the device asks is answered.
func (l *link) handMotion(channel uint16, payload []byte, from uint16, to Pointer) {
	if channel != attChannel {
		return
	}
	notice, ok := att.ParseNotice(payload)
	if !ok || notice.Handle != from {
		if reply := att.AnswerWithNothingToServe(payload); reply != nil {
			_ = l.send(attChannel, reply)
		}
		return
	}
	if buttons, dx, dy, wheel, ok := motionOf(notice.Value); ok {
		to.Motion(dx, dy, buttons, wheel)
	}
}
