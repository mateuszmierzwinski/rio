package rfb

import (
	"encoding/binary"
	"errors"
	"math/bits"
	"reflect"
	"testing"
)

func TestPixelFormatRoundTrips(t *testing.T) {
	pf := PixelFormat{BitsPerPixel: 16, Depth: 16, BigEndian: true, TrueColour: true,
		RedMax: 31, GreenMax: 63, BlueMax: 31, RedShift: 11, GreenShift: 5}
	if got := parsePixelFormat(encodePixelFormat(pf)); !reflect.DeepEqual(got, pf) {
		t.Fatalf("round trip: %+v, want %+v", got, pf)
	}
}

func TestValidPixelFormatAcceptsWhatItCanProduce(t *testing.T) {
	for _, pf := range []PixelFormat{nativeFormat,
		{BitsPerPixel: 16, TrueColour: true, RedMax: 31, GreenMax: 63, BlueMax: 31, RedShift: 11, GreenShift: 5},
		{BitsPerPixel: 8, TrueColour: true, RedMax: 7, GreenMax: 7, BlueMax: 3, RedShift: 5, GreenShift: 2}} {
		if err := validPixelFormat(pf); err != nil {
			t.Errorf("%+v refused: %v", pf, err)
		}
	}
}

func TestValidPixelFormatRefusesWhatItCannot(t *testing.T) {
	bad := []PixelFormat{
		{BitsPerPixel: 0, TrueColour: true, RedMax: 255, GreenMax: 255, BlueMax: 255},
		{BitsPerPixel: 24, TrueColour: true, RedMax: 255, GreenMax: 255, BlueMax: 255},
		{BitsPerPixel: 32, TrueColour: false, RedMax: 255, GreenMax: 255, BlueMax: 255},
		{BitsPerPixel: 32, TrueColour: true, RedMax: 0, GreenMax: 255, BlueMax: 255},
		{BitsPerPixel: 32, TrueColour: true, RedMax: 200, GreenMax: 255, BlueMax: 255},
		{BitsPerPixel: 8, TrueColour: true, RedMax: 255, GreenMax: 1, BlueMax: 1, RedShift: 4},
		{BitsPerPixel: 32, TrueColour: true, RedMax: 255, GreenMax: 255, BlueMax: 255, RedShift: 250},
	}
	for _, pf := range bad {
		if validPixelFormat(pf) == nil {
			t.Errorf("%+v accepted", pf)
		}
	}
}

func TestVNCKeyReversesBitsAndPads(t *testing.T) {
	key := vncKey([]byte("ab"))
	if key[0] != bits.Reverse8('a') || key[1] != bits.Reverse8('b') || key[2] != 0 || len(key) != 8 {
		t.Fatalf("key %x", key)
	}
	if long := vncKey([]byte("0123456789")); long[7] != bits.Reverse8('7') {
		t.Fatalf("only the first eight bytes count: %x", long)
	}
}

// answer is what a client sends: the challenge DES-encrypted under the key.
func answer(challenge, password []byte) []byte {
	return clientResponse(challenge, password)
}

func TestResponseMatchesTheRightPasswordOnly(t *testing.T) {
	ch := []byte("0123456789abcdef")
	if !responseMatches(ch, answer(ch, []byte("secret")), []byte("secret")) {
		t.Fatal("the right password was refused")
	}
	if responseMatches(ch, answer(ch, []byte("Secret")), []byte("secret")) {
		t.Fatal("a wrong password was accepted")
	}
	if responseMatches(ch, []byte("short"), []byte("secret")) || responseMatches(ch[:8], answer(ch, []byte("x")), []byte("x")) {
		t.Fatal("a malformed exchange was accepted")
	}
}

