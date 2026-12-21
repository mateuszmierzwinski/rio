package rfb

import (
	"context"
	"encoding/binary"
	"errors"
	"fmt"
	"io"
	"net"
	"reflect"
	"sync"
	"testing"
	"time"
)

// fakeScreen is a FrameSource whose frame a test can change.
type fakeScreen struct {
	mu    sync.Mutex // protects frame
	frame Frame
	err   error
}

func (f *fakeScreen) Snapshot() (Frame, error) {
	f.mu.Lock()
	defer f.mu.Unlock()
	pix := append([]byte(nil), f.frame.Pix...)
	return Frame{Width: f.frame.Width, Height: f.frame.Height, Stride: f.frame.Stride, Pix: pix}, f.err
}

func (f *fakeScreen) set(x, y int, v uint32) {
	f.mu.Lock()
	defer f.mu.Unlock()
	binary.LittleEndian.PutUint32(f.frame.Pix[y*f.frame.Stride+x*4:], v)
}

// fakeSecret is a Secret holding a fixed password, or failing.
type fakeSecret struct {
	password string
	err      error
}

func (s fakeSecret) Password() ([]byte, error) {
	return []byte(s.password), s.err
}

// started serves a 16x8 screen on a loopback port until the test ends.
func started(t *testing.T, secret Secret, limits Limits) (*fakeScreen, string) {
	t.Helper()
	return startedWith(t, secret, limits, nil)
}

// startedWith is started with an input sink (nil: view-only).
func startedWith(t *testing.T, secret Secret, limits Limits, input InputSink) (*fakeScreen, string) {
	t.Helper()
	screen := &fakeScreen{frame: frameOf(16, 8, 0)}
	l, err := net.Listen("tcp", "127.0.0.1:0")
	if err != nil {
		t.Fatal(err)
	}
	ctx, cancel := context.WithCancel(context.Background())
	done := make(chan struct{})
	go func() { // ends when the test's cleanup cancels ctx
		defer close(done)
		_ = NewInteractiveServer(screen, secret, "board", limits, input).Serve(ctx, l)
	}()
	t.Cleanup(func() { cancel(); <-done })
	return screen, l.Addr().String()
}

func testLimits() Limits {
	l := DefaultLimits
	l.HandshakeWithin = 2 * time.Second
	l.FrameEvery = 5 * time.Millisecond
	return l
}

// client is the test's side of a connection.
type client struct {
	t    *testing.T
	conn net.Conn
}

func dial(t *testing.T, addr string) *client {
	t.Helper()
	c, err := net.Dial("tcp", addr)
	if err != nil {
		t.Fatal(err)
	}
	_ = c.SetDeadline(time.Now().Add(5 * time.Second))
	t.Cleanup(func() { _ = c.Close() })
	return &client{t: t, conn: c}
}

func (c *client) read(n int) []byte {
	c.t.Helper()
	b := make([]byte, n)
	if _, err := io.ReadFull(c.conn, b); err != nil {
		c.t.Fatalf("read %d: %v", n, err)
	}
	return b
}

func (c *client) send(b ...byte) {
	c.t.Helper()
	if _, err := c.conn.Write(b); err != nil {
		c.t.Fatalf("write: %v", err)
	}
}

// upToSecurity exchanges versions and returns the offered types.
func (c *client) upToSecurity() []byte {
	if v := string(c.read(12)); v != protocolVersion {
		c.t.Fatalf("server version %q", v)
	}
	c.send([]byte(protocolVersion)...)
	n := c.read(1)[0]
	return c.read(int(n))
}

// login runs VNC authentication with `password`; the result word.
func (c *client) login(password string) uint32 {
	if types := c.upToSecurity(); len(types) != 1 || types[0] != securityVNCAuth {
		c.t.Fatalf("offered %v", types)
	}
	c.send(securityVNCAuth)
	c.send(answer(c.read(16), []byte(password))...)
	return binary.BigEndian.Uint32(c.read(4))
}

// initialised logs in and reads ServerInit; the screen's size.
func (c *client) initialised(password string) (int, int) {
	if r := c.login(password); r != securityResultOK {
		c.t.Fatalf("login refused: %d", r)
	}
	c.send(1)
	b := c.read(24)
	c.read(int(binary.BigEndian.Uint32(b[20:])))
	return int(binary.BigEndian.Uint16(b)), int(binary.BigEndian.Uint16(b[2:]))
}

