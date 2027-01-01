// Package adb speaks Android's debugger protocol far enough to connect
// (with the key a person allows on the device's screen) and to run a
// command (plan K10.4). The bytes travel through a Transport; nothing here
// knows USB.
package adb

import (
	"errors"
	"io"
)

// client is a Client over a Transport.
type client struct {
	link   Transport
	signer Signer
	notice io.Writer // told when the person has to allow the key
}

// NewClient gives the debugger at the other end of link. notice is told,
// in a line, when the device waits for its owner to allow this computer.
func NewClient(link Transport, signer Signer, notice io.Writer) Client {
	return &client{link: link, signer: signer, notice: notice}
}

// send sends a message: its header, then its payload as a transfer of its own.
func (c *client) send(m message) error {
	if err := c.link.Send(encodeHeader(m)); err != nil {
		return err
	}
	if len(m.Data) == 0 {
		return nil
	}
	return c.link.Send(m.Data)
}

// takeExactly takes n bytes, over as many transfers as they come in.
func (c *client) takeExactly(n int) ([]byte, error) {
	out := make([]byte, 0, n)
	for empty := 0; len(out) < n; {
		b, err := c.link.Take(n - len(out))
		if err != nil {
			return nil, err
		}
		if len(b) == 0 {
			if empty++; empty > 3 {
				return nil, ErrMessage
			}
		}
		out = append(out, b...)
	}
	return out, nil
}

// receive takes one message whole.
func (c *client) receive() (message, error) {
	head, err := c.takeExactly(headerBytes)
	if err != nil {
		return message{}, err
	}
	m, length, err := decodeHeader(head)
	if err != nil || length == 0 {
		return m, err
	}
	m.Data, err = c.takeExactly(int(length))
	return m, err
}

// receivePatiently is receive that waits on while the device is merely silent.
func (c *client) receivePatiently(waits int) (message, error) {
	for {
		m, err := c.receive()
		var quiet silent
		if err == nil || waits <= 0 || !errors.As(err, &quiet) || !quiet.Silent() {
			return m, err
		}
		waits--
	}
}

// prove answers a token: with a signature the first time, with the key
// itself the second (the device then asks its owner).
func (c *client) prove(token []byte, round int) error {
	if round == 0 {
		signature, err := c.signer.Sign(token)
		if err != nil {
			return err
		}
		return c.send(message{Command: cmdAUTH, Arg0: authSignature, Data: signature})
	}
	key, err := c.signer.PublicKey()
	if err != nil {
		return err
	}
	_, _ = io.WriteString(c.notice, "adb: allow USB debugging for this computer on the device's screen\n")
	return c.send(message{Command: cmdAUTH, Arg0: authPublicKey, Data: key})
}

// Connect makes the connection: the greeting, then the proof the device asks for.
func (c *client) Connect() (string, error) {
	if err := c.send(message{Command: cmdCNXN, Arg0: version, Arg1: maxData, Data: append([]byte(hostBanner), 0)}); err != nil {
		return "", err
	}
	for round := 0; round <= 2; {
		m, err := c.receivePatiently(waitsForATap)
		if err != nil {
			return "", err
		}
		switch {
		case m.Command == cmdCNXN:
			return printable(m.Data), nil
		case m.Command == cmdAUTH && m.Arg0 == authToken && len(m.Data) == tokenBytes && round < 2:
			if err := c.prove(m.Data, round); err != nil {
				return "", err
			}
			round++
		default:
			return "", ErrRefused
		}
	}
	return "", ErrRefused
}

// stream is one command's stream while it runs.
type stream struct {
	remote  uint32 // the device's number for it, once it opened
	written int
	out     io.Writer
}

// output writes a piece of the command's output and tells the device it was taken.
func (c *client) output(s *stream, m message) error {
	if s.written += len(m.Data); s.written > maxOutput {
		return ErrTooMuch
	}
	if _, err := s.out.Write(m.Data); err != nil {
		return err
	}
	return c.send(message{Command: cmdOKAY, Arg0: localStream, Arg1: m.Arg0})
}

// step takes one message of the stream; true when the stream is over.
func (c *client) step(s *stream, m message) (bool, error) {
	switch m.Command {
	case cmdOKAY:
		s.remote = m.Arg0
	case cmdWRTE:
		return false, c.output(s, m)
	case cmdCLSE:
		if s.remote == 0 && s.written == 0 {
			return true, ErrClosed
		}
		return true, c.send(message{Command: cmdCLSE, Arg0: localStream, Arg1: m.Arg0})
	}
	return false, nil
}

// Shell runs a command and copies its output to w until the device closes
// the stream.
func (c *client) Shell(command string, w io.Writer) error {
	if len(command)+7 > maxData {
		return ErrTooLong
	}
	if err := c.send(message{Command: cmdOPEN, Arg0: localStream, Data: append([]byte("shell:"+command), 0)}); err != nil {
		return err
	}
	s := &stream{out: w}
	for n := 0; n < maxMessages; n++ {
		m, err := c.receivePatiently(waitsForATap)
		if err != nil {
			return err
		}
		if m.Arg1 != localStream {
			continue // of a stream that is not ours
		}
		if over, err := c.step(s, m); over || err != nil {
			return err
		}
	}
	return ErrTooMuch
}