func TestClampRect(t *testing.T) {
	cases := map[Rect]Rect{
		{X: 0, Y: 0, W: 10, H: 10}:     {X: 0, Y: 0, W: 10, H: 10},
		{X: 5, Y: 5, W: 100, H: 100}:   {X: 5, Y: 5, W: 5, H: 5},
		{X: 50, Y: 0, W: 10, H: 10}:    {},
		{X: -5, Y: -5, W: 10, H: 10}:   {X: 0, Y: 0, W: 5, H: 5},
		{X: 0, Y: 0, W: 0, H: 10}:      {},
		{X: 9, Y: 9, W: 65535, H: 1e4}: {X: 9, Y: 9, W: 1, H: 1},
	}
	for in, want := range cases {
		if got := clampRect(in, 10, 10); got != want {
			t.Errorf("clamp(%+v) = %+v, want %+v", in, got, want)
		}
	}
}

func frameOf(w, h int, fill uint32) Frame {
	f := Frame{Width: w, Height: h, Stride: w * 4, Pix: make([]byte, w*h*4)}
	for i := 0; i < w*h; i++ {
		binary.LittleEndian.PutUint32(f.Pix[i*4:], fill)
	}
	return f
}

func TestChangedTilesFindsOnlyWhatChanged(t *testing.T) {
	a, b := frameOf(130, 70, 0), frameOf(130, 70, 0)
	binary.LittleEndian.PutUint32(b.Pix[(66*130+129)*4:], 0xffffff)
	got := changedTiles(a, b, Rect{W: 130, H: 70}, 64)
	if want := []Rect{{X: 128, Y: 64, W: 2, H: 6}}; !reflect.DeepEqual(got, want) {
		t.Fatalf("changed %+v, want %+v", got, want)
	}
	if got := changedTiles(a, a, Rect{W: 130, H: 70}, 64); len(got) != 0 {
		t.Fatalf("an unchanged frame reported %+v", got)
	}
}

func TestConvertRectToNativeIsTheFrame(t *testing.T) {
	f := frameOf(3, 2, 0x00123456)
	if got := convertRect(f, Rect{W: 3, H: 2}, nativeFormat); string(got) != string(f.Pix) {
		t.Fatalf("native conversion changed the pixels: %x", got)
	}
}

func TestConvertPixelScalesAndPlaces(t *testing.T) {
	rgb565 := PixelFormat{BitsPerPixel: 16, TrueColour: true, RedMax: 31, GreenMax: 63, BlueMax: 31,
		RedShift: 11, GreenShift: 5}
	if got := convertPixel(0x00ff0000, rgb565); got != 0xf800 {
		t.Fatalf("red in 565: %#x", got)
	}
	if got := convertPixel(0x0000ff00, rgb565); got != 0x07e0 {
		t.Fatalf("green in 565: %#x", got)
	}
	if got := convertPixel(0, rgb565); got != 0 {
		t.Fatalf("black in 565: %#x", got)
	}
}

func TestPutPixelHonoursSizeAndOrder(t *testing.T) {
	b2 := make([]byte, 2)
	putPixel(b2, 0x1234, PixelFormat{BigEndian: true})
	if b2[0] != 0x12 || b2[1] != 0x34 {
		t.Fatalf("big-endian 16: %x", b2)
	}
	putPixel(b2, 0x1234, PixelFormat{})
	if b2[0] != 0x34 {
		t.Fatalf("little-endian 16: %x", b2)
	}
	b1 := make([]byte, 1)
	putPixel(b1, 0x1ff, PixelFormat{})
	if b1[0] != 0xff {
		t.Fatalf("8 bits: %x", b1)
	}
}

func BenchmarkParsePixelFormat(b *testing.B) {
	enc := encodePixelFormat(nativeFormat)
	for b.Loop() {
		parsePixelFormat(enc)
	}
}

func BenchmarkEncodePixelFormat(b *testing.B) {
	for b.Loop() {
		encodePixelFormat(nativeFormat)
	}
}

func BenchmarkValidPixelFormat(b *testing.B) {
	for b.Loop() {
		_ = validPixelFormat(nativeFormat)
	}
}

func BenchmarkVNCKey(b *testing.B) {
	for b.Loop() {
		vncKey([]byte("password"))
	}
}