// request asks for a rectangle; the rectangles of the update that answers.
func (c *client) request(incremental bool, r Rect, bpp int) []Rect {
	b := []byte{msgUpdateRequest, boolByte(incremental), 0, 0, 0, 0, 0, 0, 0, 0}
	for i, v := range []int{r.X, r.Y, r.W, r.H} {
		binary.BigEndian.PutUint16(b[2+2*i:], uint16(v))
	}
	c.send(b...)
	head := c.read(4)
	rects := make([]Rect, binary.BigEndian.Uint16(head[2:]))
	for i := range rects {
		h := c.read(12)
		rects[i] = Rect{X: int(binary.BigEndian.Uint16(h)), Y: int(binary.BigEndian.Uint16(h[2:])),
			W: int(binary.BigEndian.Uint16(h[4:])), H: int(binary.BigEndian.Uint16(h[6:]))}
		c.read(rects[i].W * rects[i].H * bpp / 8)
	}
	return rects
}

// closedByServer is true when the server ends the connection.
func (c *client) closedByServer() bool {
	_ = c.conn.SetReadDeadline(time.Now().Add(3 * time.Second))
	_, err := io.ReadAll(c.conn)
	return err == nil || errors.Is(err, net.ErrClosed) || !isTimeout(err)
}

func isTimeout(err error) bool {
	var ne net.Error
	return errors.As(err, &ne) && ne.Timeout()
}

func TestALoginAndAFullUpdate(t *testing.T) {
	_, addr := started(t, fakeSecret{password: "pw"}, testLimits())
	c := dial(t, addr)
	if w, h := c.initialised("pw"); w != 16 || h != 8 {
		t.Fatalf("screen %dx%d", w, h)
	}
	if got := c.request(false, Rect{W: 16, H: 8}, 32); len(got) != 1 || got[0] != (Rect{W: 16, H: 8}) {
		t.Fatalf("full update %+v", got)
	}
}

func TestAnIncrementalUpdateCarriesOnlyTheChange(t *testing.T) {
	screen, addr := started(t, fakeSecret{password: "pw"}, testLimits())
	c := dial(t, addr)
	c.initialised("pw")
	c.request(false, Rect{W: 16, H: 8}, 32)
	go func() { time.Sleep(20 * time.Millisecond); screen.set(3, 4, 0xffffff) }() // ends after one write
	if got := c.request(true, Rect{W: 16, H: 8}, 32); len(got) != 1 || got[0] != (Rect{W: 16, H: 8}) {
		t.Fatalf("incremental update %+v (one 64-pixel tile covers the screen)", got)
	}
}

func TestAClientFormatIsHonoured(t *testing.T) {
	_, addr := started(t, fakeSecret{password: "pw"}, testLimits())
	c := dial(t, addr)
	c.initialised("pw")
	pf := PixelFormat{BitsPerPixel: 16, Depth: 16, TrueColour: true, RedMax: 31, GreenMax: 63,
		BlueMax: 31, RedShift: 11, GreenShift: 5}
	c.send(append([]byte{msgSetPixelFormat, 0, 0, 0}, encodePixelFormat(pf)...)...)
	if got := c.request(false, Rect{W: 4, H: 2}, 16); len(got) != 1 {
		t.Fatalf("16-bit update %+v", got)
	}
}

func TestInputIsReadAndIgnored(t *testing.T) {
	_, addr := started(t, fakeSecret{password: "pw"}, testLimits())
	c := dial(t, addr)
	c.initialised("pw")
	c.send(msgKeyEvent, 1, 0, 0, 0, 0, 0, 'a')
	c.send(msgPointerEvent, 1, 0, 5, 0, 5)
	c.send(msgClientCutText, 0, 0, 0, 0, 0, 0, 2, 'h', 'i')
	c.send(msgSetEncodings, 0, 0, 1, 0, 0, 0, 0)
	if got := c.request(false, Rect{W: 1, H: 1}, 32); len(got) != 1 {
		t.Fatalf("after input, update %+v", got)
	}
}

