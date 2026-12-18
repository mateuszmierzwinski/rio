package nanog

import (
	"errors"
	"io/fs"
	"strings"
	"testing"
)

// fakeTerminal reads typed keys and records what was drawn.
type fakeTerminal struct {
	keys  *strings.Reader
	drawn strings.Builder
}

func (f *fakeTerminal) Read(p []byte) (int, error)  { return f.keys.Read(p) }
func (f *fakeTerminal) Write(p []byte) (int, error) { return f.drawn.Write(p) }
func (f *fakeTerminal) Size() (int, int)            { return 10, 40 }

// fakeFiles is an in-memory filesystem.
type fakeFiles struct {
	data    map[string]string
	failing bool
}

func (f *fakeFiles) Read(path string) ([]byte, error) {
	if text, ok := f.data[path]; ok {
		return []byte(text), nil
	}
	return nil, fs.ErrNotExist
}

func (f *fakeFiles) Write(path string, data []byte) error {
	if f.failing {
		return errors.New("disk full")
	}
	f.data[path] = string(data)
	return nil
}

// session edits path in files with typed keys and returns the editor.
func session(t *testing.T, files *fakeFiles, path, typed string) (*Editor, *fakeTerminal) {
	t.Helper()
	term := &fakeTerminal{keys: strings.NewReader(typed)}
	e, err := newEditor(term, files, path)
	if err != nil {
		t.Fatal(err)
	}
	if err := e.Run(); err != nil {
		t.Fatal(err)
	}
	return e, term
}

func TestTypeSaveAndExit(t *testing.T) {
	files := &fakeFiles{data: map[string]string{}}
	e, _ := session(t, files, "new.txt", "hello\rworld\x0f\r\x18")
	if files.data["new.txt"] != "hello\nworld\n" || !e.quit {
		t.Fatalf("saved %q", files.data["new.txt"])
	}
}

func TestEditingAnExistingFile(t *testing.T) {
	files := &fakeFiles{data: map[string]string{"f": "line one\nline two\n"}}
	// Down, End, type, Up, Home, Delete x5, save, exit.
	session(t, files, "f", "\x1b[B\x1b[F!\x1b[A\x1b[H\x1b[3~\x1b[3~\x1b[3~\x1b[3~\x1b[3~\x0f\r\x18")
	if files.data["f"] != "one\nline two!\n" {
		t.Fatalf("%q", files.data["f"])
	}
}

func TestExitAsksAboutChanges(t *testing.T) {
	files := &fakeFiles{data: map[string]string{"f": "x\n"}}
	e, _ := session(t, files, "f", "y\x18n")
	if files.data["f"] != "x\n" || !e.quit {
		t.Fatalf("N discards: %q quit %v", files.data["f"], e.quit)
	}
	e, _ = session(t, files, "f", "y\x18Y\r")
	if files.data["f"] != "yx\n" || !e.quit {
		t.Fatalf("Y saves: %q", files.data["f"])
	}
	e, _ = session(t, files, "f", "z\x18\x03")
	if e.quit || files.data["f"] != "yx\n" {
		t.Fatal("^C at the question left or saved")
	}
}

func TestCutGathersAndPastes(t *testing.T) {
	files := &fakeFiles{data: map[string]string{"f": "a\nb\nc\nd\n"}}
	session(t, files, "f", "\x0b\x0b\x1b[B\x15\x0f\r\x18")
	if files.data["f"] != "c\na\nb\nd\n" {
		t.Fatalf("%q", files.data["f"])
	}
	_, term := session(t, &fakeFiles{data: map[string]string{}}, "g", "\x15\x18")
	if !strings.Contains(term.drawn.String(), "Cutbuffer is empty") {
		t.Fatal("pasting nothing said nothing")
	}
}

func TestSearchFindsAndWraps(t *testing.T) {
	files := &fakeFiles{data: map[string]string{"f": "alpha\nbeta\nalpha\n"}}
	e, _ := session(t, files, "f", "\x17alpha\r")
	if e.cur != (position{2, 0}) {
		t.Fatalf("first search at %v", e.cur)
	}
	e, term := session(t, files, "f", "\x17gamma\r")
	if e.cur != (position{0, 0}) || !strings.Contains(term.drawn.String(), "not found") {
		t.Fatal("a missing term moved or said nothing")
	}
}

func TestSaveCanBeRenamedOrCancelled(t *testing.T) {
	files := &fakeFiles{data: map[string]string{"f": "x\n"}}
	e, _ := session(t, files, "f", "\x0f\x7f2\r")
	if files.data["2"] != "x\n" || e.path != "2" {
		t.Fatalf("written as %q: %v", e.path, files.data)
	}
	e, _ = session(t, files, "f", "y\x0f\x03")
	if !e.modified || files.data["f"] != "x\n" {
		t.Fatal("a cancelled write wrote")
	}
	files.failing = true
	_, term := session(t, files, "f", "y\x0f\r")
	if !strings.Contains(term.drawn.String(), "disk full") {
		t.Fatal("a failed write said nothing")
	}
}

func TestMovementStaysInsideTheText(t *testing.T) {
	files := &fakeFiles{data: map[string]string{"f": "ab\nc\n"}}
	e, _ := session(t, files, "f", "\x1b[D\x1b[A\x1b[F\x1b[C\x1b[C\x1b[B\x1b[B\x1b[5~\x1b[6~")
	if e.cur.row < 0 || e.cur.row > 1 || e.cur.col > len(e.buf.lines[e.cur.row]) {
		t.Fatalf("cursor outside the text: %v", e.cur)
	}
	e, _ = session(t, files, "f", "\x1b[F\x1b[B")
	if e.cur != (position{1, 1}) {
		t.Fatalf("down from column 2 into a 1-rune line: %v", e.cur)
	}
}

func TestHelpPositionAndBackspaceAcrossLines(t *testing.T) {
	files := &fakeFiles{data: map[string]string{"f": "ab\ncd\n"}}
	_, term := session(t, files, "f", "\x07x\x03")
	if !strings.Contains(term.drawn.String(), "search forward") || !strings.Contains(term.drawn.String(), "line 1/2") {
		t.Fatal("help or position missing")
	}
	e, _ := session(t, files, "f", "\x1b[B\x7f")
	if e.buf.text() != "abcd\n" || e.cur != (position{0, 2}) {
		t.Fatalf("%q %v", e.buf.text(), e.cur)
	}
}

func TestLongLinesScrollAndNewBuffers(t *testing.T) {
	files := &fakeFiles{data: map[string]string{"f": strings.Repeat("x", 100) + "\n"}}
	e, _ := session(t, files, "f", "\x1b[F")
	if e.left == 0 {
		t.Fatal("the view did not follow the cursor right")
	}
	e, term := session(t, &fakeFiles{data: map[string]string{}}, "", "a\x18n")
	if !e.quit || !strings.Contains(term.drawn.String(), "New Buffer") {
		t.Fatal("an unnamed buffer")
	}
}
