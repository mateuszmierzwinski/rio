package pngshot

import (
	"errors"
	"image/png"
	"os"
	"path/filepath"
	"testing"
)

func TestImageReadsBlueGreenRed(t *testing.T) {
	pix := []byte{0x10, 0x20, 0x30, 0x00, 0xff, 0x00, 0x00, 0x99}
	img, err := Image(2, 1, 8, pix)
	if err != nil {
		t.Fatal(err)
	}
	if r, g, b, a := img.Pix[0], img.Pix[1], img.Pix[2], img.Pix[3]; r != 0x30 || g != 0x20 || b != 0x10 || a != 0xff {
		t.Errorf("first pixel %x %x %x %x", r, g, b, a)
	}
	if img.Pix[6] != 0xff || img.Pix[4] != 0 {
		t.Errorf("second pixel %v", img.Pix[4:8])
	}
}

func TestImageRefusesBadShapes(t *testing.T) {
	for _, c := range []struct{ w, h, stride, n int }{{0, 1, 4, 4}, {2, 2, 4, 16}, {2, 2, 8, 15}, {-1, 1, 4, 4}} {
		if _, err := Image(c.w, c.h, c.stride, make([]byte, c.n)); !errors.Is(err, ErrShape) {
			t.Errorf("%+v: %v", c, err)
		}
	}
}

func TestWriteMakesAPNGAndNeverOverwrites(t *testing.T) {
	path := filepath.Join(t.TempDir(), "shot.png")
	if err := Write(path, 2, 2, 8, make([]byte, 16)); err != nil {
		t.Fatal(err)
	}
	f, err := os.Open(path)
	if err != nil {
		t.Fatal(err)
	}
	defer func() { _ = f.Close() }()
	if img, err := png.Decode(f); err != nil || img.Bounds().Dx() != 2 {
		t.Fatalf("decoded %v, %v", img, err)
	}
	if err := Write(path, 2, 2, 8, make([]byte, 16)); err == nil {
		t.Error("an existing file was written over")
	}
}

func BenchmarkImage(b *testing.B) {
	pix := make([]byte, 1280*720*4)
	for b.Loop() {
		_, _ = Image(1280, 720, 1280*4, pix)
	}
}
