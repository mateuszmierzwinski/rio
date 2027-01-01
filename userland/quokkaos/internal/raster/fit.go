package raster

import (
	"image"
	"image/color"
)

// Fitted is a picture placed on a page: as large as fits inside the
// margins with its shape kept, in the middle, on white.
type Fitted struct {
	picture             image.Image
	page                Page
	left, top           int // where the picture begins on the page, in dots
	width, height       int // the picture's size on the page
	fromWidth, fromHigh int
}

// Fit places a picture on a page with a margin in dots on every side. A
// picture wider than it is tall is turned on a page taller than it is wide
// by the caller, not here.
func Fit(picture image.Image, page Page, margin int) (*Fitted, error) {
	b := picture.Bounds()
	roomW, roomH := page.Width-2*margin, page.Height-2*margin
	if b.Dx() <= 0 || b.Dy() <= 0 || roomW <= 0 || roomH <= 0 {
		return nil, ErrNoPicture
	}
	width, height := roomW, b.Dy()*roomW/b.Dx()
	if height > roomH {
		width, height = b.Dx()*roomH/b.Dy(), roomH
	}
	if width < 1 || height < 1 {
		return nil, ErrNoPicture
	}
	return &Fitted{
		picture: picture, page: page, width: width, height: height, fromWidth: b.Dx(), fromHigh: b.Dy(),
		left: (page.Width - width) / 2, top: (page.Height - height) / 2,
	}, nil
}

// Line fills row y of the page: white outside the picture, the picture's
// nearest dot inside it. It is what Writer.WritePage asks for.
func (f *Fitted) Line(y int, into []byte) {
	for i := range into {
		into[i] = 0xff
	}
	if y < f.top || y >= f.top+f.height {
		return
	}
	b := f.picture.Bounds()
	fromY := b.Min.Y + (y-f.top)*f.fromHigh/f.height
	size := f.page.BytesPerDot()
	for x := 0; x < f.width; x++ {
		c := f.picture.At(b.Min.X+x*f.fromWidth/f.width, fromY)
		putDot(into[(f.left+x)*size:], onWhite(c), f.page.Colour)
	}
}

// onWhite is a colour as it looks on paper: what is see-through shows white.
func onWhite(c color.Color) color.RGBA {
	r, g, b, a := c.RGBA() // each already multiplied by a, of 65535
	white := 0xffff - a
	return color.RGBA{R: uint8((r + white) >> 8), G: uint8((g + white) >> 8), B: uint8((b + white) >> 8), A: 0xff} // #nosec G115 -- a 16-bit colour part and white under it, shifted down to eight bits
}

// putDot writes a dot in colour, or as the grey it is as bright as.
func putDot(into []byte, c color.RGBA, colour bool) {
	if colour {
		into[0], into[1], into[2] = c.R, c.G, c.B
		return
	}
	into[0] = uint8((299*int(c.R) + 587*int(c.G) + 114*int(c.B)) / 1000) // #nosec G115 -- a weighted mean of three bytes is a byte
}

// IsGrey says whether a picture has no colour in it, looking at a grid of
// its dots: such a picture is sent as grey, a third of the bytes.
func IsGrey(picture image.Image) bool {
	b := picture.Bounds()
	stepX, stepY := b.Dx()/64+1, b.Dy()/64+1
	for y := b.Min.Y; y < b.Max.Y; y += stepY {
		for x := b.Min.X; x < b.Max.X; x += stepX {
			c := onWhite(picture.At(x, y))
			if c.R != c.G || c.G != c.B {
				return false
			}
		}
	}
	return true
}

// turned is a picture seen a quarter turn to the right.
type turned struct{ of image.Image }

func (t turned) ColorModel() color.Model { return t.of.ColorModel() }

func (t turned) Bounds() image.Rectangle {
	b := t.of.Bounds()
	return image.Rect(0, 0, b.Dy(), b.Dx())
}

func (t turned) At(x, y int) color.Color {
	b := t.of.Bounds()
	return t.of.At(b.Min.X+y, b.Max.Y-1-x)
}

// Upright gives a picture as it best fills a page: one that is wider than
// tall is turned a quarter for a page that is taller than wide, and the
// other way about; any other picture is given as it is.
func Upright(picture image.Image, page Page) image.Image {
	b := picture.Bounds()
	if (b.Dx() > b.Dy()) != (page.Width > page.Height) && b.Dx() != b.Dy() {
		return turned{of: picture}
	}
	return picture
}
