// The panel end to end, black-box over real HTTP against the shipped
// composition: setup, sign-in, users, shares, browsing, a chunked upload
// sent out of order with a resend, and ranged downloads.
package e2e

import (
	"bytes"
	"crypto/rand"
	"fmt"
	"net/http"
	"os"
	"path/filepath"
	"strings"
	"testing"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/test/stack"
)

type listing struct {
	Perm    string `json:"perm"`
	Entries []struct {
		Name string `json:"name"`
		Size int64  `json:"size"`
		Dir  bool   `json:"dir"`
	} `json:"entries"`
}

type upload struct {
	ID        string `json:"id"`
	ChunkSize int64  `json:"chunk_size"`
	Received  int64  `json:"received"`
	Complete  bool   `json:"complete"`
}

func TestPanelEndToEnd(t *testing.T) {
	s := stack.New(t)
	anon := s.Client()
	if resp, _ := anon.Request(http.MethodGet, "/", nil, nil); resp.Header.Get("Location") != "/setup" {
		t.Fatal("a fresh install must send to setup")
	}
	admin, setup := s.Admin()
	if !setup.Admin || setup.S3.Secret == "" {
		t.Fatal("setup answer")
	}
	bob, _ := s.User(admin, "bob")
	s.MakeShare(admin, "media", "media", map[string]string{"bob": "write"})
	var l listing
	if st := bob.JSON(http.MethodGet, "/api/files/media?path=", nil, &l); st != http.StatusOK || l.Perm != "write" || len(l.Entries) != 0 {
		t.Fatalf("browse: %d %+v", st, l)
	}
	if st := bob.JSON(http.MethodPost, "/api/files/media/mkdir", map[string]string{"path": "films"}, nil); st != http.StatusOK {
		t.Fatalf("mkdir %d", st)
	}
	data := chunkedUpload(t, bob, "films/clip.mp4", 20<<20+12345)
	rangedDownload(t, bob, "/files/media/films/clip.mp4", data)
	if st := bob.JSON(http.MethodGet, "/api/files/media?path=films", nil, &l); st != http.StatusOK || len(l.Entries) != 1 || l.Entries[0].Size != int64(len(data)) {
		t.Fatalf("listing after upload: %+v", l)
	}
	resp, _ := bob.Request(http.MethodGet, "/watch?share=media&path=films/clip.mp4", nil, nil)
	if resp.StatusCode != http.StatusOK {
		t.Fatal("watch page")
	}
}

// chunkedUpload sends a random file of size in chunks, last first and one
// chunk twice, and answers its bytes.
func chunkedUpload(t *testing.T, c *stack.Client, path string, size int) []byte {
	t.Helper()
	data := make([]byte, size)
	_, _ = rand.Read(data)
	var up upload
	if st := c.JSON(http.MethodPost, "/api/uploads", map[string]any{"share": "media", "path": path, "size": size}, &up); st != http.StatusCreated {
		t.Fatalf("begin %d", st)
	}
	var starts []int64
	for off := int64(0); off < int64(size); off += up.ChunkSize {
		starts = append([]int64{off}, starts...)
	}
	starts = append(starts, starts[0])
	for _, off := range starts {
		end := min(off+up.ChunkSize, int64(size)) - 1
		h := map[string]string{"Content-Range": fmt.Sprintf("bytes %d-%d/%d", off, end, size)}
		if resp, b := c.Request(http.MethodPut, "/api/uploads/"+up.ID, h, bytes.NewReader(data[off:end+1])); resp.StatusCode != http.StatusOK {
			t.Fatalf("chunk %d: %d %s", off, resp.StatusCode, b)
		}
	}
	if st := c.JSON(http.MethodGet, "/api/uploads/"+up.ID, nil, &up); st != http.StatusOK || !up.Complete {
		t.Fatalf("status %+v", up)
	}
	if st := c.JSON(http.MethodPost, "/api/uploads/"+up.ID+"/complete", nil, nil); st != http.StatusOK {
		t.Fatalf("complete %d", st)
	}
	return data
}

// rangedDownload checks a whole download, a Range, and If-Range.
func rangedDownload(t *testing.T, c *stack.Client, url string, data []byte) {
	t.Helper()
	resp, body := c.Request(http.MethodGet, url, nil, nil)
	if resp.StatusCode != http.StatusOK || !bytes.Equal(body, data) || resp.Header.Get("Content-Type") != "video/mp4" {
		t.Fatalf("download: %d len %d %v", resp.StatusCode, len(body), resp.Header)
	}
	resp, body = c.Request(http.MethodGet, url, map[string]string{"Range": "bytes=1000-1999"}, nil)
	if resp.StatusCode != http.StatusPartialContent || !bytes.Equal(body, data[1000:2000]) {
		t.Fatalf("range: %d", resp.StatusCode)
	}
	lm := resp.Header.Get("Last-Modified")
	resp, body = c.Request(http.MethodGet, url, map[string]string{"Range": "bytes=0-9", "If-Range": lm}, nil)
	if resp.StatusCode != http.StatusPartialContent || len(body) != 10 {
		t.Fatal("If-Range with a current date must honour the range")
	}
	resp, _ = c.Request(http.MethodGet, url, map[string]string{"Range": "bytes=0-9", "If-Range": "Mon, 02 Jan 2006 15:04:05 GMT"}, nil)
	if resp.StatusCode != http.StatusOK {
		t.Fatal("If-Range with a stale date must send the whole file")
	}
}

func TestStreamedChunkedPutAndRestart(t *testing.T) {
	s := stack.New(t)
	admin, _ := s.Admin()
	s.MakeShare(admin, "docs", "docs", map[string]string{"admin": "write"})
	h := map[string]string{"Transfer-Encoding": "chunked"}
	resp, _ := admin.Request(http.MethodPut, "/files/docs/notes.txt", h, strings.NewReader(strings.Repeat("line\n", 1000)))
	if resp.StatusCode != http.StatusCreated {
		t.Fatalf("put %d", resp.StatusCode)
	}
	b, _ := os.ReadFile(filepath.Join(s.Data, "docs", "notes.txt"))
	if len(b) != 5000 {
		t.Fatalf("%d bytes", len(b))
	}
	if st, _ := os.Stat(filepath.Join(s.State, "config.json")); st.Mode().Perm() != 0o600 {
		t.Fatal("config.json mode")
	}
}
