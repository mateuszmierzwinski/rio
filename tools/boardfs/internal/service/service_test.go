package service

import (
	"bytes"
	"errors"
	"fmt"
	"io"
	"strings"
	"testing"
)

// A fake Files, so the protocol's logic is tested without a filesystem —
// which is the point of the port: the board's kernel lacks syscalls that the
// real adapter needs, and none of that should reach these tests.
type fakeFiles struct {
	entries  []Entry
	contents map[string]string
	created  map[string]string
	refuse   error
	made     []string
	removed  []string
}

func (f *fakeFiles) List(string) ([]Entry, error) {
	if f.refuse != nil {
		return nil, f.refuse
	}
	return f.entries, nil
}

func (f *fakeFiles) Stat(p string) (Info, error) {
	if f.refuse != nil {
		return Info{}, f.refuse
	}
	body, ok := f.contents[p]
	if !ok {
		return Info{}, errors.New("no such file")
	}
	return Info{Size: int64(len(body)), Mode: 0o644, Digest: "deadbeef"}, nil
}

func (f *fakeFiles) Open(p string) (io.ReadCloser, error) {
	body, ok := f.contents[p]
	if !ok {
		return nil, errors.New("no such file")
	}
	return io.NopCloser(strings.NewReader(body)), nil
}

type sink struct {
	name string
	buf  bytes.Buffer
	back *fakeFiles
}

func (s *sink) Write(p []byte) (int, error) { return s.buf.Write(p) }
func (s *sink) Close() error {
	s.back.created[s.name] = s.buf.String()
	return nil
}

func (f *fakeFiles) Create(p string) (io.WriteCloser, error) {
	if f.refuse != nil {
		return nil, f.refuse
	}
	return &sink{name: p, back: f}, nil
}

func (f *fakeFiles) Mkdir(p string) error  { f.made = append(f.made, p); return f.refuse }
func (f *fakeFiles) Remove(p string) error { f.removed = append(f.removed, p); return f.refuse }

type fixedClock struct{}

func (fixedClock) UptimeNanos() int64 { return 1500000000 }

func run(t *testing.T, files *fakeFiles, input string) string {
	t.Helper()
	if files.contents == nil {
		files.contents = map[string]string{}
	}
	if files.created == nil {
		files.created = map[string]string{}
	}
	var out bytes.Buffer
	rw := struct {
		io.Reader
		io.Writer
	}{strings.NewReader(input), &out}
	if err := New(files, fixedClock{}).Serve(rw); err != nil {
		t.Fatalf("Serve: %v", err)
	}
	return out.String()
}

func TestPingAnswersWithoutTouchingTheFilesystem(t *testing.T) {
	// `refuse` makes every filesystem call fail; PING must still answer,
	// because "is the board up" has to be separable from "is the disk ok".
	files := &fakeFiles{refuse: errors.New("the disk is on fire")}
	got := run(t, files, "PING\n")
	if got != "OK 1500000000\n" {
		t.Fatalf("PING answered %q", got)
	}
}

func TestListStatesItsCountBeforeItsLines(t *testing.T) {
	files := &fakeFiles{entries: []Entry{
		{Name: "var", IsDir: true, Size: 0},
		{Name: "hello.txt", Size: 44},
	}}
	got := run(t, files, "LIST /\n")
	want := "OK 2\nd 0 var\nf 44 hello.txt\n"
	if got != want {
		t.Fatalf("LIST answered %q, wanted %q", got, want)
	}
}

// A GET sends exactly the length it announced, so a reader can tell a
// truncated transfer from a complete one.
func TestGetSendsExactlyTheAnnouncedLength(t *testing.T) {
	files := &fakeFiles{contents: map[string]string{"/a": "0123456789"}}
	got := run(t, files, "GET /a\n")
	if got != "OK 10\n0123456789" {
		t.Fatalf("GET answered %q", got)
	}
}

func TestAPutIsStoredWhole(t *testing.T) {
	files := &fakeFiles{}
	got := run(t, files, "PUT /dst 5\nhello")
	if got != "OK\n" {
		t.Fatalf("PUT answered %q", got)
	}
	if files.created["/dst"] != "hello" {
		t.Fatalf("stored %q", files.created["/dst"])
	}
}

// **A refused PUT must still drain its body.** The client has already begun
// sending, so bytes left in the stream would be parsed as the next command —
// on a service that writes files, that is the worst failure available.
func TestARefusedPutDoesNotLeaveItsBodyInTheStream(t *testing.T) {
	files := &fakeFiles{refuse: errors.New("read-only")}
	got := run(t, files, "PUT /dst 11\nPING      \nPING\n")
	// Two replies: the refusal, and the answer to the *real* PING that
	// followed the body. If the body were left in the stream the embedded
	// "PING" would be answered too, giving three.
	if strings.Count(got, "\n") != 2 {
		t.Fatalf("expected two replies, got %q", got)
	}
	if !strings.HasPrefix(got, "ERR ") {
		t.Fatalf("the PUT was not refused: %q", got)
	}
}

func TestAnUnknownCommandIsRefusedAndTheConnectionSurvives(t *testing.T) {
	files := &fakeFiles{}
	got := run(t, files, "FLY /\nPING\n")
	if !strings.HasPrefix(got, "ERR ") || !strings.Contains(got, "OK 1500000000") {
		t.Fatalf("answered %q", got)
	}
}

func TestGettingADirectoryIsRefusedRatherThanStreamed(t *testing.T) {
	files := &fakeFiles{}
	files.contents = map[string]string{}
	svc := New(&dirFiles{}, fixedClock{})
	var out bytes.Buffer
	rw := struct {
		io.Reader
		io.Writer
	}{strings.NewReader("GET /var\n"), &out}
	if err := svc.Serve(rw); err != nil {
		t.Fatal(err)
	}
	if !strings.HasPrefix(out.String(), "ERR ") {
		t.Fatalf("a directory was served as a file: %q", out.String())
	}
}

// A Files whose only entry is a directory, for the case above.
type dirFiles struct{ fakeFiles }

func (d *dirFiles) Stat(string) (Info, error) {
	return Info{IsDir: true, Mode: 0o40755}, nil
}

func TestStatReportsSizeModeAndDigest(t *testing.T) {
	files := &fakeFiles{contents: map[string]string{"/a": "abc"}}
	got := run(t, files, "STAT /a\n")
	if got != fmt.Sprintf("OK 3 0%o deadbeef\n", 0o644) {
		t.Fatalf("STAT answered %q", got)
	}
}
