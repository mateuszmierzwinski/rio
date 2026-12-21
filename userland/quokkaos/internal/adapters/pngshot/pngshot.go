// Package pngshot writes a screen to a PNG file: the screenshot vncprobe
// takes of the board's desktop through vncd (plan E4.3). An adapter: it
// knows files and PNG, and nothing of RFB.
package pngshot

import (
	"errors"
	"image"
	"image/png"
	"os"
)

// ErrShape is a screen whose bytes do not match its size.
var ErrShape = errors.New("pngshot: the pixels do not match the size")

// Image is an XRGB8888 little-endian screen (bytes B, G, R, X) as an opaque
// image.
func Image(width, height, stride int, pix []byte) (*image.RGBA, error) {
	if width <= 0 || height <= 0 || stride < width*4 || len(pix) < stride*(height-1)+width*4 {
		return nil, ErrShape
	}
	img := image.NewRGBA(image.Rect(0, 0, width, height))
	for y := 0; y < height; y++ {
		for x := 0; x < width; x++ {
			s, d := y*stride+x*4, y*img.Stride+x*4
			img.Pix[d], img.Pix[d+1], img.Pix[d+2], img.Pix[d+3] = pix[s+2], pix[s+1], pix[s], 0xff
		}
	}
	return img, nil
}

// Write puts the screen in a new file at path (mode 0644, never over a file
// that is there).
func Write(path string, width, height, stride int, pix []byte) error {
	img, err := Image(width, height, stride, pix)
	if err != nil {
		return err
	}
	f, err := os.OpenFile(path, os.O_WRONLY|os.O_CREATE|os.O_EXCL, 0o644) // #nosec G302 G304 -- a screenshot, at the path the user named
	if err != nil {
		return err
	}
	if err := png.Encode(f, img); err != nil {
		_ = f.Close()
		return err
	}
	return f.Close()
}
