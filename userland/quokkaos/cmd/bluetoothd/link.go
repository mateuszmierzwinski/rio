package main

import (
	"context"
	"encoding/binary"
	"errors"
	"fmt"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/att"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/hci"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/l2cap"
)

const (
	// connectWait is how long a device is given to be heard and connected to.
	connectWait = 10 * time.Second
	// mostServiceAsks bounds a discovery: each ask must move forward, and no device has this many answers' worth.
	mostServiceAsks = 64
)

// attChannel is the channel attribute units travel on.
const attChannel = l2cap.ChannelAttribute

// link is one low-energy connection: frames go out cut to the controller's
// packet size and come back put together, one request at a time.
type link struct {
	c    *controller
	gone bool // the controller said the link is over
	conn hci.Connection
	room hci.BufferSize
	in   l2cap.Assembler
}

// connect makes a link to one device. The controller is asked how much data
// it takes first, since every frame is cut to that. A device that is not
// heard within connectWait: the attempt is called off.
func (c *controller) connect(ctx context.Context, peer hci.Address, peerKind byte) (*link, error) {
	ret, err := c.ask(ctx, hci.OpLEReadBufferSize, nil)
	if err != nil {
		return nil, err
	}
	room, err := hci.ParseLEBufferSize(ret)
	if err != nil {
		return nil, err
	}
	if _, err = c.ask(ctx, hci.OpLECreateConnection, hci.LECreateConnection(peer, peerKind)); err != nil {
		return nil, err
	}
	conn, err := c.awaitConnection(ctx)
	if err != nil {
		_, _ = c.ask(context.WithoutCancel(ctx), hci.OpLECancelConnection, nil)
		return nil, fmt.Errorf("connecting: %w", err)
	}
	return &link{c: c, conn: conn, room: room}, nil
}

// awaitConnection waits for the controller to say the connection is made, or was not.
func (c *controller) awaitConnection(ctx context.Context) (hci.Connection, error) {
	ctx, cancel := context.WithTimeout(ctx, connectWait)
	defer cancel()
	for {
		event, err := c.nextEvent(ctx)
		if err != nil {
			return hci.Connection{}, err
		}
		conn, status, ok := hci.ParseLEConnection(event)
		if ok && status != 0 {
			return hci.Connection{}, notConnectedError{status: status}
		}
		if ok {
			return conn, nil
		}
	}
}

// send puts one frame on a channel of the link, cut to the controller's packets.
func (l *link) send(channel uint16, payload []byte) error {
	frame, err := l2cap.Encode(channel, payload)
	if err != nil {
		return err
	}
	pieces := l2cap.Pieces(frame, int(l.room.PacketBytes))
	if len(pieces) > int(l.room.Packets) {
		return errTooManyPieces
	}
	for i, piece := range pieces {
		packet, err := hci.DataPacket(hci.Data{Handle: l.conn.Handle, First: i == 0, Payload: piece})
		if err != nil {
			return err
		}
		if err = l.c.t.Send(packet); err != nil {
			return err
		}
	}
	return nil
}

// nextFrame waits for the next whole frame the other device sends on this
// link; errDisconnected when the link ends first.
func (l *link) nextFrame(ctx context.Context) (l2cap.Frame, error) {
	for {
		packet, err := l.c.nextPacket(ctx)
		if err != nil {
			return l2cap.Frame{}, err
		}
		if l.ended(packet) {
			return l2cap.Frame{}, errDisconnected
		}
		if frame, whole := l.frameOf(packet); whole {
			return frame, nil
		}
	}
}

// ended says whether a packet is the controller's word that this link is over.
func (l *link) ended(packet []byte) bool {
	event, err := hci.ParseEvent(packet)
	if err != nil {
		return false
	}
	handle, _, ok := hci.ParseDisconnection(event)
	l.gone = l.gone || (ok && handle == l.conn.Handle)
	return ok && handle == l.conn.Handle
}

// request sends one attribute request and waits for its answer: the unit
// whose first byte is `answer`, or the server's refusal of this request (an
// att.Refusal). What the other device asks of us meanwhile is answered:
// this side has nothing to serve.
func (l *link) request(ctx context.Context, pdu []byte, answer byte) ([]byte, error) {
	if err := l.send(l2cap.ChannelAttribute, pdu); err != nil {
		return nil, err
	}
	ctx, cancel := context.WithTimeout(ctx, l.c.wait)
	defer cancel()
	for {
		frame, err := l.nextFrame(ctx)
		if err != nil {
			return nil, err
		}
		if frame.Channel != l2cap.ChannelAttribute || len(frame.Payload) == 0 {
			continue
		}
		if refusal, ok := att.ParseRefusal(frame.Payload); ok && refusal.Request == pdu[0] {
			return nil, refusal
		}
		if frame.Payload[0] == answer {
			return frame.Payload, nil
		}
		if reply := att.AnswerWithNothingToServe(frame.Payload); reply != nil {
			_ = l.send(l2cap.ChannelAttribute, reply)
		}
	}
}

// services lists the device's primary services: asked for from the first
// handle on, each answer moving the search past the last service it named,
// until the device says there are no more.
func (l *link) services(ctx context.Context) ([]att.Service, error) {
	var all []att.Service
	start := uint16(1)
	for range mostServiceAsks {
		pdu, err := l.request(ctx, att.PrimaryServicesRequest(start), att.OpReadByGroupResponse)
		var refusal att.Refusal
		if errors.As(err, &refusal) && refusal.Code == att.CodeAttributeNotFound {
			return all, nil
		}
		if err != nil {
			return all, err
		}
		found, err := att.ParseServices(pdu)
		if err != nil || found[len(found)-1].End < start {
			return all, errors.Join(att.ErrMalformed, err)
		}
		all = append(all, found...)
		if start = found[len(found)-1].End + 1; start == 0 {
			return all, nil // the last service ran to the last handle
		}
	}
	return all, errEndlessList
}

// name reads the device's own name for itself, or "" when it gives none.
func (l *link) name(ctx context.Context) string {
	pdu, err := l.request(ctx, att.ReadByTypeRequest(1, att.LastHandle, att.TypeDeviceName), att.OpReadByTypeResponse)
	if err != nil {
		return ""
	}
	found, err := att.ParseAttributes(pdu)
	if err != nil {
		return ""
	}
	return string(found[0].Value)
}

// close ends the link and waits for the controller to say it is over.
func (l *link) close(ctx context.Context) error {
	if l.gone {
		return nil // it ended by itself: nothing to end
	}
	handle := append(binary.LittleEndian.AppendUint16(nil, l.conn.Handle), hci.ReasonUserEnded)
	if _, err := l.c.ask(ctx, hci.OpDisconnect, handle); err != nil {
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
			return nil
		}
	}
}
