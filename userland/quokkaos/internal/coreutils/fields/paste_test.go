package fields

import (
	"testing"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils/coretest"
)

// pasteBench is a bench holding /p1 (1 2 3) and /p2 (a b).
func pasteBench() *coretest.Bench {
	b := newBench()
	b.FS.WriteFile("/p1", "1\n2\n3\n", 0o644)
	b.FS.WriteFile("/p2", "a\nb\n", 0o644)
	return b
}

func TestPasteParallel(t *testing.T) {
	b, paste := pasteBench(), Tools()["paste"]
	expect(t, b.Run(paste, "", "/p1", "/p2"), "1\ta\n2\tb\n3\t\n")
	expect(t, b.Run(paste, "", "-d", ",;", "/p1", "/p2", "/p1"), "1,a;1\n2,b;2\n3,;3\n")
	expect(t, b.Run(paste, "", "-d", `\0`, "/p1", "/p2"), "1a\n2b\n3\n")
	expect(t, b.Run(paste, "x\ny\nz\n", "-", "-"), "x\ty\nz\t\n")
}

func TestPasteSerial(t *testing.T) {
	b, paste := pasteBench(), Tools()["paste"]
	expect(t, b.Run(paste, "", "-s", "/p1", "/p2"), "1\t2\t3\na\tb\n")
	expect(t, b.Run(paste, "", "-s", "-d", `\n`, "/p1"), "1\n2\n3\n")
	expect(t, b.Run(paste, "", "-s"), "\n")
}

func TestPasteErrors(t *testing.T) {
	b, paste := pasteBench(), Tools()["paste"]
	expectFail(t, b.Run(paste, "", "-d", `a\`, "/p1"), 1, "paste: delimiter list ends with an unescaped backslash: 'a\\'\n")
	expectFail(t, b.Run(paste, "", "/p1", "/nofile"), 1, "paste: /nofile: No such file or directory\n")
	if r := b.Run(paste, "", "-Q"); r.Status != 2 {
		t.Errorf("bad option: status %d", r.Status)
	}
}
