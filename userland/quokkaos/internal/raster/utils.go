package raster

import (
	"encoding/binary"
	"io"
)

const (
	pwgHeaderBytes = 1796
	urfHeaderBytes = 32
	runMost        = 128 // dots in one run, repeated or literal
	repeatMost     = 256 // lines one group may stand for
	pwgGrey        = 18  // cupsColorSpace: sGray
	pwgColour      = 19  // sRGB
	urfGrey        = 0
	urfColour      = 1
)

// FileHeader is what a file of `pages` pages begins with.
func FileHeader(format Format, pages int) []byte {
	if format == URF {
		return binary.BigEndian.AppendUint32([]byte("UNIRAST\x00"), uint32(pages)) // #nosec G115 -- a job's pages, counted here: one
	}
	return []byte("RaS2")
}

// put writes a number of four bytes at an offset of a header.
func put(header []byte, at int, value int) {
	binary.BigEndian.PutUint32(header[at:], uint32(value)) // #nosec G115 -- a page's measures, limited when the page is made (120 million dots)
}

// pwgSizes fills the fields of a PWG header that say the page's size and how its dots are laid out.
func pwgSizes(h []byte, p Page) {
	put(h, 276, p.DotsAnInch)
	put(h, 280, p.DotsAnInch)
	put(h, 352, p.Width*72/p.DotsAnInch) // the paper in points
	put(h, 356, p.Height*72/p.DotsAnInch)
	put(h, 372, p.Width)
	put(h, 376, p.Height)
	put(h, 384, 8) // bits a colour
	put(h, 388, 8*p.BytesPerDot())
	put(h, 392, p.Width*p.BytesPerDot())
	put(h, 420, p.BytesPerDot()) // colours
}

// PageHeader is the header of one page of `pages`.
func PageHeader(format Format, p Page, pages int) []byte {
	if format == URF {
		return urfPageHeader(p)
	}
	h := make([]byte, pwgHeaderBytes)
	copy(h, "PwgRaster")
	pwgSizes(h, p)
	put(h, 340, 1) // copies
	put(h, 400, pwgGrey)
	if p.Colour {
		put(h, 400, pwgColour)
	}
	put(h, 452, pages) // cupsInteger 0: pages in the file
	put(h, 456, 1)     // 1 and 2: the page is not mirrored either way
	put(h, 460, 1)
	put(h, 480, 0x00ffffff) // 7: the colour of paper
	put(h, 484, 4)          // 8: normal quality
	copy(h[1732:], p.SizeName)
	return h
}

// urfPageHeader is a URF page's 32 bytes.
func urfPageHeader(p Page) []byte {
	h := make([]byte, urfHeaderBytes)
	h[0] = byte(8 * p.BytesPerDot()) // #nosec G115 -- a dot is one byte or three
	h[1] = urfGrey
	if p.Colour {
		h[1] = urfColour
	}
	h[2] = 1 // one side
	h[3] = 4 // normal quality
	put(h, 12, p.Width)
	put(h, 16, p.Height)
	put(h, 20, p.DotsAnInch)
	return h
}

// sameDot says whether the dots at a and b of a line are equal.
func sameDot(line []byte, a, b, size int) bool {
	for i := 0; i < size; i++ {
		if line[a*size+i] != line[b*size+i] {
			return false
		}
	}
	return true
}

// repeated counts the dots from `at` that equal the one at `at`, up to a run's most.
func repeated(line []byte, at, dots, size int) int {
	n := 1
	for at+n < dots && n < runMost && sameDot(line, at, at+n, size) {
		n++
	}
	return n
}

// literal counts the dots from `at` before two equal ones begin, up to a run's most.
func literal(line []byte, at, dots, size int) int {
	n := 1
	for at+n < dots && n < runMost && (at+n+1 >= dots || !sameDot(line, at+n, at+n+1, size)) {
		n++
	}
	return n
}

// PackLine appends one line as runs: a count byte n below 128 and one dot
// that stands n+1 times, or a count byte of 257-n and n dots as they are.
func PackLine(to, line []byte, size int) []byte {
	dots := len(line) / size
	for at := 0; at < dots; {
		if n := repeated(line, at, dots, size); n > 1 {
			to = append(to, byte(n-1)) // #nosec G115 -- a literal run is 1 to 128 dots
			to = append(to, line[at*size:(at+1)*size]...)
			at += n
			continue
		}
		n := literal(line, at, dots, size)
		if n == 1 {
			to = append(to, 0)
		} else {
			to = append(to, byte(257-n)) // #nosec G115 -- a run is 2 to 128 dots: 257-n is 129 to 255
		}
		to = append(to, line[at*size:(at+n)*size]...)
		at += n
	}
	return to
}

// Writer writes a file of pages.
type Writer struct {
	to     io.Writer
	format Format
	pages  int
	begun  int
}

// NewWriter begins a file of `pages` pages: its first bytes are written.
func NewWriter(to io.Writer, format Format, pages int) (*Writer, error) {
	_, err := to.Write(FileHeader(format, pages))
	return &Writer{to: to, format: format, pages: pages}, err
}

// WritePage writes one page: `line` fills the dots of row y, top first. Equal
// lines that follow one another are written once with their count.
func (w *Writer) WritePage(p Page, line func(y int, into []byte)) error {
	if p.Width <= 0 || p.Height <= 0 || p.DotsAnInch <= 0 {
		return ErrNoSize
	}
	if w.begun++; w.begun > w.pages {
		return ErrTooManyRows
	}
	if _, err := w.to.Write(PageHeader(w.format, p, w.pages)); err != nil {
		return err
	}
	return w.writeRows(p, line)
}

// writeRows packs the page's rows into groups of equal lines and writes them.
func (w *Writer) writeRows(p Page, line func(y int, into []byte)) error {
	size := p.BytesPerDot()
	held, next := make([]byte, p.Width*size), make([]byte, p.Width*size)
	packed := make([]byte, 0, 2*len(held))
	line(0, held)
	count := 1
	for y := 1; y <= p.Height; y++ {
		if y < p.Height {
			line(y, next)
		}
		if y < p.Height && count < repeatMost && string(next) == string(held) {
			count++
			continue
		}
		packed = PackLine(append(packed[:0], byte(count-1)), held, size)
		if _, err := w.to.Write(packed); err != nil {
			return err
		}
		held, next, count = next, held, 1
	}
	return nil
}
