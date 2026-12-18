package stack

import (
	"net/http"
	"os"
	"path/filepath"
	"sync"
)

// lockedWriter serialises writes to the log buffer.
type lockedWriter struct {
	mu sync.Mutex
	w  interface{ Write([]byte) (int, error) }
}

func (l *lockedWriter) Write(p []byte) (int, error) {
	l.mu.Lock()
	defer l.mu.Unlock()
	return l.w.Write(p)
}

// Credentials is a user's name and password.
type Credentials struct {
	Name     string `json:"name"`
	Password string `json:"password"`
}

// S3 is a one-time key pair as the API answers it.
type S3 struct {
	AccessKey string `json:"access_key"`
	Secret    string `json:"secret"`
}

// SetupAnswer is the answer to setup.
type SetupAnswer struct {
	User  string `json:"user"`
	Admin bool   `json:"admin"`
	S3    S3     `json:"s3"`
}

// UserAnswer is the answer to creating a user.
type UserAnswer struct {
	S3 S3 `json:"s3"`
}

// Share is a share as the API takes it.
type Share struct {
	Name      string            `json:"name"`
	Drive     string            `json:"drive"`
	Path      string            `json:"path"`
	Protocols []string          `json:"protocols"`
	Grants    map[string]string `json:"grants"`
}

// Admin runs first-run setup and answers the administrator's browser.
func (s *Stack) Admin() (*Client, SetupAnswer) {
	s.T.Helper()
	c := s.Client()
	var a SetupAnswer
	if st := c.JSON(http.MethodPost, "/api/setup", Credentials{"admin", "admin-password"}, &a); st != http.StatusCreated {
		s.T.Fatalf("setup: %d", st)
	}
	return c, a
}

// User creates a user (as admin) and signs them in on a new browser.
func (s *Stack) User(admin *Client, name string) (*Client, UserAnswer) {
	s.T.Helper()
	var u UserAnswer
	body := map[string]any{"name": name, "password": name + "-password", "admin": false}
	if st := admin.JSON(http.MethodPost, "/api/users", body, &u); st != http.StatusCreated {
		s.T.Fatalf("create %s: %d", name, st)
	}
	return s.Login(name, name+"-password"), u
}

// Login signs in on a new browser.
func (s *Stack) Login(name, password string) *Client {
	s.T.Helper()
	c := s.Client()
	if st := c.JSON(http.MethodPost, "/api/session", Credentials{name, password}, nil); st != http.StatusOK {
		s.T.Fatalf("login %s: %d", name, st)
	}
	return c
}

// MakeShare makes directory dir on the drive and a share of it over HTTP.
func (s *Stack) MakeShare(admin *Client, name, dir string, grants map[string]string) {
	s.T.Helper()
	if err := os.MkdirAll(filepath.Join(s.Data, dir), 0o750); err != nil {
		s.T.Fatal(err)
	}
	sh := Share{Name: name, Drive: DriveID, Path: dir, Protocols: []string{"http"}, Grants: grants}
	if st := admin.JSON(http.MethodPost, "/api/shares", sh, nil); st != http.StatusCreated {
		s.T.Fatalf("share %s: %d", name, st)
	}
}
