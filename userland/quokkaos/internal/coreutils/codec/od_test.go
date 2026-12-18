package codec

import (
	"strings"
	"testing"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils/coretest"
)

// odSample is the bytes every golden below dumps: text, controls, the
// high half and a short last line.
const odSample = "hello world\n\x00\x01\x7f\x80\xff\tabcdefgh"

// odGoldens is GNU od 9.10's output over odSample (LC_ALL=C), verbatim.
var odGoldens = []struct {
	args []string
	want string
}{
	{args: []string{}, want: "0000000 062550 066154 020157 067567 066162 005144 000400 100177\n0000020 004777 061141 062143 063145 064147\n0000032\n"},
	{args: []string{"-c"}, want: "0000000   h   e   l   l   o       w   o   r   l   d  \\n  \\0 001 177 200\n0000020 377  \\t   a   b   c   d   e   f   g   h\n0000032\n"},
	{args: []string{"-t", "a"}, want: "0000000   h   e   l   l   o  sp   w   o   r   l   d  nl nul soh del nul\n0000020 del  ht   a   b   c   d   e   f   g   h\n0000032\n"},
	{args: []string{"-A", "x", "-t", "x1z"}, want: "000000 68 65 6c 6c 6f 20 77 6f 72 6c 64 0a 00 01 7f 80  >hello world.....<\n000010 ff 09 61 62 63 64 65 66 67 68                    >..abcdefgh<\n00001a\n"},
	{args: []string{"-t", "d1", "-t", "u1"}, want: "0000000  104  101  108  108  111   32  119  111  114  108  100   10    0    1  127 -128\n         104  101  108  108  111   32  119  111  114  108  100   10    0    1  127  128\n0000020   -1    9   97   98   99  100  101  102  103  104\n         255    9   97   98   99  100  101  102  103  104\n0000032\n"},
	{args: []string{"-t", "x2", "-A", "n"}, want: " 6568 6c6c 206f 6f77 6c72 0a64 0100 807f\n 09ff 6261 6463 6665 6867\n"},
	{args: []string{"-t", "d4"}, want: "0000000  1819043176  1870078063   174353522 -2139160320\n0000020  1650526719  1717920867       26727\n0000032\n"},
	{args: []string{"-t", "x8"}, want: "0000000 6f77206f6c6c6568 807f01000a646c72\n0000020 66656463626109ff 0000000000006867\n0000032\n"},
	{args: []string{"-t", "u8"}, want: "0000000  8031924123371070824  9259120458583010418\n0000020  7378413942531492351                26727\n0000032\n"},
	{args: []string{"-t", "d8"}, want: "0000000  8031924123371070824 -9187623615126541198\n0000020  7378413942531492351                26727\n0000032\n"},
	{args: []string{"-t", "d2"}, want: "0000000  25960  27756   8303  28535  27762   2660    256 -32641\n0000020   2559  25185  25699  26213  26727\n0000032\n"},
	{args: []string{"-b"}, want: "0000000 150 145 154 154 157 040 167 157 162 154 144 012 000 001 177 200\n0000020 377 011 141 142 143 144 145 146 147 150\n0000032\n"},
	{args: []string{"-d"}, want: "0000000 25960 27756  8303 28535 27762  2660   256 32895\n0000020  2559 25185 25699 26213 26727\n0000032\n"},
	{args: []string{"-x"}, want: "0000000 6568 6c6c 206f 6f77 6c72 0a64 0100 807f\n0000020 09ff 6261 6463 6665 6867\n0000032\n"},
	{args: []string{"-o"}, want: "0000000 062550 066154 020157 067567 066162 005144 000400 100177\n0000020 004777 061141 062143 063145 064147\n0000032\n"},
	{args: []string{"-t", "x1", "-t", "x2", "-t", "d4", "-t", "a", "-t", "o1"}, want: "0000000  68  65  6c  6c  6f  20  77  6f  72  6c  64  0a  00  01  7f  80\n           6568    6c6c    206f    6f77    6c72    0a64    0100    807f\n             1819043176      1870078063       174353522     -2139160320\n          h   e   l   l   o  sp   w   o   r   l   d  nl nul soh del nul\n        150 145 154 154 157 040 167 157 162 154 144 012 000 001 177 200\n0000020  ff  09  61  62  63  64  65  66  67  68\n           09ff    6261    6463    6665    6867\n             1650526719      1717920867           26727\n        del  ht   a   b   c   d   e   f   g   h\n        377 011 141 142 143 144 145 146 147 150\n0000032\n"},
	{args: []string{"-t", "x1z", "-t", "d2"}, want: "0000000  68 65  6c 6c  6f 20  77 6f  72 6c  64 0a  00 01  7f 80  >hello world.....<\n         25960  27756   8303  28535  27762   2660    256 -32641\n0000020  ff 09  61 62  63 64  65 66  67 68                       >..abcdefgh<\n          2559  25185  25699  26213  26727\n0000032\n"},
	{args: []string{"-A", "d", "-j", "3", "-N", "9", "-c"}, want: "0000003   l   o       w   o   r   l   d  \\n\n0000012\n"},
	{args: []string{"-j", "0x4", "-N", "1k", "-c"}, want: "0000004   o       w   o   r   l   d  \\n  \\0 001 177 200 377  \\t   a   b\n0000024   c   d   e   f   g   h\n0000032\n"},
	{args: []string{"-w"}, want: "0000000 062550 066154 020157 067567 066162 005144 000400 100177 004777 061141 062143 063145 064147\n0000032\n"},
	{args: []string{"-w8", "-t", "x1"}, want: "0000000 68 65 6c 6c 6f 20 77 6f\n0000010 72 6c 64 0a 00 01 7f 80\n0000020 ff 09 61 62 63 64 65 66\n0000030 67 68\n0000032\n"},
	{args: []string{"-t", "dC", "-t", "xS"}, want: "0000000  104  101  108  108  111   32  119  111  114  108  100   10    0    1  127 -128\n             6568      6c6c      206f      6f77      6c72      0a64      0100      807f\n0000020   -1    9   97   98   99  100  101  102  103  104\n             09ff      6261      6463      6665      6867\n0000032\n"},
	{args: []string{"-t", "ax1", "-N", "4"}, want: "0000000   h   e   l   l\n         68  65  6c  6c\n0000004\n"},
	{args: []string{"-A", "x", "-t", "d8", "-t", "c"}, want: "000000             8031924123371070824            -9187623615126541198\n         h   e   l   l   o       w   o   r   l   d  \\n  \\0 001 177 200\n000010             7378413942531492351                           26727\n       377  \\t   a   b   c   d   e   f   g   h\n00001a\n"},
	{args: []string{"-t", "o4", "-t", "x2z"}, want: "0000000 15433062550 15735620157 01231066162 20037600400\n         6568  6c6c  206f  6f77  6c72  0a64  0100  807f  >hello world.....<\n0000020 14230204777 14631262143 00000064147\n         09ff  6261  6463  6665  6867                    >..abcdefgh<\n0000032\n"},
	{args: []string{"-N", "3", "-t", "x4z"}, want: "0000000 006c6568                             >hel<\n0000003\n"},
	{args: []string{"-t", "d", "-t", "x"}, want: "0000000  1819043176  1870078063   174353522 -2139160320\n           6c6c6568    6f77206f    0a646c72    807f0100\n0000020  1650526719  1717920867       26727\n           626109ff    66656463    00006867\n0000032\n"},
	{args: []string{"-c", "-x", "-w4"}, want: "0000000   h   e   l   l\n           6568    6c6c\n0000004   o       w   o\n           206f    6f77\n0000010   r   l   d  \\n\n           6c72    0a64\n0000014  \\0 001 177 200\n           0100    807f\n0000020 377  \\t   a   b\n           09ff    6261\n0000024   c   d   e   f\n           6463    6665\n0000030   g   h\n           6867\n0000032\n"},
}

