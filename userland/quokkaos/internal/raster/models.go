// Package raster writes pages as the two raster formats printers without
// a driver take: PWG Raster (PWG 5102.4, what IPP Everywhere printers
// take) and Apple's URF (what AirPrint printers take); and fits a picture
// on a page. Pure: bytes out to a writer, no printer, no file (plan E5.7).
package raster

// Format is which of the two formats is written.
type Format int

// The formats, and the document format a printer names each by.
const (
	PWG Format = iota
	URF
)

// The names printers give the formats in document-format-supported.
const (
	MimePWG = "image/pwg-raster" // #nosec G101 -- a document format's name
	MimeURF = "image/urf"
)

// Page is one page's size in dots, how many dots an inch, and whether it
// is in colour (three bytes a dot, red green blue) or grey (one byte, 255 white).
type Page struct {
	Width, Height int
	DotsAnInch    int
	Colour        bool
	SizeName      string // the PWG name of the paper: "iso_a4_210x297mm"
}

// BytesPerDot is 3 in colour and 1 in grey.
func (p Page) BytesPerDot() int {
	if p.Colour {
		return 3
	}
	return 1
}

// Paper is a paper's size in hundredths of a millimetre, with its PWG name.
type Paper struct {
	Name          string
	Width, Height int
}

// The papers known by name; A4 is what is taken when a printer says nothing.
var (
	A4     = Paper{Name: "iso_a4_210x297mm", Width: 21000, Height: 29700}
	Letter = Paper{Name: "na_letter_8.5x11in", Width: 21590, Height: 27940}
)

// On gives the page of a paper at a resolution.
func (p Paper) On(dotsAnInch int, colour bool) Page {
	return Page{
		Width: p.Width * dotsAnInch / 2540, Height: p.Height * dotsAnInch / 2540,
		DotsAnInch: dotsAnInch, Colour: colour, SizeName: p.Name,
	}
}
