package printing

import (
	"bytes"
	"encoding/binary"
	"errors"
	"image"
	"image/png"
	"testing"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/raster"
)

func TestEverywhereMakesAColourPageOfAColourPictureAndAGreyOneOfAGreyPicture(t *testing.T) {
	caps := Capabilities{Formats: []string{raster.MimePWG}, Resolutions: []int{600, 300}, Colour: true}
	var out bytes.Buffer
	format, err := everywhereDriver{}.Convert(bytes.NewReader(aPicture()), FormatAuto, caps, &out)
	if err != nil || format != raster.MimePWG {
		t.Fatalf("%q %v", format, err)
	}
	header := out.Bytes()[4:]
	if binary.BigEndian.Uint32(header[276:]) != 300 || binary.BigEndian.Uint32(header[372:]) != 2480 || binary.BigEndian.Uint32(header[388:]) != 24 {
		t.Fatal("not an A4 page at 300 dots an inch in colour")
	}
	var grey bytes.Buffer
	_ = png.Encode(&grey, image.NewGray(image.Rect(0, 0, 30, 30)))
	out.Reset()
	if _, err := (everywhereDriver{}).Convert(bytes.NewReader(grey.Bytes()), FormatPNG, caps, &out); err != nil {
		t.Fatal(err)
	}
	if binary.BigEndian.Uint32(out.Bytes()[4+388:]) != 8 {
		t.Fatal("a grey picture was sent in colour")
	}
}

func TestEverywhereWritesURFForAPrinterThatTakesOnlyThat(t *testing.T) {
	caps := Capabilities{Formats: []string{raster.MimeURF}, URFDots: 600}
	var out bytes.Buffer
	format, err := everywhereDriver{}.Convert(bytes.NewReader(aPicture()), FormatAuto, caps, &out)
	if err != nil || format != raster.MimeURF || !bytes.HasPrefix(out.Bytes(), []byte("UNIRAST\x00")) {
		t.Fatalf("%q %v", format, err)
	}
	if binary.BigEndian.Uint32(out.Bytes()[12+20:]) != 600 || out.Bytes()[12] != 8 {
		t.Fatal("not a grey page at the printer's 600 dots an inch")
	}
	if urfResolution(Capabilities{}) != 300 {
		t.Fatal("a printer that names no resolution is sent 300")
	}
}

func TestDocumentsNoDriverCanSendAreRefused(t *testing.T) {
	caps := Capabilities{Formats: []string{raster.MimePWG}}
	cases := map[string][]byte{
		"a PDF for a printer that takes none": []byte("%PDF-1.7 ..."),
		"words":                               []byte("hello, printer"),
		"a picture that is broken":            append([]byte("\x89PNG\r\n\x1a\n"), 1, 2, 3),
	}
	for name, document := range cases {
		var out bytes.Buffer
		if _, err := (everywhereDriver{}).Convert(bytes.NewReader(document), FormatAuto, caps, &out); !errors.Is(err, ErrFormat) {
			t.Errorf("%s: %v", name, err)
		}
	}
}

// aPictureThatSaysItIsHuge is a PNG header claiming 60000 by 60000 dots: a few bytes that would ask for gigabytes.
func aPictureThatSaysItIsHuge() []byte {
	var b bytes.Buffer
	_ = png.Encode(&b, image.NewGray(image.Rect(0, 0, 1, 1)))
	raw := b.Bytes()
	binary.BigEndian.PutUint32(raw[16:], 60000)
	binary.BigEndian.PutUint32(raw[20:], 60000)
	return raw
}

func TestAPictureThatSaysItIsHugeIsNotDecoded(t *testing.T) {
	caps := Capabilities{Formats: []string{raster.MimePWG}}
	var out bytes.Buffer
	if _, err := (everywhereDriver{}).Convert(bytes.NewReader(aPictureThatSaysItIsHuge()), FormatPNG, caps, &out); !errors.Is(err, ErrFormat) {
		t.Fatalf("decoded: %v", err)
	}
}

func TestRawSendsTheDocumentAsItCame(t *testing.T) {
	var out bytes.Buffer
	format, err := rawDriver{}.Convert(bytes.NewReader([]byte("ESC/P bytes")), "application/vnd.epson", Capabilities{}, &out)
	if err != nil || format != "application/vnd.epson" || out.String() != "ESC/P bytes" {
		t.Fatalf("%q %q %v", format, out.String(), err)
	}
}