func TestProbeSeesTheScreenAndARefusal(t *testing.T) {
	_, addr := started(t, fakeSecret{password: "pw"}, testLimits())
	if _, err := Probe(addr, []byte("wrong"), 2*time.Second); !errors.Is(err, ErrAuthFailed) {
		t.Fatalf("a wrong password probed as %v", err)
	}
	res, err := Probe(addr, []byte("pw"), 2*time.Second)
	if err != nil || res.Width != 16 || res.Height != 8 || res.Name != "board" || res.UpdateBytes != 16*8*4 {
		t.Fatalf("probe %+v, %v", res, err)
	}
}

// Capture brings the screen back as the server has it.
func TestCaptureKeepsTheScreen(t *testing.T) {
	screen, addr := started(t, fakeSecret{password: "pw"}, testLimits())
	_ = screen
	res, f, err := Capture(addr, []byte("pw"), 2*time.Second)
	if err != nil || f.Width != 16 || f.Height != 8 || len(f.Pix) != 16*8*4 || res.UpdateBytes != len(f.Pix) {
		t.Fatalf("capture %+v %dx%d, %v", res, f.Width, f.Height, err)
	}
	if _, _, err := Capture(addr, []byte("wrong"), 2*time.Second); !errors.Is(err, ErrAuthFailed) {
		t.Fatalf("a wrong password captured: %v", err)
	}
}

// recordingSink keeps what a viewer did, for several sessions at once.
type recordingSink struct {
	mu   sync.Mutex
	what []string
}

func (r *recordingSink) Pointer(x, y int, buttons uint8) {
	r.mu.Lock()
	defer r.mu.Unlock()
	r.what = append(r.what, fmt.Sprintf("pointer %d,%d %d", x, y, buttons))
}

func (r *recordingSink) Key(keysym uint32, down bool) {
	r.mu.Lock()
	defer r.mu.Unlock()
	r.what = append(r.what, fmt.Sprintf("key %#x %v", keysym, down))
}

func (r *recordingSink) seen() []string {
	r.mu.Lock()
	defer r.mu.Unlock()
	return append([]string(nil), r.what...)
}

// A logged-in viewer's pointer and keys reach the sink, in order.
func TestAnInteractiveServerPassesInputOn(t *testing.T) {
	sink := &recordingSink{}
	_, addr := startedWith(t, fakeSecret{password: "pw"}, testLimits(), sink)
	c := dial(t, addr)
	c.initialised("pw")
	c.send(msgPointerEvent, 1, 0x01, 0x02, 0, 7)
	c.send(msgKeyEvent, 1, 0, 0, 0, 0, 0, 'a')
	c.send(msgKeyEvent, 0, 0, 0, 0, 0, 0xff, 0x08)
	if got := c.request(false, Rect{W: 1, H: 1}, 32); len(got) != 1 { // a round trip: the events are in
		t.Fatalf("update %+v", got)
	}
	want := []string{"pointer 258,7 1", "key 0x61 true", "key 0xff08 false"}
	if got := sink.seen(); !reflect.DeepEqual(got, want) {
		t.Errorf("sink saw %q", got)
	}
}

// Interact drives an interactive server as a viewer would.
func TestInteractDrivesTheServer(t *testing.T) {
	sink := &recordingSink{}
	_, addr := startedWith(t, fakeSecret{password: "pw"}, testLimits(), sink)
	err := Interact(addr, []byte("pw"), 2*time.Second, []InputEvent{{X: 3, Y: 4, Buttons: 1}, {Key: true, Keysym: 'x', Down: true}})
	if err != nil {
		t.Fatal(err)
	}
	for i := 0; i < 100 && len(sink.seen()) < 2; i++ {
		time.Sleep(10 * time.Millisecond)
	}
	if got := sink.seen(); !reflect.DeepEqual(got, []string{"pointer 3,4 1", "key 0x78 true"}) {
		t.Errorf("saw %q", got)
	}
	if err := Interact(addr, []byte("wrong"), 2*time.Second, nil); !errors.Is(err, ErrAuthFailed) {
		t.Errorf("a wrong password drove it: %v", err)
	}
}
