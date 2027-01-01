package raster

import (
	"bytes"
	"encoding/binary"
	"errors"
	"image"
	"image/color"
	"testing"
)

// unpack reads a packed page back into its lines, as a printer would.
func unpack(t *testing.T, packed []byte, width, height, size int) [][]byte {
	t.Helper()
	var lines [][]byte
	at := 0
	for len(lines) < height {
		repeat := int(packed[at]) + 1
		at++
		line := make([]byte, 0, width*size)
		for len(line) < width*size {
			n := int(packed[at])
			at++
			if n < 128 {
				for i := 0; i <= n; i++ {
					line = append(line, packed[at:at+size]...)
				}
				at += size
			} else {
				line = append(line, packed[at:at+(257-n)*size]...)
				at += (257 - n) * size
			}
		}
		for i := 0; i < repeat; i++ {
			lines = append(lines, line)
		}
	}
	if at != len(packed) {
		t.Fatalf("%d bytes were left over", len(packed)-at)
	}
	return lines
}

func TestALineIsPackedAsRunsAndComesBackWhole(t *testing.T) {
	line := []byte{9, 9, 9, 9, 1, 2, 3, 7, 7, 5}
	packed := PackLine(nil, line, 1)
	want := []byte{3, 9, 254, 1, 2, 3, 1, 7, 0, 5}
	if !bytes.Equal(packed, want) {
		t.Fatalf("packed %v, wanted %v", packed, want)
	}
	long := bytes.Repeat([]byte{4}, 300)
	if got := PackLine(nil, long, 1); !bytes.Equal(got, []byte{127, 4, 127, 4, 43, 4}) {
		t.Fatalf("a long run: %v", got)
	}
	colour := []byte{1, 2, 3, 1, 2, 3, 9, 9, 9}
	if got := PackLine(nil, colour, 3); !bytes.Equal(got, []byte{1, 1, 2, 3, 0, 9, 9, 9}) {
		t.Fatalf("dots of three bytes: %v", got)
	}
}

func TestAPageIsAHeaderAndItsLinesWithEqualOnesCounted(t *testing.T) {
	var out bytes.Buffer
	page := Page{Width: 10, Height: 6, DotsAnInch: 300, SizeName: "iso_a4_210x297mm"}
	w, err := NewWriter(&out, PWG, 1)
	if err != nil {
		t.Fatal(err)
	}
	err = w.WritePage(page, func(y int, into []byte) {
		for x := range into {
			into[x] = byte(y / 2 * 10) // rows in pairs
		}
	})
	if err != nil {
		t.Fatal(err)
	}
	b := out.Bytes()
	if string(b[:4]) != "RaS2" || string(b[4:13]) != "PwgRaster" || len(b) < 4+1796 {
		t.Fatalf("no PWG file: %q", b[:13])
	}
	h := b[4 : 4+1796]
	field := func(at int) uint32 { return binary.BigEndian.Uint32(h[at:]) }
	if field(276) != 300 || field(372) != 10 || field(376) != 6 || field(388) != 8 || field(392) != 10 || field(400) != 18 || field(452) != 1 {
		t.Fatalf("header fields wrong")
	}
	lines := unpack(t, b[4+1796:], 10, 6, 1)
	for y, line := range lines {
		if line[0] != byte(y/2*10) || line[9] != byte(y/2*10) {
			t.Fatalf("row %d came back %v", y, line)
		}
	}
	if len(b[4+1796:]) != 3*3 {
		t.Fatalf("three pairs of equal rows should be three groups of three bytes, got %d bytes", len(b[4+1796:]))
	}
}

func TestAURFFileSaysItsPagesAndItsPagesTheirSize(t *testing.T) {
	var out bytes.Buffer
	w, _ := NewWriter(&out, URF, 2)
	page := Page{Width: 4, Height: 2, DotsAnInch: 600, Colour: true}
	white := func(_ int, into []byte) {
		for i := range into {
			into[i] = 0xff
		}
	}
	if err := w.WritePage(page, white); err != nil {
		t.Fatal(err)
	}
	b := out.Bytes()
	if string(b[:8]) != "UNIRAST\x00" || binary.BigEndian.Uint32(b[8:]) != 2 {
		t.Fatalf("file header: %v", b[:12])
	}
	h := b[12:44]
	if h[0] != 24 || h[1] != 1 || binary.BigEndian.Uint32(h[12:]) != 4 || binary.BigEndian.Uint32(h[16:]) != 2 || binary.BigEndian.Uint32(h[20:]) != 600 {
		t.Fatalf("page header: %v", h)
	}
	if !bytes.Equal(b[44:], []byte{1, 3, 0xff, 0xff, 0xff}) {
		t.Fatalf("two white rows of four dots: %v", b[44:])
	}
}

func TestPagesWithNoSizeAndMoreThanSaidAreRefused(t *testing.T) {
	var out bytes.Buffer
	w, _ := NewWriter(&out, PWG, 1)
	nothing := func(int, []byte) {}
	if err := w.WritePage(Page{Width: 0, Height: 5, DotsAnInch: 300}, nothing); !errors.Is(err, ErrNoSize) {
		t.Fatalf("a page with no width: %v", err)
	}
	if err := w.WritePage(Page{Width: 2, Height: 2, DotsAnInch: 300}, nothing); err != nil {
		t.Fatal(err)
	}
	if err := w.WritePage(Page{Width: 2, Height: 2, DotsAnInch: 300}, nothing); !errors.Is(err, ErrTooManyRows) {
		t.Fatalf("a second page of one: %v", err)
	}
}