// newODBench is a bench holding odSample at /o.
func newODBench() *coretest.Bench {
	b := coretest.NewBench()
	b.FS.WriteFile("/o", odSample, 0o644)
	return b
}

func TestODMatchesGNU(t *testing.T) {
	b := newODBench()
	for _, g := range odGoldens {
		r := b.Run(Tools()["od"], "", append(g.args, "/o")...)
		if r.Out != g.want || r.Status != 0 {
			t.Errorf("od %v:\n got %q\nwant %q\n%s", g.args, r.Out, g.want, r.Err)
		}
	}
}

func TestODRepeatedLines(t *testing.T) {
	b := newODBench()
	b.FS.WriteFile("/z", strings.Repeat("\x00", 64), 0o644)
	want := "0000000 000000 000000 000000 000000 000000 000000 000000 000000\n*\n0000100\n"
	if r := b.Run(Tools()["od"], "", "/z"); r.Out != want {
		t.Errorf("star: %q", r.Out)
	}
	if r := b.Run(Tools()["od"], "", "-v", "/z"); strings.Count(r.Out, "\n") != 5 || strings.Contains(r.Out, "*") {
		t.Errorf("-v: %q", r.Out)
	}
	want = "0000000 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00\n*\n" +
		"0000100 68 65 6c 6c 6f 20 77 6f 72 6c 64 0a 00 01 7f 80\n0000120 ff 09 61 62 63 64 65 66 67 68\n0000132\n"
	if r := b.Run(Tools()["od"], "", "-t", "x1", "/z", "/o"); r.Out != want {
		t.Errorf("combined input: %q", r.Out)
	}
}

