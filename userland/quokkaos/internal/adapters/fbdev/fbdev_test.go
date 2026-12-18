package fbdev

import (
	"encoding/binary"
	"os"
	"path/filepath"
	"testing"
)

// screeninfo is the two ioctls' structures for a geometry.
func screeninfo(g geometry) ([]byte, []byte) {
	v, f := make([]byte, varBytes), make([]byte, fixBytes)
	for at, x := range map[int]int{varXres: g.width, varYres: g.height, varBpp: g.bpp, varRed: g.redAt,
		varGreen: g.greenAt, varBlue: g.blueAt} {
		binary.LittleEndian.PutUint32(v[at:], uint32(x)) // #nosec G115 -- test geometry, small
	}
	binary.LittleEndian.PutUint32(f[fixLineLength:], uint32(g.stride)) // #nosec G115 -- as above
	binary.LittleEndian.PutUint32(f[fixSmemLen:], uint32(g.length))    // #nosec G115 -- as above
	return v, f
}

// xrgb is a w×h XRGB8888 geometry with the given stride and mapped length.
func xrgb(w, h, stride, length int) geometry {
	return geometry{width: w, height: h, bpp: 32, redAt: 16, greenAt: 8, stride: stride, length: length}
}

func TestTheBoardsFramebufferIsAccepted(t *testing.T) {
	g := parseGeometry(screeninfo(xrgb(640, 480, 2560, 2560*480)))
	if g.width != 640 || g.height != 480 || g.stride != 2560 {
		t.Fatalf("geometry %+v", g)
	}
	if err := checkGeometry(g); err != nil {
		t.Fatal(err)
	}
}

func TestOtherLayoutsAndLiesAreRefused(t *testing.T) {
	for _, g := range []geometry{
		parseGeometry(screeninfo(geometry{width: 640, height: 480, bpp: 16, redAt: 11, greenAt: 5,
			stride: 1280, length: 1280 * 480})),
		parseGeometry(screeninfo(geometry{width: 640, height: 480, bpp: 32, greenAt: 8, blueAt: 16,
			stride: 2560, length: 2560 * 480})),
		parseGeometry(screeninfo(xrgb(640, 480, 100, 2560*480))),
		parseGeometry(screeninfo(xrgb(640, 480, 2560, 4096))),
		parseGeometry(screeninfo(xrgb(0, 480, 2560, 2560*480))),
	} {
		if checkGeometry(g) == nil {
			t.Errorf("%+v accepted", g)
		}
	}
}

func TestOpenRefusesWhatIsNotAFramebuffer(t *testing.T) {
	path := filepath.Join(t.TempDir(), "plain")
	if err := os.WriteFile(path, make([]byte, 4096), 0o600); err != nil {
		t.Fatal(err)
	}
	if fb, err := Open(path); err == nil {
		_ = fb.Close()
		t.Fatal("a plain file opened as a framebuffer")
	}
	if _, err := Open(filepath.Join(t.TempDir(), "absent")); err == nil {
		t.Fatal("a missing path opened")
	}
}

func BenchmarkParseGeometry(b *testing.B) {
	v, f := screeninfo(xrgb(640, 480, 2560, 2560*480))
	for b.Loop() {
		parseGeometry(v, f)
	}
}

func BenchmarkCheckGeometry(b *testing.B) {
	g := parseGeometry(screeninfo(xrgb(640, 480, 2560, 2560*480)))
	for b.Loop() {
		_ = checkGeometry(g)
	}
}