func TestAPaperAtAResolutionIsItsPage(t *testing.T) {
	p := A4.On(300, true)
	if p.Width != 2480 || p.Height != 3507 || p.BytesPerDot() != 3 || p.SizeName != "iso_a4_210x297mm" {
		t.Fatalf("A4 at 300: %+v", p)
	}
	if Letter.On(600, false).Width != 5100 || Letter.On(600, false).BytesPerDot() != 1 {
		t.Fatalf("Letter at 600: %+v", Letter.On(600, false))
	}
}

func TestAPictureIsFittedInTheMiddleOnWhiteWithItsShapeKept(t *testing.T) {
	picture := image.NewRGBA(image.Rect(0, 0, 20, 10))
	for i := range picture.Pix {
		picture.Pix[i] = 0xff
	}
	picture.Set(0, 0, color.RGBA{R: 200, A: 255})
	picture.Set(19, 9, color.RGBA{A: 0}) // see-through: white on paper
	page := Page{Width: 100, Height: 200, DotsAnInch: 100, Colour: true}
	f, err := Fit(picture, page, 10)
	if err != nil {
		t.Fatal(err)
	}
	if f.width != 80 || f.height != 40 || f.left != 10 || f.top != 80 {
		t.Fatalf("placed %+v", f)
	}
	line := make([]byte, 300)
	f.Line(0, line)
	if line[0] != 0xff || line[150] != 0xff {
		t.Fatal("the margin is not white")
	}
	f.Line(80, line)
	if line[30] != 200 || line[31] != 0 || line[27] != 0xff {
		t.Fatalf("the picture's first dot: %v", line[27:33])
	}
	f.Line(119, line)
	if line[89*3] != 0xff || line[89*3+1] != 0xff {
		t.Fatal("a see-through dot is not white")
	}
	grey := Page{Width: 100, Height: 200, DotsAnInch: 100}
	g, _ := Fit(picture, grey, 10)
	one := make([]byte, 100)
	g.Line(80, one)
	if one[10] != 59 { // 200 of red is 59 of grey
		t.Fatalf("red as grey: %d", one[10])
	}
}

func TestAWidePictureIsTurnedForATallPage(t *testing.T) {
	wide := image.NewGray(image.Rect(0, 0, 4, 2))
	wide.SetGray(0, 1, color.Gray{Y: 77}) // bottom left
	tall := Page{Width: 10, Height: 20, DotsAnInch: 100}
	up := Upright(wide, tall)
	if up.Bounds().Dx() != 2 || up.Bounds().Dy() != 4 {
		t.Fatalf("not turned: %v", up.Bounds())
	}
	if r, _, _, _ := up.At(0, 0).RGBA(); r>>8 != 77 { // bottom left is top left after a quarter turn to the right
		t.Fatalf("turned the wrong way: %d", r>>8)
	}
	if Upright(wide, Page{Width: 20, Height: 10, DotsAnInch: 100}) != image.Image(wide) {
		t.Fatal("a wide picture was turned for a wide page")
	}
	if up.ColorModel() != wide.ColorModel() {
		t.Fatal("the colour model changed")
	}
}

func TestPicturesWithNoSizeOrNoRoomAreRefused(t *testing.T) {
	page := Page{Width: 100, Height: 100, DotsAnInch: 100}
	if _, err := Fit(image.NewGray(image.Rect(0, 0, 0, 5)), page, 0); !errors.Is(err, ErrNoPicture) {
		t.Fatal("a picture with no width was fitted")
	}
	if _, err := Fit(image.NewGray(image.Rect(0, 0, 5, 5)), page, 50); !errors.Is(err, ErrNoPicture) {
		t.Fatal("a page that is all margin took a picture")
	}
}

func TestAPictureWithNoColourIsGrey(t *testing.T) {
	grey := image.NewRGBA(image.Rect(0, 0, 8, 8))
	for i := 0; i < len(grey.Pix); i += 4 {
		grey.Pix[i], grey.Pix[i+1], grey.Pix[i+2], grey.Pix[i+3] = 90, 90, 90, 255
	}
	if !IsGrey(grey) {
		t.Fatal("a grey picture was taken for a coloured one")
	}
	grey.Set(3, 3, color.RGBA{R: 255, A: 255})
	if IsGrey(grey) {
		t.Fatal("a picture with a red dot was taken for a grey one")
	}
}

func BenchmarkPackLine(b *testing.B) {
	line := make([]byte, 2480)
	for i := range line {
		line[i] = byte(i / 7)
	}
	var to []byte
	for b.Loop() {
		to = PackLine(to[:0], line, 1)
	}
}

func BenchmarkFittedLine(b *testing.B) {
	picture := image.NewRGBA(image.Rect(0, 0, 640, 480))
	page := A4.On(300, true)
	f, _ := Fit(picture, page, 75)
	line := make([]byte, page.Width*3)
	for b.Loop() {
		f.Line(page.Height/2, line)
	}
}