func TestODStdinAndEmpty(t *testing.T) {
	b := newODBench()
	if r := b.Run(Tools()["od"], ""); r.Out != "0000000\n" || r.Status != 0 {
		t.Errorf("empty: %+v", r)
	}
	if r := b.Run(Tools()["od"], "", "-A", "n"); r.Out != "" {
		t.Errorf("empty -An: %q", r.Out)
	}
	if r := b.Run(Tools()["od"], "AB", "-c", "-"); r.Out != "0000000   A   B\n0000002\n" {
		t.Errorf("stdin: %q", r.Out)
	}
}

func TestODWidthWarning(t *testing.T) {
	b := newODBench()
	r := b.Run(Tools()["od"], "abcd", "-w3", "-t", "x2")
	if r.Err != "od: warning: invalid width 3; using 2 instead\n" || r.Out != "0000000 6261\n0000002 6463\n0000004\n" {
		t.Errorf("width: %+v", r)
	}
}

func TestODErrors(t *testing.T) {
	b := newODBench()
	for _, c := range []struct {
		args   []string
		err    string
		status int
	}{
		{[]string{"-j", "100", "/o"}, "od: cannot skip past end of combined input\n", 1},
		{[]string{"-A", "q", "/o"}, "od: invalid output address radix 'q'; it must be one character from [doxn]\n", 1},
		{[]string{"-t", "q", "/o"}, "od: invalid character 'q' in type string 'q'\n", 1},
		{[]string{"-t", "x3", "/o"}, "od: invalid type string 'x3';\nthis system doesn't provide a 3-byte integral type\n", 1},
		{[]string{"-j", "x", "/o"}, "od: invalid -j argument 'x'\n", 1},
		{[]string{"-N", "x", "/o"}, "od: invalid -N argument 'x'\n", 1},
		{[]string{"-w0", "/o"}, "od: invalid -w argument '0'\n", 1},
		{[]string{"-c", "/nosuch"}, "od: /nosuch: No such file or directory\n", 1},
	} {
		r := b.Run(Tools()["od"], "", c.args...)
		if r.Err != c.err || r.Status != c.status {
			t.Errorf("od %v: %+v", c.args, r)
		}
	}
	if r := b.Run(Tools()["od"], "", "-q"); r.Status != 2 {
		t.Errorf("bad option: %+v", r)
	}
}

func TestODMissingFileAmongOthers(t *testing.T) {
	b := newODBench()
	r := b.Run(Tools()["od"], "", "-c", "-N", "2", "/nosuch", "/o")
	if r.Out != "0000000   h   e\n0000002\n" || r.Status != 1 || !strings.Contains(r.Err, "/nosuch") {
		t.Errorf("%+v", r)
	}
}