func BenchmarkResponseMatches(b *testing.B) {
	ch := []byte("0123456789abcdef")
	resp := answer(ch, []byte("password"))
	for b.Loop() {
		responseMatches(ch, resp, []byte("password"))
	}
}

func BenchmarkClampRect(b *testing.B) {
	for b.Loop() {
		clampRect(Rect{X: 5, Y: 5, W: 2000, H: 2000}, 1920, 1080)
	}
}

func BenchmarkChangedTiles(b *testing.B) {
	a, c := frameOf(640, 480, 0), frameOf(640, 480, 0)
	for b.Loop() {
		changedTiles(a, c, Rect{W: 640, H: 480}, 64)
	}
}

func BenchmarkConvertRect(b *testing.B) {
	f := frameOf(640, 480, 0x123456)
	for b.Loop() {
		convertRect(f, Rect{W: 640, H: 480}, nativeFormat)
	}
}

func BenchmarkConvertPixel(b *testing.B) {
	for b.Loop() {
		convertPixel(0x123456, nativeFormat)
	}
}

func BenchmarkPutPixel(b *testing.B) {
	px := make([]byte, 4)
	for b.Loop() {
		putPixel(px, 0x123456, nativeFormat)
	}
}

func TestPlaceRectPutsPixelsWhereTheyBelong(t *testing.T) {
	f := frameOf(4, 3, 0)
	pix := []byte{1, 2, 3, 4, 5, 6, 7, 8}
	if err := placeRect(&f, Rect{X: 2, Y: 1, W: 2, H: 1}, pix); err != nil {
		t.Fatal(err)
	}
	if got := f.Pix[(1*4+2)*4 : (1*4+4)*4]; !reflect.DeepEqual(got, pix) {
		t.Errorf("placed %v", got)
	}
	if f.Pix[0] != 0 || f.Pix[len(f.Pix)-1] != 0 {
		t.Error("wrote outside the rectangle")
	}
}

// A server's rectangle past the screen, or short of bytes, is refused.
func TestPlaceRectRefusesWhatReachesOutside(t *testing.T) {
	f := frameOf(4, 3, 0)
	for _, r := range []Rect{{X: 3, Y: 0, W: 2, H: 1}, {X: 0, Y: 2, W: 1, H: 2}, {X: -1, W: 1, H: 1}, {W: -1, H: 1},
		{X: 65535, Y: 65535, W: 1, H: 1}} {
		if err := placeRect(&f, r, make([]byte, 64)); !errors.Is(err, ErrTooLarge) {
			t.Errorf("%+v placed: %v", r, err)
		}
	}
	if err := placeRect(&f, Rect{W: 2, H: 2}, make([]byte, 15)); !errors.Is(err, ErrTooLarge) {
		t.Errorf("short bytes placed: %v", err)
	}
}

func BenchmarkPlaceRect(b *testing.B) {
	f := frameOf(1280, 720, 0)
	pix := make([]byte, 1280*720*4)
	for b.Loop() {
		_ = placeRect(&f, Rect{W: 1280, H: 720}, pix)
	}
}

func TestInputMessages(t *testing.T) {
	if got := inputMessage(InputEvent{Key: true, Keysym: 0xff08, Down: true}); !reflect.DeepEqual(got, []byte{4, 1, 0, 0, 0, 0, 0xff, 0x08}) {
		t.Errorf("key %v", got)
	}
	if got := inputMessage(InputEvent{X: 258, Y: 7, Buttons: 1}); !reflect.DeepEqual(got, []byte{5, 1, 1, 2, 0, 7}) {
		t.Errorf("pointer %v", got)
	}
	if got := inputMessage(InputEvent{X: -5, Y: 70000}); got[2] != 0 || got[3] != 0 || got[4] != 0xff || got[5] != 0xff {
		t.Errorf("clamped %v", got)
	}
}

func BenchmarkInputMessage(b *testing.B) {
	for b.Loop() {
		inputMessage(InputEvent{X: 300, Y: 200, Buttons: 1})
	}
}
