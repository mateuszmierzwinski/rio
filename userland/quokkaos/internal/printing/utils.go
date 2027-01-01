package printing

import (
	"bytes"
	"net/url"
	"strconv"
	"strings"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/ipp"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/raster"
)

const (
	attrPrinterURI   = "printer-uri"
	attrURFSupported = "urf-supported"
	nameMost         = 63
	formatsMost      = 64
	sniffBytes       = 16
)

// ValidName says whether a printer's name is one the service takes: it is
// used in addresses, so nothing but letters, digits, - and _.
func ValidName(name string) bool {
	if name == "" || len(name) > nameMost {
		return false
	}
	for _, r := range name {
		if !(r >= 'a' && r <= 'z' || r >= 'A' && r <= 'Z' || r >= '0' && r <= '9' || r == '-' || r == '_') {
			return false
		}
	}
	return true
}

// ValidURI says whether a printer's address is one the service will speak
// to: ipp or http, with a host, and no name and password in it.
func ValidURI(uri string) bool {
	u, err := url.Parse(uri)
	if err != nil || u.Host == "" || u.User != nil {
		return false
	}
	return u.Scheme == "ipp" || u.Scheme == "http"
}

// Sniff tells a document's format from its first bytes, and gives the
// format it was said to be when they say nothing.
func Sniff(said string, first []byte) string {
	kinds := []struct {
		begins []byte
		format string
	}{
		{[]byte("%PDF"), FormatPDF},
		{[]byte{0xff, 0xd8, 0xff}, FormatJPEG},
		{[]byte("\x89PNG\r\n\x1a\n"), FormatPNG},
		{[]byte("RaS2"), raster.MimePWG},
		{[]byte("UNIRAST\x00"), raster.MimeURF},
	}
	if said != "" && said != FormatAuto {
		return said
	}
	for _, k := range kinds {
		if bytes.HasPrefix(first, k.begins) {
			return k.format
		}
	}
	return FormatAuto
}

// knownFormat says whether a format's name is made of what a media type is
// made of: a printer's own words are never passed on otherwise.
func knownFormat(format string) bool {
	if format == "" || len(format) > nameMost || !strings.Contains(format, "/") {
		return false
	}
	for _, r := range format {
		if !(r >= 'a' && r <= 'z' || r >= '0' && r <= '9' || strings.ContainsRune("/-+.", r)) {
			return false
		}
	}
	return true
}

// Takes says whether the printer lists a format.
func (c Capabilities) Takes(format string) bool {
	for _, f := range c.Formats {
		if f == format {
			return true
		}
	}
	return false
}

// BestResolution gives the resolution raster pages are sent at: 300 dots
// an inch when the printer takes it, else the least it takes, else 300.
func (c Capabilities) BestResolution() int {
	best := 0
	for _, r := range c.Resolutions {
		if r == 300 {
			return r
		}
		if best == 0 || r < best {
			best = r
		}
	}
	if best == 0 {
		return 300
	}
	return best
}

// AttributesRequest asks a printer what it takes.
func AttributesRequest(uri string, id uint32) ipp.Message {
	m := ipp.NewRequest(ipp.OpGetPrinterAttributes, id)
	m.Add(ipp.TagOperation, attrPrinterURI, ipp.String(ipp.TagURI, uri))
	m.Add(ipp.TagOperation, "requested-attributes", ipp.Strings(ipp.TagKeyword,
		"document-format-supported", "pwg-raster-document-resolution-supported", "pwg-raster-document-type-supported",
		attrURFSupported, "printer-make-and-model", "printer-state", "printer-state-reasons")...)
	return m
}

// PrintRequest hands a printer a document of a format.
func PrintRequest(uri string, id uint32, j Job, format string) ipp.Message {
	m := ipp.NewRequest(ipp.OpPrintJob, id)
	m.Add(ipp.TagOperation, attrPrinterURI, ipp.String(ipp.TagURI, uri))
	m.Add(ipp.TagOperation, "requesting-user-name", ipp.String(ipp.TagName, j.User))
	m.Add(ipp.TagOperation, "job-name", ipp.String(ipp.TagName, j.Title))
	m.Add(ipp.TagOperation, "document-format", ipp.String(ipp.TagMimeType, format))
	return m
}

// JobRequest asks a printer how one of its jobs stands.
func JobRequest(uri string, id uint32, printerJob int32) ipp.Message {
	m := ipp.NewRequest(ipp.OpGetJobAttributes, id)
	m.Add(ipp.TagOperation, attrPrinterURI, ipp.String(ipp.TagURI, uri))
	m.Add(ipp.TagOperation, "job-id", ipp.Integer(printerJob))
	m.Add(ipp.TagOperation, "requested-attributes", ipp.Strings(ipp.TagKeyword, "job-state", "job-state-reasons", "job-state-message")...)
	return m
}

// resolutions reads the dots an inch of an attribute of resolutions: the ones that are square.
func resolutions(m ipp.Message, name string) []int {
	a, _ := m.Find(name)
	var dots []int
	for _, v := range a.Values {
		if across, down, err := v.DotsAnInch(); err == nil && across == down && across > 0 && across <= 2400 {
			dots = append(dots, int(across))
		}
	}
	return dots
}

// has says whether one of an attribute's values is this keyword.
func has(m ipp.Message, name, keyword string) bool {
	for _, v := range m.Texts(name) {
		if v == keyword {
			return true
		}
	}
	return false
}

// urfDots reads the resolution out of urf-supported ("RS300-600": the first one), 0 when it says none.
func urfDots(m ipp.Message) int {
	for _, v := range m.Texts(attrURFSupported) {
		if strings.HasPrefix(v, "RS") {
			first, _, _ := strings.Cut(v[2:], "-")
			if n, err := strconv.Atoi(first); err == nil && n > 0 && n <= 2400 {
				return n
			}
		}
	}
	return 0
}

// CapabilitiesOf reads what a printer answered about itself. Only what is
// understood is kept: formats that are media types, numbers within reason.
func CapabilitiesOf(m ipp.Message) Capabilities {
	c := Capabilities{
		Resolutions: resolutions(m, "pwg-raster-document-resolution-supported"),
		Colour:      has(m, "pwg-raster-document-type-supported", "srgb_8"),
		URFColour:   has(m, attrURFSupported, "SRGB24"),
		URFDots:     urfDots(m),
		Model:       printable(m.Text("printer-make-and-model")),
	}
	for _, f := range m.Texts("document-format-supported") {
		if knownFormat(f) && len(c.Formats) < formatsMost {
			c.Formats = append(c.Formats, f)
		}
	}
	c.State, _ = m.Number("printer-state")
	for _, r := range m.Texts("printer-state-reasons") {
		if len(c.Reasons) < formatsMost {
			c.Reasons = append(c.Reasons, printable(r))
		}
	}
	return c
}

// printable is a printer's own words made safe to show: what is no plain
// character is left out, and a long text is cut.
func printable(s string) string {
	var b strings.Builder
	for _, r := range s {
		if r >= 0x20 && r != 0x7f && b.Len() < 2*nameMost {
			b.WriteRune(r)
		}
	}
	return b.String()
}
