package printing

import (
	"image"
	_ "image/jpeg" // a document that is a JPEG picture
	_ "image/png"  // or a PNG one
	"io"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/raster"
)

const (
	marginHundredths = 25        // of an inch: a picture is kept this far from the paper's edges
	pictureDotsMost  = 120000000 // dots of a picture that is decoded: 120 million
)

// rawDriver sends a document as it is.
type rawDriver struct{}

// Convert copies the document and says the format it came in.
func (rawDriver) Convert(document io.ReadSeeker, format string, _ Capabilities, to io.Writer) (string, error) {
	_, err := io.Copy(to, document)
	return format, err
}

// everywhereDriver speaks to printers that need no driver of their maker's
// (IPP Everywhere, AirPrint): a document the printer takes is sent as it
// is, and a picture is made into raster pages for one that does not take
// pictures.
type everywhereDriver struct{}

// Convert sends what the printer takes as it is; a picture otherwise as
// PWG Raster, or URF for a printer that takes only that.
func (d everywhereDriver) Convert(document io.ReadSeeker, format string, caps Capabilities, to io.Writer) (string, error) {
	first := make([]byte, sniffBytes)
	n, _ := io.ReadFull(document, first)
	if _, err := document.Seek(0, io.SeekStart); err != nil {
		return "", err
	}
	format = Sniff(format, first[:n])
	picture := format == FormatJPEG || format == FormatPNG
	switch {
	case picture && caps.Takes(raster.MimePWG):
		return raster.MimePWG, d.rasterise(document, to, raster.PWG, caps.BestResolution(), caps.Colour)
	case picture && caps.Takes(raster.MimeURF):
		return raster.MimeURF, d.rasterise(document, to, raster.URF, urfResolution(caps), caps.URFColour)
	case caps.Takes(format):
		_, err := io.Copy(to, document)
		return format, err
	}
	return "", ErrFormat
}

// urfResolution is what URF pages are sent at: what the printer says, else 300.
func urfResolution(caps Capabilities) int {
	if caps.URFDots != 0 {
		return caps.URFDots
	}
	return 300
}

// rasterise writes a picture as one raster page of A4: turned to fill the
// page, in the middle, grey when it has no colour or the printer takes none.
func (everywhereDriver) rasterise(document io.ReadSeeker, to io.Writer, format raster.Format, dots int, colour bool) error {
	picture, err := decode(document)
	if err != nil {
		return ErrFormat
	}
	page := raster.A4.On(dots, colour && !raster.IsGrey(picture))
	fitted, err := raster.Fit(raster.Upright(picture, page), page, dots*marginHundredths/100)
	if err != nil {
		return ErrFormat
	}
	w, err := raster.NewWriter(to, format, 1)
	if err != nil {
		return err
	}
	return w.WritePage(page, fitted.Line)
}

// decode reads a picture, refusing one whose size in dots is beyond any
// camera's: a small file can say it is a picture of any size.
func decode(document io.ReadSeeker) (image.Image, error) {
	config, _, err := image.DecodeConfig(document)
	if err != nil || config.Width <= 0 || config.Height <= 0 || config.Width*config.Height > pictureDotsMost {
		return nil, ErrFormat
	}
	if _, err := document.Seek(0, io.SeekStart); err != nil {
		return nil, err
	}
	picture, _, err := image.Decode(document)
	return picture, err
}

// Drivers gives the drivers by the names lpadmin -m takes.
func Drivers() map[string]Driver {
	return map[string]Driver{DriverEverywhere: everywhereDriver{}, DriverRaw: rawDriver{}}
}
