package codec

import (
	"strings"
	"testing"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils/coretest"
)

// helloMD5 is md5sum's digest of "hello\n".
const helloMD5 = "b1946ac92492d2347c6235b4d2611184"

// emptyMD5 is md5sum's digest of nothing.
const emptyMD5 = "d41d8cd98f00b204e9800998ecf8427e"

// newHashBench is a bench holding "hello\n" at /a, plus names that need
// escaping.
func newHashBench() *coretest.Bench {
	b := coretest.NewBench()
	b.FS.WriteFile("/a", "hello\n", 0o644)
	b.FS.WriteFile(`/b\c`, "x", 0o644)
	b.FS.WriteFile("/n\nl", "y", 0o644)
	return b
}

func TestEveryDigestMatchesGNU(t *testing.T) {
	b := newHashBench()
	for name, want := range map[string]string{
		"md5sum":    helloMD5,
		"sha1sum":   "f572d396fae9206628714fb2ce00f72e94f2258f",
		"sha224sum": "2d6d67d91d0badcdd06cbbba1fe11538a68a37ec9c2e26457ceff12b",
		"sha256sum": "5891b5b522d5df086d0ff0b110fbd9d21bb4fc7163af34d08286a2e846f6be03",
		"sha384sum": "1d0f284efe3edea4b9ca3bd514fa134b17eae361ccc7a1eefeff801b9bd6604e01f21f6bf249ef030599f0c218f2ba8c",
		"sha512sum": "e7c22b994c59d9cf2b48e549b1e24666636045930d3da7c1acb299d1c3b7f931f94aae41edda2c2b207a36e10f8bcb8d45223e54878f5b316e7ce3b6bc019629",
	} {
		if r := b.Run(Tools()[name], "", "/a"); r.Out != want+"  /a\n" || r.Status != 0 {
			t.Errorf("%s: %+v", name, r)
		}
	}
	if _, ok := Tools()["b2sum"]; ok {
		t.Error("b2sum needs BLAKE2, which the standard library lacks")
	}
}

func TestDigestOutputForms(t *testing.T) {
	b := newHashBench()
	md5 := Tools()["md5sum"]
	cases := map[string]digestCase{
		"stdin":   {b.Run(md5, "hello\n"), helloMD5 + "  -\n"},
		"binary":  {b.Run(md5, "", "-b", "/a"), helloMD5 + " */a\n"},
		"tag":     {b.Run(md5, "", "--tag", "/a"), "MD5 (/a) = " + helloMD5 + "\n"},
		"escaped": {b.Run(md5, "", `/b\c`), `\9dd4e461268c8034f5c8564e155c67a6  /b\\c` + "\n"},
		"newline": {b.Run(md5, "", "/n\nl"), `\415290769594460e2e485922904f345d  /n\nl` + "\n"},
		"tagesc":  {b.Run(md5, "", "--tag", `/b\c`), `\MD5 (/b\\c) = 9dd4e461268c8034f5c8564e155c67a6` + "\n"},
	}
	for name, c := range cases {
		if c.got.Out != c.want {
			t.Errorf("%s: %q want %q", name, c.got.Out, c.want)
		}
	}
}

// digestCase pairs a run with the output it should have printed.
type digestCase struct {
	got  coretest.Result
	want string
}

func TestDigestOptionErrors(t *testing.T) {
	b := newHashBench()
	for args, msg := range map[string]string{
		"-c --tag":         "the --tag option is meaningless when verifying checksums",
		"-c -b":            "the --binary and --text options are meaningless when verifying checksums",
		"--tag -t":         "--tag does not support --text mode",
		"--status":         "the --status option is meaningful only when verifying checksums",
		"--quiet":          "the --quiet option is meaningful only when verifying checksums",
		"--strict":         "the --strict option is meaningful only when verifying checksums",
		"-w":               "the --warn option is meaningful only when verifying checksums",
		"--ignore-missing": "the --ignore-missing option is meaningful only when verifying checksums",
	} {
		r := b.Run(Tools()["md5sum"], "", append(strings.Fields(args), "/a")...)
		want := "md5sum: " + msg + "\nTry 'md5sum --help' for more information.\n"
		if r.Status != 2 || r.Err != want || r.Out != "" {
			t.Errorf("%s: %+v", args, r)
		}
	}
	if r := b.Run(Tools()["md5sum"], "", "-x"); r.Status != 2 {
		t.Errorf("bad option: %+v", r)
	}
	if r := b.Run(Tools()["md5sum"], "", "/nosuch", "/a"); r.Status != 1 ||
		r.Err != "md5sum: /nosuch: No such file or directory\n" || r.Out != helloMD5+"  /a\n" {
		t.Errorf("missing: %+v", r)
	}
}

