package main

import (
	"bufio"
	"bytes"
	"context"
	"fmt"
	"io"
	"net"
	"net/http"
	"os"
	"path/filepath"
	"strings"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/ipp"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/printing"
)

const (
	answerMost  = 4 << 20 // bytes of a printer's answer that are read
	dialTimeout = 10 * time.Second
	// A page of raster is tens of megabytes and a printer takes it as fast as it prints.
	printTimeout = 15 * time.Minute
)

// httpTransport carries IPP over HTTP, as printers take it. It follows no
// redirect: a printer does not get to send a document somewhere else.
type httpTransport struct {
	client *http.Client
}

func newTransport() *httpTransport {
	return &httpTransport{client: &http.Client{
		Timeout:       printTimeout,
		CheckRedirect: func(*http.Request, []*http.Request) error { return http.ErrUseLastResponse },
		Transport: &http.Transport{
			DialContext:           (&net.Dialer{Timeout: dialTimeout}).DialContext,
			ResponseHeaderTimeout: printTimeout, DisableKeepAlives: true,
		},
	}}
}

// Do posts the request, the document after it, and reads the answer.
func (t *httpTransport) Do(ctx context.Context, uri string, request ipp.Message, document io.Reader) (ipp.Message, error) {
	body := io.Reader(bytes.NewReader(request.Encode()))
	if document != nil {
		body = io.MultiReader(body, document)
	}
	post, err := http.NewRequestWithContext(ctx, http.MethodPost, httpAddress(uri), body)
	if err != nil {
		return ipp.Message{}, err
	}
	post.Header.Set("Content-Type", "application/ipp")
	answer, err := t.client.Do(post)
	if err != nil {
		return ipp.Message{}, err
	}
	defer func() { _ = answer.Body.Close() }()
	if answer.StatusCode != http.StatusOK {
		return ipp.Message{}, fmt.Errorf("%w: HTTP %d", errPrinterHTTP, answer.StatusCode)
	}
	return ipp.Decode(io.LimitReader(answer.Body, answerMost))
}

// httpAddress is a printer's address as HTTP has it: ipp://host/path is
// http://host:631/path.
func httpAddress(uri string) string {
	rest, isIPP := strings.CutPrefix(uri, "ipp://")
	if !isIPP {
		return uri
	}
	host, path, _ := strings.Cut(rest, "/")
	if !strings.Contains(host, ":") || strings.HasSuffix(host, "]") {
		host += ":631"
	}
	return "http://" + host + "/" + path
}

// fileStore keeps the printers in a small file of lines:
//
//	default=<name>
//	printer=<name> <driver> <address>
type fileStore struct {
	path string
}

// Load reads the file; no file is no printers.
func (f fileStore) Load() ([]printing.Printer, string, error) {
	file, err := os.Open(f.path)
	if os.IsNotExist(err) {
		return nil, "", nil
	}
	if err != nil {
		return nil, "", err
	}
	defer func() { _ = file.Close() }()
	var printers []printing.Printer
	def := ""
	lines := bufio.NewScanner(file)
	for lines.Scan() {
		key, value, _ := strings.Cut(strings.TrimSpace(lines.Text()), "=")
		fields := strings.Fields(value)
		if key == "default" && len(fields) == 1 {
			def = fields[0]
		}
		if p := (printing.Printer{}); key == "printer" && len(fields) == 3 {
			p.Name, p.Driver, p.URI = fields[0], fields[1], fields[2]
			if printing.ValidName(p.Name) && printing.ValidURI(p.URI) {
				printers = append(printers, p)
			}
		}
	}
	return printers, def, lines.Err()
}

// Save writes the file whole, beside itself first, so that a reader never sees half of it.
func (f fileStore) Save(printers []printing.Printer, def string) error {
	var b strings.Builder
	fmt.Fprintf(&b, "# RIO's printers (gcupsd). lpadmin writes this file.\ndefault=%s\n", def)
	for _, p := range printers {
		fmt.Fprintf(&b, "printer=%s %s %s\n", p.Name, p.Driver, p.URI)
	}
	if err := os.MkdirAll(filepath.Dir(f.path), 0o755); err != nil { // #nosec G301 -- /etc/rio is the system's settings folder, read by every program
		return err
	}
	if err := os.WriteFile(f.path+".new", []byte(b.String()), 0o600); err != nil {
		return err
	}
	return os.Rename(f.path+".new", f.path)
}

// dirSpool keeps waiting documents as files of a directory only root reads.
type dirSpool struct {
	dir string
}

func (d dirSpool) name(job int, kind string) string {
	return filepath.Join(d.dir, fmt.Sprintf("%s%06d", kind, job))
}

// Put writes a job's document, and refuses one longer than most.
func (d dirSpool) Put(job int, document io.Reader, most int64) (int64, error) {
	if err := os.MkdirAll(d.dir, 0o700); err != nil {
		return 0, err
	}
	file, err := os.OpenFile(d.name(job, "d"), os.O_CREATE|os.O_WRONLY|os.O_TRUNC, 0o600)
	if err != nil {
		return 0, err
	}
	defer func() { _ = file.Close() }()
	n, err := io.Copy(file, io.LimitReader(document, most+1))
	if err == nil && n > most {
		err = printing.ErrTooLarge
	}
	return n, err
}

// Open gives a job's document to read.
func (d dirSpool) Open(job int) (io.ReadSeekCloser, error) {
	return os.Open(d.name(job, "d"))
}

// Work gives a file for what a driver makes of a job's document; the call it returns closes and removes it.
func (d dirSpool) Work(job int) (io.ReadWriteSeeker, func(), error) {
	file, err := os.OpenFile(d.name(job, "w"), os.O_CREATE|os.O_RDWR|os.O_TRUNC, 0o600)
	if err != nil {
		return nil, nil, err
	}
	return file, func() {
		_ = file.Close()
		_ = os.Remove(file.Name())
	}, nil
}

// Remove forgets a job's document.
func (d dirSpool) Remove(job int) {
	_ = os.Remove(d.name(job, "d"))
}

// wallClock is the system's clock.
type wallClock struct{}

func (wallClock) Now() time.Time { return time.Now() }

// Sleep waits, or returns at once when the context ends.
func (wallClock) Sleep(ctx context.Context, d time.Duration) {
	timer := time.NewTimer(d)
	defer timer.Stop()
	select {
	case <-ctx.Done():
	case <-timer.C:
	}
}
