package main

import (
	"context"
	"errors"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/att"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/hci"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/hidmap"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/smp"
)

const (
	// mostCharacteristicAsks bounds the reading of one service's characteristics: each ask must move forward.
	mostCharacteristicAsks = 32
	mostLongReads          = 256 // reads of one long value: a report map is a few hundred bytes, 22 a read
	protocolBoot           = 0
	protocolReport         = 1
	reportInput            = 1 // a report reference's kind: what the device sends
)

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

// mouseSource is where a mouse's reports come from and how they are read.
type mouseSource struct {
	handle uint16        // the attribute whose notices are the reports
	layout *hidmap.Mouse // nil: the boot protocol's three or four bytes
}

// startMouse readies a connected, encrypted mouse: its human-interface
// service found, and its reports' notices turned on. The boot protocol is
// taken when the mouse offers it (three bytes a report: buttons and
// movement, which needs no reading of the device's own report format);
// a mouse that does not is read through its own report map.
func (l *link) startMouse(ctx context.Context) (mouseSource, error) {
	services, err := l.services(ctx)
	if err != nil {
		return mouseSource{}, err
	}
	start, end, ok := hidRange(services)
	if !ok {
		return mouseSource{}, errNoMouse
	}
	found, err := l.characteristics(ctx, start, end)
	if err != nil {
		return mouseSource{}, err
	}
	report, mode, reportEnd, ok := bootMouseOf(found, end)
	if !ok {
		return l.startReportMouse(ctx, found, end)
	}
	if mode != 0 {
		if err = l.send(attChannel, att.WriteCommand(mode, []byte{protocolBoot})); err != nil {
			return mouseSource{}, err
		}
	}
	return mouseSource{handle: report.Value}, l.turnNoticesOn(ctx, report.Value, reportEnd)
}

// turnNoticesOn finds a characteristic's notify switch and turns it on.
func (l *link) turnNoticesOn(ctx context.Context, value, end uint16) error {
	cccd, err := l.notifySwitch(ctx, value, end)
	if err != nil {
		return err
	}
	_, err = l.request(ctx, att.WriteRequest(cccd, att.NotifyOn()), att.OpWriteResponse)
	return err
}

// readLong reads an attribute's whole value, in as many answers as it takes: each read asks from where the
// last one ended, until one comes back empty or the device says there is no more.
func (l *link) readLong(ctx context.Context, handle uint16) ([]byte, error) {
	pdu, err := l.request(ctx, att.ReadRequest(handle), att.OpReadResponse)
	if err != nil {
		return nil, err
	}
	value, err := att.ParseRead(pdu)
	for asks := 0; err == nil && asks < mostLongReads && len(value) < hidmap.MaxMapBytes; asks++ {
		pdu, askErr := l.request(ctx, att.ReadBlobRequest(handle, uint16(len(value))), att.OpReadBlobResponse) // #nosec G115 -- below MaxMapBytes
		var refusal att.Refusal
		if errors.As(askErr, &refusal) {
			return value, nil // no more of it
		}
		if askErr != nil {
			return nil, askErr
		}
		more, _ := att.ParseRead(pdu)
		if len(more) == 0 {
			return value, nil
		}
		value = append(value, more...)
	}
	return value, err
}

// reportNumbered finds, among a service's characteristics, the input report of this number that sends
// notices: its value's handle and where its own attributes end. A mouse that names no number (0) is
// given the first input report.
func (l *link) reportNumbered(ctx context.Context, found []att.Characteristic, serviceEnd uint16, id byte) (uint16, uint16, error) {
	for i, c := range found {
		end := serviceEnd
		if i+1 < len(found) {
			end = found[i+1].Declared - 1
		}
		if !c.Name.Is(att.NameReport) || c.Properties&att.PropertyNotify == 0 || c.Value >= end {
			continue
		}
		number, kind, err := l.reportReference(ctx, c.Value, end)
		if err == nil && kind == reportInput && (id == 0 || number == id) {
			return c.Value, end, nil
		}
	}
	return 0, 0, errNoMouse
}

// reportReference reads which report a characteristic is: its number and its kind.
func (l *link) reportReference(ctx context.Context, value, end uint16) (number, kind byte, err error) {
	pdu, err := l.request(ctx, att.FindInfoRequest(value+1, end), att.OpFindInfoResponse)
	if err != nil {
		return 0, 0, err
	}
	described, err := att.ParseFindInfo(pdu)
	if err != nil {
		return 0, 0, err
	}
	for _, d := range described {
		if !d.Type.Is(att.TypeReportReference) {
			continue
		}
		pdu, err := l.request(ctx, att.ReadRequest(d.Handle), att.OpReadResponse)
		if err != nil {
			return 0, 0, err
		}
		if reference, _ := att.ParseRead(pdu); len(reference) >= 2 {
			return reference[0], reference[1], nil
		}
	}
	return 0, 0, errNoMouse
}

// startReportMouse readies a mouse that has no boot-protocol report: its report map is read for where
// the buttons and the movement lie, the report that carries them is found, and its notices turned on.
func (l *link) startReportMouse(ctx context.Context, found []att.Characteristic, serviceEnd uint16) (mouseSource, error) {
	var reportMap, mode uint16
	for _, c := range found {
		if c.Name.Is(att.NameReportMap) {
			reportMap = c.Value
		}
		if c.Name.Is(att.NameProtocolMode) {
			mode = c.Value
		}
	}
	if reportMap == 0 {
		return mouseSource{}, errNoMouse
	}
	described, err := l.readLong(ctx, reportMap)
	if err != nil {
		return mouseSource{}, err
	}
	layout, err := hidmap.FindMouse(described)
	if err != nil {
		return mouseSource{}, errors.Join(errNoMouse, err)
	}
	value, end, err := l.reportNumbered(ctx, found, serviceEnd, layout.ReportID)
	if err != nil {
		return mouseSource{}, err
	}
	if mode != 0 {
		_ = l.send(attChannel, att.WriteCommand(mode, []byte{protocolReport}))
	}
	return mouseSource{handle: value, layout: &layout}, l.turnNoticesOn(ctx, value, end)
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
func (l *link) followMouse(ctx context.Context, from mouseSource, to Pointer, stop func() bool) error {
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
func (l *link) handMotion(channel uint16, payload []byte, from mouseSource, to Pointer) {
	if channel != attChannel {
		return
	}
	notice, ok := att.ParseNotice(payload)
	if !ok || notice.Handle != from.handle {
		if reply := att.AnswerWithNothingToServe(payload); reply != nil {
			_ = l.send(attChannel, reply)
		}
		return
	}
	if from.layout != nil {
		if m, ok := from.layout.Read(notice.Value); ok {
			to.Motion(m.DX, m.DY, m.Buttons, m.Wheel)
		}
		return
	}
	if buttons, dx, dy, wheel, ok := motionOf(notice.Value); ok {
		to.Motion(dx, dy, buttons, wheel)
	}
}