// checkList is a list with a good line, an improper one, a mismatch and a
// missing file, as GNU's tests use.
const checkList = helloMD5 + "  /a\ngarbage\n" + emptyMD5 + "  /a\n" + emptyMD5 + "  /missing\n"

func TestCheckReportsAsGNU(t *testing.T) {
	b := newHashBench()
	b.FS.WriteFile("/l", checkList, 0o644)
	r := b.Run(Tools()["md5sum"], "", "-c", "/l")
	wantOut := "/a: OK\n/a: FAILED\n/missing: FAILED open or read\n"
	wantErr := "md5sum: /missing: No such file or directory\n" +
		"md5sum: WARNING: 1 line is improperly formatted\n" +
		"md5sum: WARNING: 1 listed file could not be read\n" +
		"md5sum: WARNING: 1 computed checksum did NOT match\n"
	if r.Out != wantOut || r.Err != wantErr || r.Status != 1 {
		t.Errorf("%+v", r)
	}
}

func TestCheckQuietStatusWarn(t *testing.T) {
	b := newHashBench()
	b.FS.WriteFile("/l", checkList, 0o644)
	if r := b.Run(Tools()["md5sum"], "", "-c", "--quiet", "/l"); r.Out != "/a: FAILED\n/missing: FAILED open or read\n" {
		t.Errorf("quiet: %q", r.Out)
	}
	r := b.Run(Tools()["md5sum"], "", "-c", "--status", "/l")
	if r.Out != "" || r.Err != "md5sum: /missing: No such file or directory\n" || r.Status != 1 {
		t.Errorf("status: %+v", r)
	}
	if r := b.Run(Tools()["md5sum"], "", "-c", "-w", "/l"); !strings.Contains(r.Err,
		"md5sum: /l: 2: improperly formatted MD5 checksum line\n") {
		t.Errorf("warn: %q", r.Err)
	}
}

func TestCheckStrictAndIgnoreMissing(t *testing.T) {
	b := newHashBench()
	b.FS.WriteFile("/ok", helloMD5+"  /a\nnot a line\n", 0o644)
	if r := b.Run(Tools()["md5sum"], "", "-c", "/ok"); r.Status != 0 {
		t.Errorf("improper lines alone: %+v", r)
	}
	if r := b.Run(Tools()["md5sum"], "", "-c", "--strict", "/ok"); r.Status != 1 {
		t.Errorf("strict: %+v", r)
	}
	b.FS.WriteFile("/gone", emptyMD5+"  /missing\n", 0o644)
	r := b.Run(Tools()["md5sum"], "", "-c", "--ignore-missing", "/gone")
	if r.Status != 1 || r.Err != "md5sum: /gone: no file was verified\n" {
		t.Errorf("ignore-missing: %+v", r)
	}
}

func TestCheckLineForms(t *testing.T) {
	b := newHashBench()
	list := "MD5 (/a) = " + helloMD5 + "\n" + strings.ToUpper(helloMD5) + "  /a\n" + helloMD5 + " /a\n" +
		helloMD5 + " */a\r\n" + `\9dd4e461268c8034f5c8564e155c67a6  /b\\c` + "\n"
	r := b.Run(Tools()["md5sum"], list, "-c")
	if r.Out != "/a: OK\n/a: OK\n/a: OK\n/a: OK\n\\/b\\\\c: OK\n" || r.Status != 0 {
		t.Errorf("%+v", r)
	}
}

func TestCheckNothingValid(t *testing.T) {
	b := newHashBench()
	r := b.Run(Tools()["md5sum"], "x\n", "-c")
	if r.Status != 1 || r.Err != "md5sum: 'standard input': no properly formatted checksum lines found\n" {
		t.Errorf("stdin: %+v", r)
	}
	if r := b.Run(Tools()["md5sum"], "", "-c", "/nosuch"); r.Status != 1 ||
		r.Err != "md5sum: /nosuch: No such file or directory\n" {
		t.Errorf("missing list: %+v", r)
	}
	sha := "SHA1 (/a) = " + helloMD5 + "\n"
	if r := b.Run(Tools()["md5sum"], sha, "-c"); r.Status != 1 {
		t.Errorf("another tool's tag: %+v", r)
	}
}
