package fileops

import (
	"testing"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils/coretest"
)

func TestTouchCreatesWithNow(t *testing.T) {
	b := coretest.NewBench()
	b.Sys.Clock = time.Date(2027, 1, 1, 0, 0, 0, 0, time.UTC)
	want(t, b.Run(touchTool{}, "", "/new"), 0, "", "")
	if !lstat(t, b, "/new").ModTime().Equal(b.Sys.Clock) || !metaOf(t, b, "/new").Atime.Equal(b.Sys.Clock) {
		t.Fatal("the times are not the system clock's")
	}
	want(t, b.Run(touchTool{}, "", "-c", "/none"), 0, "", "")
	if b.FS.Exists("/none") {
		t.Fatal("-c created a file")
	}
	want(t, b.Run(touchTool{}, "", "/no/dir/f"), 1, "", "touch: cannot touch '/no/dir/f': No such file or directory\n")
	want(t, b.Run(touchTool{}, ""), 1, "", "touch: missing file operand\nTry 'touch --help' for more information.\n")
	wantStatus(t, b.Run(touchTool{}, "", "-k", "/f"), 2)
}

func TestTouchDateAndStamp(t *testing.T) {
	b := coretest.NewBench()
	wantStatus(t, b.Run(touchTool{}, "", "-d", "2020-05-06 07:08:09", "/d"), 0)
	if !lstat(t, b, "/d").ModTime().Equal(time.Date(2020, 5, 6, 7, 8, 9, 0, time.UTC)) {
		t.Fatal("-d")
	}
	wantStatus(t, b.Run(touchTool{}, "", "-t", "199912312359.59", "/t"), 0)
	if !lstat(t, b, "/t").ModTime().Equal(time.Date(1999, 12, 31, 23, 59, 59, 0, time.UTC)) {
		t.Fatal("-t")
	}
	wantStatus(t, b.Run(touchTool{}, "", "-d", "@86400", "/e"), 0)
	if lstat(t, b, "/e").ModTime().Unix() != 86400 {
		t.Fatal("@epoch")
	}
	want(t, b.Run(touchTool{}, "", "-d", "soon", "/x"), 1, "", "touch: invalid date format 'soon'\n")
	want(t, b.Run(touchTool{}, "", "-t", "1", "/x"), 1, "", "touch: invalid date format '1'\n")
}

func TestTouchAccessOrModificationOnly(t *testing.T) {
	b := coretest.NewBench()
	b.FS.WriteFile("/f", "", 0o644)
	old := time.Date(2000, 1, 1, 0, 0, 0, 0, time.UTC)
	_ = b.FS.Chtimes("/f", old, old)
	wantStatus(t, b.Run(touchTool{}, "", "-a", "/f"), 0)
	if !lstat(t, b, "/f").ModTime().Equal(old) || !metaOf(t, b, "/f").Atime.Equal(b.Sys.Clock) {
		t.Fatal("-a")
	}
	_ = b.FS.Chtimes("/f", old, old)
	wantStatus(t, b.Run(touchTool{}, "", "-m", "/f"), 0)
	if !lstat(t, b, "/f").ModTime().Equal(b.Sys.Clock) || !metaOf(t, b, "/f").Atime.Equal(old) {
		t.Fatal("-m")
	}
}

func TestTouchReference(t *testing.T) {
	b := coretest.NewBench()
	b.FS.WriteFile("/ref", "", 0o644)
	at, mt := time.Date(2001, 1, 1, 0, 0, 0, 0, time.UTC), time.Date(2002, 2, 2, 0, 0, 0, 0, time.UTC)
	_ = b.FS.Chtimes("/ref", at, mt)
	wantStatus(t, b.Run(touchTool{}, "", "-r", "/ref", "/f"), 0)
	if !lstat(t, b, "/f").ModTime().Equal(mt) || !metaOf(t, b, "/f").Atime.Equal(at) {
		t.Fatal("-r")
	}
	want(t, b.Run(touchTool{}, "", "-r", "/none", "/f"), 1, "",
		"touch: failed to get attributes of '/none': No such file or directory\n")
	want(t, b.Run(touchTool{}, "", "-"), 0, "", "")
}
