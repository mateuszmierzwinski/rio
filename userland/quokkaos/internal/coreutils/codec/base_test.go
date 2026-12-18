package codec

import (
	"strings"
	"testing"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils/coretest"
)

// sentence is longer than one 76-column line once encoded.
const sentence = "hello world, this is a test of the base64 wrapping that goes past seventy six columns ok\n"

func TestBase64EncodeWrapsAt76(t *testing.T) {
	b := coretest.NewBench()
	r := b.Run(Tools()["base64"], sentence)
	want := "aGVsbG8gd29ybGQsIHRoaXMgaXMgYSB0ZXN0IG9mIHRoZSBiYXNlNjQgd3JhcHBpbmcgdGhhdCBn\n" +
		"b2VzIHBhc3Qgc2V2ZW50eSBzaXggY29sdW1ucyBvawo=\n"
	if r.Out != want || r.Status != 0 {
		t.Fatalf("got %q status %d", r.Out, r.Status)
	}
}

func TestBase64WrapOptions(t *testing.T) {
	b := coretest.NewBench()
	if r := b.Run(Tools()["base64"], sentence, "-w", "0"); strings.Contains(r.Out, "\n") || !strings.HasSuffix(r.Out, "vawo=") {
		t.Errorf("-w 0: %q", r.Out)
	}
	r := b.Run(Tools()["base64"], "hello world", "-w10")
	if r.Out != "aGVsbG8gd2\n9ybGQ=\n" {
		t.Errorf("-w10: %q", r.Out)
	}
	if r := b.Run(Tools()["base64"], "abc", "-w", "4"); r.Out != "YWJj\n" {
		t.Errorf("exact line: %q", r.Out)
	}
	if r := b.Run(Tools()["base64"], ""); r.Out != "" {
		t.Errorf("empty: %q", r.Out)
	}
}

func TestBase64Decode(t *testing.T) {
	b := coretest.NewBench()
	for in, want := range map[string]string{"aGVsbG8K\n": "hello\n", "aGVsbG8": "hello", "YQ==YQ==\n": "aa",
		"aGVs\nbG8K": "hello\n"} {
		if r := b.Run(Tools()["base64"], in, "-d"); r.Out != want || r.Status != 0 {
			t.Errorf("%q: %q status %d", in, r.Out, r.Status)
		}
	}
}

func TestBase64DecodeGarbage(t *testing.T) {
	b := coretest.NewBench()
	r := b.Run(Tools()["base64"], "aGV*sbG8K\n", "-d")
	if r.Out != "he" || r.Err != "base64: invalid input\n" || r.Status != 1 {
		t.Errorf("garbage: %+v", r)
	}
	if r := b.Run(Tools()["base64"], "aGV*sbG8K\n", "-di"); r.Out != "hello\n" || r.Status != 0 {
		t.Errorf("-i: %+v", r)
	}
	if r := b.Run(Tools()["base64"], "a", "--decode"); r.Status != 1 {
		t.Errorf("lone char: %+v", r)
	}
}

func TestBase32(t *testing.T) {
	b := coretest.NewBench()
	r := b.Run(Tools()["base32"], sentence)
	want := "NBSWY3DPEB3W64TMMQWCA5DINFZSA2LTEBQSA5DFON2CA33GEB2GQZJAMJQXGZJWGQQHO4TBOBYG\n" +
		"S3THEB2GQYLUEBTW6ZLTEBYGC43UEBZWK5TFNZ2HSIDTNF4CAY3PNR2W23TTEBXWWCQ=\n"
	if r.Out != want {
		t.Errorf("encode: %q", r.Out)
	}
	if r := b.Run(Tools()["base32"], want, "-d"); r.Out != sentence {
		t.Errorf("decode: %q", r.Out)
	}
	if r := b.Run(Tools()["base32"], "NBSWY3DP\n", "-d"); r.Out != "hello" {
		t.Errorf("unpadded: %q", r.Out)
	}
}

func TestBaseFileOperand(t *testing.T) {
	b := coretest.NewBench()
	b.FS.WriteFile("/f", "hello\n", 0o644)
	if r := b.Run(Tools()["base64"], "", "/f"); r.Out != "aGVsbG8K\n" {
		t.Errorf("file: %q", r.Out)
	}
	if r := b.Run(Tools()["base64"], "hi", "-"); r.Out != "aGk=\n" {
		t.Errorf("-: %q", r.Out)
	}
}

func TestBaseErrors(t *testing.T) {
	b := coretest.NewBench()
	if r := b.Run(Tools()["base64"], "", "/missing"); r.Status != 1 || r.Err != "base64: /missing: No such file or directory\n" {
		t.Errorf("missing: %+v", r)
	}
	if r := b.Run(Tools()["base64"], "", "a", "b"); r.Status != 2 ||
		r.Err != "base64: extra operand 'b'\nTry 'base64 --help' for more information.\n" {
		t.Errorf("extra: %+v", r)
	}
	if r := b.Run(Tools()["base64"], "", "-w", "x"); r.Status != 1 || r.Err != "base64: invalid wrap size: 'x'\n" {
		t.Errorf("wrap: %+v", r)
	}
	if r := b.Run(Tools()["base64"], "", "-q"); r.Status != 2 {
		t.Errorf("bad option: %+v", r)
	}
}
