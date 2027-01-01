package printing

import (
	"strings"
	"testing"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/ipp"
)

func TestNamesAndAddresses(t *testing.T) {
	for _, good := range []string{"desk", "Canon_TS5100-2", strings.Repeat("a", 63)} {
		if !ValidName(good) {
			t.Errorf("%q was refused", good)
		}
	}
	for _, bad := range []string{"", "a b", "a/b", "..", "p\n", strings.Repeat("a", 64), "drukarka-ł"} {
		if ValidName(bad) {
			t.Errorf("%q was taken", bad)
		}
	}
	for _, good := range []string{"ipp://printer/ipp/print", "http://10.0.0.9:631/ipp/print", "ipp://[fe80::1]/ipp"} {
		if !ValidURI(good) {
			t.Errorf("%q was refused", good)
		}
	}
	for _, bad := range []string{"", "printer", "file:///dev/null", "ipps://printer/ipp", "ipp://", "ipp://u:p@h/", "socket://h:9100", "ipp://h/\x00%zz"} {
		if ValidURI(bad) {
			t.Errorf("%q was taken", bad)
		}
	}
}

func TestADocumentIsToldByItsFirstBytes(t *testing.T) {
	cases := map[string]string{
		"%PDF-1.4": FormatPDF, "\xff\xd8\xff\xe0": FormatJPEG, "\x89PNG\r\n\x1a\n": FormatPNG,
		"RaS2Pwg": "image/pwg-raster", "UNIRAST\x00": "image/urf", "hello": FormatAuto, "": FormatAuto,
	}
	for first, want := range cases {
		if got := Sniff(FormatAuto, []byte(first)); got != want {
			t.Errorf("%q: %q, wanted %q", first, got, want)
		}
	}
	if Sniff("image/jpeg", []byte("%PDF")) != "image/jpeg" || Sniff("", []byte("%PDF")) != FormatPDF {
		t.Error("what the program said of the format was not kept, or no word was not taken as unknown")
	}
}

func TestAPrintersWordsAreMadeSafe(t *testing.T) {
	if got := printable("Model\x1b[2J\x00 X\n"); got != "Model[2J X" {
		t.Errorf("%q", got)
	}
	if got := printable(strings.Repeat("x", 500)); len(got) != 126 {
		t.Errorf("a long text was kept at %d", len(got))
	}
	for _, bad := range []string{"", "pdf", "image/png; rm -rf /", "IMAGE/PNG", "a/" + strings.Repeat("b", 80)} {
		if knownFormat(bad) {
			t.Errorf("%q was taken for a media type", bad)
		}
	}
}

func TestResolutionsAndURFWords(t *testing.T) {
	m := ipp.NewRequest(ipp.StatusOK, 1)
	m.Add(ipp.TagPrinter, "pwg-raster-document-resolution-supported", ipp.Resolution(600, 600), ipp.Resolution(300, 600), ipp.Resolution(1200, 1200))
	m.Add(ipp.TagPrinter, "urf-supported", ipp.Strings(ipp.TagKeyword, "W8", "SRGB24", "RS360-720")...)
	c := CapabilitiesOf(m)
	if len(c.Resolutions) != 2 || c.BestResolution() != 600 || !c.URFColour || c.URFDots != 360 || c.Colour {
		t.Fatalf("%+v", c)
	}
	if (Capabilities{}).BestResolution() != 300 {
		t.Fatal("a printer that names no resolution is sent 300")
	}
}

func TestRequestsToAPrinterNameWhatTheyAreFor(t *testing.T) {
	p := PrintRequest("ipp://p/ipp", 4, Job{User: "matt", Title: "t"}, "image/pwg-raster")
	if p.Code != ipp.OpPrintJob || p.Text("printer-uri") != "ipp://p/ipp" || p.Text("document-format") != "image/pwg-raster" || p.Text("job-name") != "t" {
		t.Fatalf("%+v", p)
	}
	j := JobRequest("ipp://p/ipp", 5, 77)
	if n, _ := j.Number("job-id"); j.Code != ipp.OpGetJobAttributes || n != 77 {
		t.Fatalf("%+v", j)
	}
}

func BenchmarkValidName(b *testing.B) {
	for b.Loop() {
		ValidName("Canon_TS5100-series")
	}
}

func BenchmarkValidURI(b *testing.B) {
	for b.Loop() {
		ValidURI("ipp://printer.example:631/ipp/print")
	}
}

func BenchmarkSniff(b *testing.B) {
	first := []byte("\x89PNG\r\n\x1a\n0000")
	for b.Loop() {
		Sniff(FormatAuto, first)
	}
}

func BenchmarkCapabilitiesOf(b *testing.B) {
	m := AttributesRequest("ipp://p/ipp", 1)
	for b.Loop() {
		CapabilitiesOf(m)
	}
}

func BenchmarkPrintable(b *testing.B) {
	for b.Loop() {
		printable("Canon TS5100 series")
	}
}
