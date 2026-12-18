package api

import (
	"net/http"
	"net/http/httptest"
	"os"
	"path/filepath"
	"strings"
	"testing"
)

func putChunk(h *harness, cookie, id, rangeHdr, body string) *httptest.ResponseRecorder {
	req := httptest.NewRequest(http.MethodPut, "/api/uploads/"+id, strings.NewReader(body))
	req.Header.Set("X-FSSD", "1")
	req.Header.Set("Content-Range", rangeHdr)
	req.AddCookie(&http.Cookie{Name: sessionCookie, Value: cookie})
	return h.raw(req)
}

func TestChunkedUploadFlow(t *testing.T) {
	h, a, b := filesFixture(t)
	rec := h.call(http.MethodPost, "/api/uploads", a, uploadBeginRequest{Share: "media", Path: "up.bin", Size: 6})
	expect(t, rec, http.StatusCreated)
	up := decode[uploadResponse](t, rec)
	if up.ChunkSize != 4 {
		t.Fatalf("%+v", up)
	}
	expect(t, putChunk(h, a, up.ID, "bytes 4-5/6", "ef"), http.StatusOK)
	expect(t, h.call(http.MethodPost, "/api/uploads/"+up.ID+"/complete", a, nil), http.StatusConflict)
	expect(t, putChunk(h, a, up.ID, "bytes 0-3/6", "abcd"), http.StatusOK)
	st := decode[uploadResponse](t, h.call(http.MethodGet, "/api/uploads/"+up.ID, a, nil))
	if !st.Complete || len(st.Ranges) != 1 {
		t.Fatalf("%+v", st)
	}
	expect(t, h.call(http.MethodGet, "/api/uploads/"+up.ID, b, nil), http.StatusNotFound)
	expect(t, h.call(http.MethodPost, "/api/uploads/"+up.ID+"/complete", a, nil), http.StatusOK)
	got, _ := os.ReadFile(filepath.Join(h.root, "media", "up.bin"))
	if string(got) != "abcdef" {
		t.Fatal(string(got))
	}
}

func TestChunkRefusals(t *testing.T) {
	h, a, _ := filesFixture(t)
	up := decode[uploadResponse](t, h.call(http.MethodPost, "/api/uploads", a, uploadBeginRequest{Share: "media", Path: "up.bin", Size: 6}))
	expect(t, putChunk(h, a, up.ID, "", "abcd"), http.StatusBadRequest)
	expect(t, putChunk(h, a, up.ID, "bytes 0-3/6", "abc"), http.StatusBadRequest)
	expect(t, putChunk(h, a, up.ID, "bytes 1-4/6", "abcd"), http.StatusRequestedRangeNotSatisfiable)
	expect(t, putChunk(h, a, up.ID, "bytes 0-5/6", "abcdef"), http.StatusRequestedRangeNotSatisfiable)
	expect(t, h.call(http.MethodPost, "/api/uploads", a, uploadBeginRequest{Share: "media", Path: "x", Size: -1}), http.StatusBadRequest)
	expect(t, h.call(http.MethodPost, "/api/uploads", a, 1), http.StatusBadRequest)
	expect(t, h.call(http.MethodDelete, "/api/uploads/"+up.ID, a, nil), http.StatusOK)
	expect(t, h.call(http.MethodDelete, "/api/uploads/"+up.ID, a, nil), http.StatusNotFound)
	expect(t, h.call(http.MethodPost, "/api/uploads/nope/complete", a, nil), http.StatusNotFound)
}
