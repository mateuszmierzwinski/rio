package main

import (
	"context"
	"errors"
	"io"
	"net/http"
	"net/http/httptest"
	"os"
	"path/filepath"
	"strings"
	"testing"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/ipp"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/printing"
)

func TestAPrintersAddressAsHTTPHasIt(t *testing.T) {
	cases := map[string]string{
		"ipp://printer/ipp/print":      "http://printer:631/ipp/print",
		"ipp://printer:8631/ipp/print": "http://printer:8631/ipp/print",
		"ipp://[fe80::1]/ipp":          "http://[fe80::1]:631/ipp",
		"http://printer:631/ipp/print": "http://printer:631/ipp/print",
	}
	for uri, want := range cases {
		if got := httpAddress(uri); got != want {
			t.Errorf("%s: %s, wanted %s", uri, got, want)
		}
	}
}

func TestThePrintersFileIsWrittenAndReadBackAndItsBadLinesLeftOut(t *testing.T) {
	path := filepath.Join(t.TempDir(), "etc", "printers.conf")
	store := fileStore{path: path}
	if printers, def, err := store.Load(); err != nil || len(printers) != 0 || def != "" {
		t.Fatalf("no file: %v %v %q", printers, err, def)
	}
	want := []printing.Printer{{Name: "desk", URI: "ipp://p/ipp/print", Driver: "everywhere"}, {Name: "attic", URI: "http://q:631/", Driver: "raw"}}
	if err := store.Save(want, "attic"); err != nil {
		t.Fatal(err)
	}
	printers, def, err := store.Load()
	if err != nil || def != "attic" || len(printers) != 2 || printers[1] != want[1] {
		t.Fatalf("%+v %q %v", printers, def, err)
	}
	_ = os.WriteFile(path, []byte("printer=../x everywhere ipp://p/\nprinter=ok everywhere file:///etc\nprinter=short\nnoise\ndefault=desk\n"), 0o644)
	if printers, def, _ := store.Load(); len(printers) != 0 || def != "desk" {
		t.Fatalf("bad lines were taken: %+v", printers)
	}
}

func TestTheSpoolKeepsADocumentForRootAloneAndRefusesALongOne(t *testing.T) {
	spool := dirSpool{dir: filepath.Join(t.TempDir(), "spool")}
	n, err := spool.Put(7, strings.NewReader("a document"), 100)
	if err != nil || n != 10 {
		t.Fatalf("%d %v", n, err)
	}
	info, _ := os.Stat(spool.name(7, "d"))
	if info.Mode().Perm() != 0o600 {
		t.Fatalf("the document can be read by others: %v", info.Mode())
	}
	file, _ := spool.Open(7)
	back, _ := io.ReadAll(file)
	_ = file.Close()
	if string(back) != "a document" {
		t.Fatalf("%q", back)
	}
	work, done, err := spool.Work(7)
	if err != nil {
		t.Fatal(err)
	}
	_, _ = work.Write([]byte("made"))
	_, _ = work.Seek(0, io.SeekStart)
	made, _ := io.ReadAll(work)
	done()
	if _, gone := os.Stat(spool.name(7, "w")); string(made) != "made" || !os.IsNotExist(gone) {
		t.Fatal("the work file was not read back or not removed")
	}
	spool.Remove(7)
	if _, err := spool.Open(7); err == nil {
		t.Fatal("a removed document was opened")
	}
	if _, err := spool.Put(8, strings.NewReader("too long a document"), 5); !errors.Is(err, printing.ErrTooLarge) {
		t.Fatalf("a long document: %v", err)
	}
}

func TestThePrinterIsNotFollowedElsewhereAndItsErrorsAreErrors(t *testing.T) {
	elsewhere := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		t.Error("the document went where the printer pointed")
	}))
	defer elsewhere.Close()
	printer := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		if r.URL.Path == "/moved" {
			http.Redirect(w, r, elsewhere.URL, http.StatusTemporaryRedirect)
			return
		}
		http.Error(w, "busy", http.StatusServiceUnavailable)
	}))
	defer printer.Close()
	transport := newTransport()
	request := ipp.NewRequest(ipp.OpGetPrinterAttributes, 1)
	if _, err := transport.Do(context.Background(), printer.URL+"/moved", request, strings.NewReader("secret document")); !errors.Is(err, errPrinterHTTP) {
		t.Fatalf("a redirect: %v", err)
	}
	if _, err := transport.Do(context.Background(), printer.URL+"/", request, nil); !errors.Is(err, errPrinterHTTP) {
		t.Fatalf("an HTTP error: %v", err)
	}
	if _, err := transport.Do(context.Background(), "http://127.0.0.1:1/", request, nil); err == nil {
		t.Fatal("nobody answered, and no error")
	}
}

func TestTheAdministratorsWordIsRootsFileAndTheDoorIsThisMachinesOnly(t *testing.T) {
	path := filepath.Join(t.TempDir(), "run", "admin")
	token, err := newFileToken(path)
	if err != nil {
		t.Fatal(err)
	}
	written, _ := os.ReadFile(path)
	info, _ := os.Stat(path)
	if string(written) != token.Token() || len(token.Token()) != 48 || info.Mode().Perm() != 0o600 {
		t.Fatalf("token %q, mode %v", written, info.Mode())
	}
	if other, _ := newFileToken(path); other.Token() == string(written) || other.Token() != token.Token() {
		t.Fatal("two starts made the same word, or the word is kept somewhere but in the file")
	}
	if _ = os.Remove(path); token.Token() != "" {
		t.Fatal("a word with no file behind it")
	}
	if loopbackOnly("127.0.0.1:631") != nil || loopbackOnly("[::1]:631") != nil {
		t.Fatal("a loopback address was refused")
	}
	for _, open := range []string{"0.0.0.0:631", ":631", "192.168.1.5:631", "localhost:631", "nonsense"} {
		if loopbackOnly(open) == nil {
			t.Errorf("%s was taken", open)
		}
	}
}
