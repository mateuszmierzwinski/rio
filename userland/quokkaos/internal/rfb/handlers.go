package rfb

import (
	"context"
	"encoding/binary"
	"io"
	"time"
)

// The client-to-server message types (RFC 6143 §7.5).
const (
	msgSetPixelFormat  = 0
	msgSetEncodings    = 2
	msgUpdateRequest   = 3
	msgKeyEvent        = 4
	msgPointerEvent    = 5
	msgClientCutText   = 6
	keyEventBytes      = 7
	pointerEventBytes  = 5
	updateRequestBytes = 9
)

// messageHandlers is the dispatch map, one handler per message type. Key
// and pointer events reach the session's InputSink, or are dropped when it
// has none (view-only, the default).
var messageHandlers = map[byte]messageHandler{
	msgSetPixelFormat: setPixelFormatHandler{},
	msgSetEncodings:   setEncodingsHandler{},
	msgUpdateRequest:  updateRequestHandler{},
	msgKeyEvent:       keyEventHandler{},
	msgPointerEvent:   pointerEventHandler{},
	msgClientCutText:  cutTextHandler{},
}

// keyEventHandler reads KeyEvent (down-flag, 2 bytes padding, keysym).
type keyEventHandler struct{}

func (keyEventHandler) handle(_ context.Context, s *session) error {
	b := make([]byte, keyEventBytes)
	if _, err := io.ReadFull(s.r, b); err != nil {
		return err
	}
	if s.input != nil {
		s.input.Key(binary.BigEndian.Uint32(b[3:]), b[0] != 0)
	}
	return nil
}

// pointerEventHandler reads PointerEvent (button-mask, x, y).
type pointerEventHandler struct{}

func (pointerEventHandler) handle(_ context.Context, s *session) error {
	b := make([]byte, pointerEventBytes)
	if _, err := io.ReadFull(s.r, b); err != nil {
		return err
	}
	if s.input != nil {
		s.input.Pointer(int(binary.BigEndian.Uint16(b[1:])), int(binary.BigEndian.Uint16(b[3:])), b[0])
	}
	return nil
}

type setPixelFormatHandler struct{}

// handle adopts a format the server can produce, or ends the session.
func (setPixelFormatHandler) handle(_ context.Context, s *session) error {
	b := make([]byte, 3+pixelFormatBytes)
	if _, err := io.ReadFull(s.r, b); err != nil {
		return err
	}
	pf := parsePixelFormat(b[3:])
	if err := validPixelFormat(pf); err != nil {
		return err
	}
	s.pf = pf
	return nil
}

type setEncodingsHandler struct{}

// handle reads the list and keeps raw, which every client accepts; a
// list longer than the limit ends the session before it is read.
func (setEncodingsHandler) handle(_ context.Context, s *session) error {
	b := make([]byte, 3)
	if _, err := io.ReadFull(s.r, b); err != nil {
		return err
	}
	n := binary.BigEndian.Uint16(b[1:])
	if n > s.limits.MaxEncodings {
		return ErrTooLarge
	}
	return skip(s, int64(n)*4)
}

type updateRequestHandler struct{}

// handle answers a FramebufferUpdateRequest: the whole rectangle when
// not incremental, else the tiles that changed — waiting, a frame period
// at a time, until some have.
func (updateRequestHandler) handle(ctx context.Context, s *session) error {
	b := make([]byte, updateRequestBytes)
	if _, err := io.ReadFull(s.r, b); err != nil {
		return err
	}
	r := clampRect(Rect{X: int(binary.BigEndian.Uint16(b[1:])), Y: int(binary.BigEndian.Uint16(b[3:])),
		W: int(binary.BigEndian.Uint16(b[5:])), H: int(binary.BigEndian.Uint16(b[7:]))},
		s.last.Width, s.last.Height)
	frame, rects, err := s.nextUpdate(ctx, r, b[0] != 0 && s.sent)
	if err != nil {
		return err
	}
	s.last, s.sent = frame, true
	return writeUpdate(s.conn, frame, rects, s.pf)
}

// nextUpdate is the frame to send and the rectangles of it that go.
func (s *session) nextUpdate(ctx context.Context, r Rect, incremental bool) (Frame, []Rect, error) {
	for {
		frame, err := s.source.Snapshot()
		if err != nil || frame.Width != s.last.Width || frame.Height != s.last.Height {
			return Frame{}, nil, firstError(err, ErrPixelFormat)
		}
		if !incremental {
			return frame, nonEmpty(r), nil
		}
		if rects := changedTiles(s.last, frame, r, tileSize); len(rects) > 0 {
			return frame, rects, nil
		}
		if err := sleepCtx(ctx, s.limits.FrameEvery); err != nil {
			return Frame{}, nil, err
		}
	}
}

type cutTextHandler struct{}

// handle drops the client's clipboard, refusing one past the limit before
// reading it — the length is the client's word, and believing it is the
// LibVNCServer CVE-2018-7225 class.
func (cutTextHandler) handle(_ context.Context, s *session) error {
	b := make([]byte, 7)
	if _, err := io.ReadFull(s.r, b); err != nil {
		return err
	}
	n := binary.BigEndian.Uint32(b[3:])
	if n > s.limits.MaxCutText {
		return ErrTooLarge
	}
	return skip(s, int64(n))
}

func skip(s *session, n int64) error {
	_, err := io.CopyN(io.Discard, s.r, n)
	return err
}

func nonEmpty(r Rect) []Rect {
	if r.W == 0 || r.H == 0 {
		return nil
	}
	return []Rect{r}
}

func firstError(err, otherwise error) error {
	if err != nil {
		return err
	}
	return otherwise
}

// sleepCtx waits `d`, or less if the context ends first.
func sleepCtx(ctx context.Context, d time.Duration) error {
	t := time.NewTimer(d)
	defer t.Stop()
	select {
	case <-ctx.Done():
		return ctx.Err()
	case <-t.C:
		return nil
	}
}
