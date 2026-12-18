package rfb

// Rule 25: the RFB server against the attacks its product class has had —
// LibVNCServer, TightVNC, RealVNC and UltraVNC's CVEs, from both an
// unauthenticated client and one that knows the password. Each test
// asserts the refusal, not an absence of crashes.

import (
	"encoding/binary"
	"errors"
	"testing"
	"time"
)

// RealVNC CVE-2006-2369: a client choosing "None" when it was not offered
// was let in. Here the choice ends the session before any ServerInit.
func TestCVEChoosingNoneIsRefused(t *testing.T) {
	_, addr := started(t, fakeSecret{password: "pw"}, testLimits())
	c := dial(t, addr)
	c.upToSecurity()
	c.send(1) // None
	if r := binary.BigEndian.Uint32(c.read(4)); r != securityResultBad {
		t.Fatalf("security result %d", r)
	}
	if !c.closedByServer() {
		t.Fatal("the session stayed open after an unoffered security type")
	}
}

func TestCVEAWrongPasswordIsRefusedWithAReason(t *testing.T) {
	_, addr := started(t, fakeSecret{password: "pw"}, testLimits())
	c := dial(t, addr)
	if r := c.login("nope"); r != securityResultBad {
		t.Fatalf("wrong password gave %d", r)
	}
	if reason := string(c.read(int(binary.BigEndian.Uint32(c.read(4))))); reason != ErrAuthFailed.Error() {
		t.Fatalf("reason %q", reason)
	}
}

// The brute-force class: an eight-byte password must not be guessable at
// line rate. After FailuresAllowed failures the address is refused before
// any challenge — even with the right password.
func TestCVEGuessingLocksTheAddressOut(t *testing.T) {
	limits := testLimits()
	limits.FailuresAllowed = 3
	_, addr := started(t, fakeSecret{password: "pw"}, limits)
	for i := 0; i < 3; i++ {
		dial(t, addr).login("guess")
	}
	c := dial(t, addr)
	c.read(12)
	c.send([]byte(protocolVersion)...)
	if n := c.read(1)[0]; n != 0 {
		t.Fatalf("a locked-out address was offered %d security types", n)
	}
}

func TestCVEAnEmptyOrUnreadablePasswordLetsNobodyIn(t *testing.T) {
	for _, secret := range []Secret{fakeSecret{}, fakeSecret{password: "pw", err: errors.New("gone")}} {
		_, addr := started(t, secret, testLimits())
		if r := dial(t, addr).login(""); r != securityResultBad {
			t.Fatalf("%+v let a client in", secret)
		}
	}
}

// LibVNCServer CVE-2018-7225: ClientCutText's length was trusted, and a
// huge one allocated or read past the end. Here it ends the session
// unread.
func TestCVEAHugeCutTextEndsTheSession(t *testing.T) {
	_, addr := started(t, fakeSecret{password: "pw"}, testLimits())
	c := dial(t, addr)
	c.initialised("pw")
	c.send(msgClientCutText, 0, 0, 0, 0xff, 0xff, 0xff, 0xff)
	if !c.closedByServer() {
		t.Fatal("a 4 GiB cut text did not end the session")
	}
}

func TestCVEAHugeEncodingListEndsTheSession(t *testing.T) {
	_, addr := started(t, fakeSecret{password: "pw"}, testLimits())
	c := dial(t, addr)
	c.initialised("pw")
	c.send(msgSetEncodings, 0, 0xff, 0xff)
	if !c.closedByServer() {
		t.Fatal("65,535 encodings did not end the session")
	}
}

// LibVNCServer and TightVNC have both divided by or shifted with a
// client's pixel-format fields. Each impossible format ends the session.
func TestCVEAnImpossiblePixelFormatEndsTheSession(t *testing.T) {
	for _, pf := range []PixelFormat{{BitsPerPixel: 0, TrueColour: true},
		{BitsPerPixel: 32, TrueColour: true, RedMax: 255, GreenMax: 255, BlueMax: 255, RedShift: 250},
		{BitsPerPixel: 32, RedMax: 255, GreenMax: 255, BlueMax: 255}} {
		_, addr := started(t, fakeSecret{password: "pw"}, testLimits())
		c := dial(t, addr)
		c.initialised("pw")
		c.send(append([]byte{msgSetPixelFormat, 0, 0, 0}, encodePixelFormat(pf)...)...)
		if !c.closedByServer() {
			t.Fatalf("%+v did not end the session", pf)
		}
	}
}

// Out-of-bounds update rectangles (LibVNCServer CVE-2020-14399 class): a
// request past the screen is clamped to nothing, not read past the frame.
func TestCVEAnUpdateRequestPastTheScreenSendsNothing(t *testing.T) {
	_, addr := started(t, fakeSecret{password: "pw"}, testLimits())
	c := dial(t, addr)
	c.initialised("pw")
	if got := c.request(false, Rect{X: 65535, Y: 65535, W: 65535, H: 65535}, 32); len(got) != 0 {
		t.Fatalf("an off-screen request sent %+v", got)
	}
	if got := c.request(false, Rect{X: 10, Y: 6, W: 65535, H: 65535}, 32); len(got) != 1 ||
		got[0] != (Rect{X: 10, Y: 6, W: 6, H: 2}) {
		t.Fatalf("an overlong request sent %+v", got)
	}
}

func TestCVEAnUndefinedMessageEndsTheSession(t *testing.T) {
	_, addr := started(t, fakeSecret{password: "pw"}, testLimits())
	c := dial(t, addr)
	c.initialised("pw")
	c.send(99)
	if !c.closedByServer() {
		t.Fatal("message type 99 did not end the session")
	}
}

func TestCVEAMalformedVersionEndsTheSession(t *testing.T) {
	_, addr := started(t, fakeSecret{password: "pw"}, testLimits())
	c := dial(t, addr)
	c.read(12)
	c.send([]byte("RFB 999.999\n")...)
	if !c.closedByServer() {
		t.Fatal("a garbage version did not end the session")
	}
}

// Slowloris: a client that connects and says nothing is dropped when the
// handshake deadline passes, freeing its slot.
func TestCVEASilentClientIsDropped(t *testing.T) {
	limits := testLimits()
	limits.HandshakeWithin = 200 * time.Millisecond
	_, addr := started(t, fakeSecret{password: "pw"}, limits)
	c := dial(t, addr)
	c.read(12)
	if !c.closedByServer() {
		t.Fatal("a silent client held its session")
	}
}

// Connection floods: past MaxSessions a connection is refused with a
// reason, not given a goroutine.
func TestCVESessionsPastTheLimitAreRefused(t *testing.T) {
	limits := testLimits()
	limits.MaxSessions = 1
	_, addr := started(t, fakeSecret{password: "pw"}, limits)
	first := dial(t, addr)
	first.initialised("pw")
	c := dial(t, addr)
	c.read(12)
	if n := c.read(1)[0]; n != 0 {
		t.Fatalf("a session past the limit was offered %d security types", n)
	}
}
