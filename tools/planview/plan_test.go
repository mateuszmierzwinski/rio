// SPDX-License-Identifier: MIT

package main

import (
	"net/http"
	"net/http/httptest"
	"strings"
	"testing"
)

var owners = []string{"claude", "matt", "both"}

const hdr = "id,kind,parent,title,done_when,depends_on,owner,size,status,started,finished,evidence,notes\n"

func parseStr(s string) *Plan { return Parse([]byte(hdr+s), owners) }

func TestValidPlanAndReady(t *testing.T) {
	p := parseStr(`A,track,,Track A,,,,,,,,,
A1,task,A,Task,,,,,,,,,
A1.1,sub,A1,First,ok,,claude,S,done,2026-12-01,2026-12-02,abc123,
A1.2,sub,A1,Second,ok,A1.1,claude,M,todo,,,,
A1.3,sub,A1,Third,ok,A1.2,matt,L,todo,,,,
GATE-A,gate,A,Gate,ok,A1.3,both,,todo,,,,
`)
	if len(p.Errors) != 0 {
		t.Fatalf("errors: %v", p.Errors)
	}
	if !p.ByID["A1.2"].Ready || p.ByID["A1.3"].Ready || p.ByID["GATE-A"].Ready {
		t.Fatalf("ready computation wrong")
	}
	if got := p.ByID["A1.3"].UnmetDeps; len(got) != 1 || got[0] != "A1.2" {
		t.Fatalf("unmet deps = %v", got)
	}
	c := p.Tracks[0].Counts
	if c.Done != 1 || c.Todo != 2 || c.Active() != 3 || c.Percent() != 33 {
		t.Fatalf("counts = %+v", c)
	}
}

func TestErrors(t *testing.T) {
	cases := map[string]string{
		"missing dep": "A,track,,T,,,,,,,,,\nA1,task,A,T,,,,,,,,,\nA1.1,sub,A1,x,,NOPE,claude,S,todo,,,,\n",
		"cycle":       "A,track,,T,,,,,,,,,\nA1,task,A,T,,,,,,,,,\nA1.1,sub,A1,x,,A1.2,claude,S,todo,,,,\nA1.2,sub,A1,y,,A1.1,claude,S,todo,,,,\n",
		"bad status":  "A,track,,T,,,,,,,,,\nA1,task,A,T,,,,,,,,,\nA1.1,sub,A1,x,,,claude,S,finished,,,,\n",
		"bad owner":   "A,track,,T,,,,,,,,,\nA1,task,A,T,,,,,,,,,\nA1.1,sub,A1,x,,,bob,S,todo,,,,\n",
		"bad date":    "A,track,,T,,,,,,,,,\nA1,task,A,T,,,,,,,,,\nA1.1,sub,A1,x,,,claude,S,doing,12/01/2026,,,\n",
		"dup id":      "A,track,,T,,,,,,,,,\nA,track,,T,,,,,,,,,\n",
		"bad parent":  "A,track,,T,,,,,,,,,\nA1.1,sub,A,x,,,claude,S,todo,,,,\n",
		"task status": "A,track,,T,,,,,,,,,\nA1,task,A,T,,,,,todo,,,,\n",
		"dep on task": "A,track,,T,,,,,,,,,\nA1,task,A,T,,,,,,,,,\nA1.1,sub,A1,x,,A1,claude,S,todo,,,,\n",
		"field count": "A,track,,T\n",
	}
	for name, body := range cases {
		if p := parseStr(body); len(p.Errors) == 0 {
			t.Errorf("%s: expected an error", name)
		}
	}
	if p := Parse([]byte("id,kind\n"), owners); len(p.Errors) == 0 {
		t.Errorf("bad header: expected an error")
	}
}

func TestWarnings(t *testing.T) {
	p := parseStr("A,track,,T,,,,,,,,,\nA1,task,A,T,,,,,,,,,\nA1.1,sub,A1,x,,,claude,S,done,,,,\nA1.2,sub,A1,y,,,claude,S,blocked,,,,\n")
	if len(p.Errors) != 0 || len(p.Warnings) < 3 {
		t.Fatalf("errors %v warnings %v", p.Errors, p.Warnings)
	}
}

func TestQuotedFieldsAndBOM(t *testing.T) {
	data := "\xef\xbb\xbf" + hdr + "A,track,,T,,,,,,,,,\nA1,task,A,T,,,,,,,,,\nA1.1,sub,A1,\"a, b\",\"multi\nline\",,claude,S,todo,,,,\"2026-12-01: x | 2026-12-02: y\"\n"
	p := Parse([]byte(data), owners)
	if len(p.Errors) != 0 {
		t.Fatalf("errors: %v", p.Errors)
	}
	if got := splitNotes(p.ByID["A1.1"].Notes); len(got) != 2 {
		t.Fatalf("notes = %v", got)
	}
}

func TestAuth(t *testing.T) {
	h := auth("s3cret", http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) { _, _ = w.Write([]byte("ok")) }))
	try := func(req *http.Request) *httptest.ResponseRecorder {
		rr := httptest.NewRecorder()
		h.ServeHTTP(rr, req)
		return rr
	}
	if rr := try(httptest.NewRequest("GET", "/", nil)); rr.Code != http.StatusUnauthorized {
		t.Fatalf("no token: %d", rr.Code)
	}
	req := httptest.NewRequest("GET", "/api/plan", nil)
	req.Header.Set("Authorization", "Bearer s3cret")
	if rr := try(req); rr.Code != http.StatusOK {
		t.Fatalf("bearer: %d", rr.Code)
	}
	rr := try(httptest.NewRequest("GET", "/?token=s3cret", nil))
	if rr.Code != http.StatusSeeOther || rr.Header().Get("Location") != "./" ||
		!strings.Contains(rr.Header().Get("Set-Cookie"), cookieName+"=s3cret") {
		t.Fatalf("query token: %d %v", rr.Code, rr.Header())
	}
	if rr := try(httptest.NewRequest("GET", "/?token=wrong", nil)); rr.Code != http.StatusUnauthorized {
		t.Fatalf("wrong token: %d", rr.Code)
	}
	if rr := try(httptest.NewRequest("GET", "/healthz", nil)); rr.Code != http.StatusOK {
		t.Fatalf("healthz: %d", rr.Code)
	}
}
