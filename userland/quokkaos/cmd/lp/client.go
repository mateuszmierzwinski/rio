package main

import (
	"bytes"
	"fmt"
	"io"
	"net/http"
	"os"
	"strings"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/ipp"
)

const answerMost = 4 << 20

// client speaks IPP to the print service on this machine.
type client struct {
	server    string // host:port
	tokenPath string // the administrator's word, when this user may read it
	requests  uint32
}

// printerURI is a printer's address at the service; no name is the service itself (its default printer).
func (c *client) printerURI(name string) string {
	if name == "" {
		return "ipp://" + c.server + "/"
	}
	return "ipp://" + c.server + "/printers/" + name
}

// request begins a request about a printer, in this user's name.
func (c *client) request(op uint16, printer string) ipp.Message {
	c.requests++
	m := ipp.NewRequest(op, c.requests)
	m.Add(ipp.TagOperation, "printer-uri", ipp.String(ipp.TagURI, c.printerURI(printer)))
	m.Add(ipp.TagOperation, "requesting-user-name", ipp.String(ipp.TagName, userName()))
	return m
}

func userName() string {
	if name := os.Getenv("USER"); name != "" {
		return name
	}
	return "root"
}

// Ask posts the request and reads the answer. The administrator's word is
// sent when this user can read it, which only root can.
func (c *client) Ask(request ipp.Message, document io.Reader) (ipp.Message, error) {
	body := io.Reader(bytes.NewReader(request.Encode()))
	if document != nil {
		body = io.MultiReader(body, document)
	}
	post, err := http.NewRequest(http.MethodPost, "http://"+c.server+"/", body)
	if err != nil {
		return ipp.Message{}, err
	}
	post.Header.Set("Content-Type", "application/ipp")
	if word, err := os.ReadFile(c.tokenPath); err == nil {
		post.Header.Set("Authorization", "Local "+strings.TrimSpace(string(word)))
	}
	answer, err := (&http.Client{Timeout: 5 * time.Minute}).Do(post)
	if err != nil {
		return ipp.Message{}, errNoService
	}
	defer func() { _ = answer.Body.Close() }()
	m, err := ipp.Decode(io.LimitReader(answer.Body, answerMost))
	if err != nil {
		return ipp.Message{}, err
	}
	if m.Code >= ipp.StatusBadRequest {
		return m, fmt.Errorf("%w: %s", errRefused, m.Text("status-message"))
	}
	return m, nil
}
