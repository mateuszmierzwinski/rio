package fileinfo

import (
	"bytes"
	"strings"
	"testing"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils/coretest"
)

// zeroTool is mktemp drawing from a source of zero bytes: every name is
// all A's, so a test knows it in advance.
var zeroTool = mktempTool{random: bytes.NewReader(make([]byte, 1<<16))}

func TestMktempDefaultCreatesPrivateFileInTmp(t *testing.T) {
	b := coretest.NewBench()
	r := run(b, "mktemp")
	name := strings.TrimSuffix(r.Out, "\n")
	if r.Status != 0 || !strings.HasPrefix(name, "/tmp/tmp.") || len(name) != len("/tmp/tmp.")+10 {
		t.Fatalf("%+v", r)
	}
	info, err := b.FS.Lstat(name)
	if err != nil || !info.Mode().IsRegular() || info.Mode().Perm() != 0o600 {
		t.Fatalf("%v %v", info, err)
	}
}

func TestMktempDirectoryTemplateAndSuffix(t *testing.T) {
	b := coretest.NewBench()
	expect(t, b.Run(zeroTool, "", "-d", "/tmp/dXXX"), 0, "/tmp/dAAA\n")
	info, _ := b.FS.Lstat("/tmp/dAAA")
	if !info.IsDir() || info.Mode().Perm() != 0o700 {
		t.Fatalf("%v", info.Mode())
	}
	expect(t, (mktempTool{random: bytes.NewReader(make([]byte, 64))}).run(b, "/tmp/fXXX.txt"), 0, "/tmp/fAAA.txt\n")
	expect(t, (mktempTool{random: bytes.NewReader(make([]byte, 64))}).run(b, "--suffix=.c", "/tmp/gXXX"), 0, "/tmp/gAAA.c\n")
}

// run runs t on b.
func (t mktempTool) run(b *coretest.Bench, args ...string) coretest.Result {
	return b.Run(t, "", args...)
}

func TestMktempDirectoryOptions(t *testing.T) {
	b := coretest.NewBench()
	b.FS.MkdirAll("/var/x")
	b.FS.MkdirAll("/scratch")
	fresh := func() mktempTool { return mktempTool{random: bytes.NewReader(make([]byte, 64))} }
	expect(t, fresh().run(b, "-p", "/var/x", "aXXX"), 0, "/var/x/aAAA\n")
	expect(t, fresh().run(b, "--tmpdir=/var/x", "bXXX"), 0, "/var/x/bAAA\n")
	expect(t, fresh().run(b, "-t", "cXXX"), 0, "/tmp/cAAA\n")
	b.Environ = append(b.Environ, "TMPDIR=/scratch")
	expect(t, fresh().run(b, "-t", "-p", "/var/x", "dXXX"), 0, "/scratch/dAAA\n")
	expect(t, fresh().run(b, "--tmpdir", "eXXX"), 0, "/scratch/eAAA\n")
	expect(t, fresh().run(b, "-u", "fXXX"), 0, "fAAA\n")
	if b.FS.Exists("fAAA") {
		t.Error("-u created the file")
	}
}

func TestMktempTemplateErrors(t *testing.T) {
	b := coretest.NewBench()
	cases := map[string][]string{
		"too few X's in template: '/tmp/aXX'":                         {"/tmp/aXX"},
		"invalid template, contains directory separator: 'a/bXXX'":    {"-t", "a/bXXX"},
		"invalid suffix, contains directory separator: 'aXXX/b'":      {"aXXX/b"},
		"invalid template, with --tmpdir it may not be absolute":      {"-p", "/tmp", "/xXXX"},
		"with --suffix, template must end in X: '/tmp/aXXXb'":         {"--suffix=.c", "/tmp/aXXXb"},
		"failed to create file via template '/no/dir/XXX': No such f": {"/no/dir/XXX"},
	}
	for want, args := range cases {
		if r := run(b, "mktemp", args...); r.Status != 1 || !strings.Contains(r.Err, want) {
			t.Errorf("%v: %+v", args, r)
		}
	}
	if r := run(b, "mktemp", "-q", "/tmp/aXX"); r.Status != 1 || r.Err != "" {
		t.Errorf("-q: %+v", r)
	}
	if r := run(b, "mktemp", "aXXX", "bXXX"); r.Status != 2 {
		t.Errorf("%+v", r)
	}
	if r := run(b, "mktemp", "-Z"); r.Status != 2 {
		t.Errorf("%+v", r)
	}
}

func TestMktempNoUsableRandomness(t *testing.T) {
	b := coretest.NewBench()
	tool := mktempTool{random: bytes.NewReader(bytes.Repeat([]byte{0xff}, 1<<16))}
	if r := tool.run(b, "/tmp/aXXX"); r.Status != 1 || !strings.Contains(r.Err, errBadRandom.Error()) {
		t.Fatalf("%+v", r)
	}
	if r := (mktempTool{random: bytes.NewReader(nil)}).run(b, "/tmp/aXXX"); r.Status != 1 {
		t.Fatalf("%+v", r)
	}
}
