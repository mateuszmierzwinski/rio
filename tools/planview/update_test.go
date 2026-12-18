// SPDX-License-Identifier: MIT

package main

import (
	"errors"
	"os"
	"path/filepath"
	"strings"
	"testing"
)

const updatePlan = `id,kind,parent,title,done_when,depends_on,owner,size,status,started,finished,evidence,notes
T,track,,Track,,,,,,,,,
T1,task,T,Task,,,,,,,,,
T1.1,sub,T1,"A title, with a comma",Done when,,claude,S,todo,,,,earlier note
`

func TestUpdateQuotesANoteWithCommasAndKeepsTheOldOne(t *testing.T) {
	out, err := applyUpdate([]byte(updatePlan), Update{ID: "T1.1", Status: "done", Evidence: "abc123",
		Note: "built, tested, done", Today: "2026-12-18"})
	if err != nil {
		t.Fatal(err)
	}
	want := `T1.1,sub,T1,"A title, with a comma",Done when,,claude,S,done,,2026-12-18,abc123,"earlier note | 2026-12-18: built, tested, done"`
	if !strings.Contains(string(out), want) {
		t.Fatalf("row not as wanted:\n%s", out)
	}
	if p := Parse(out, []string{"claude"}); len(p.Errors) != 0 {
		t.Fatalf("result does not validate: %v", p.Errors)
	}
}

func TestUpdateDatesAStartWhenStatusIsDoing(t *testing.T) {
	out, _ := applyUpdate([]byte(updatePlan), Update{ID: "T1.1", Status: "doing", Today: "2026-12-18"})
	if !strings.Contains(string(out), ",doing,2026-12-18,,,earlier note") {
		t.Fatalf("start not dated:\n%s", out)
	}
}

func TestUpdateRefusesWhatTheRulesForbid(t *testing.T) {
	for name, u := range map[string]Update{
		"unknown row":    {ID: "NOPE", Status: "done", Today: "2026-12-18"},
		"a task":         {ID: "T1", Status: "done", Today: "2026-12-18"},
		"unknown status": {ID: "T1.1", Status: "finished", Today: "2026-12-18"},
		"undated note":   {ID: "T1.1", Note: "x"},
	} {
		if _, err := applyUpdate([]byte(updatePlan), u); !errors.Is(err, errUpdate) {
			t.Errorf("%s: err = %v, want errUpdate", name, err)
		}
	}
}

// TestTheRealPlanRoundTripsByteForByte: rewriting the plan through
// encoding/csv with nothing changed must not reformat a single byte, or every
// update would rewrite unrelated rows.
func TestTheRealPlanRoundTripsByteForByte(t *testing.T) {
	data, err := os.ReadFile(planPath())
	switch {
	case err != nil && os.Getenv("TEST_SRCDIR") != "":
		t.Fatalf("the plan is a data dependency under Bazel and must be found: %v", err)
	case err != nil:
		t.Skip("DEVPLAN_CSV not set (outside Bazel)")
	}
	out, err := applyUpdate(data, Update{ID: firstSub(t, data)})
	if err != nil {
		t.Fatal(err)
	}
	if string(out) != string(data) {
		t.Fatal("a no-op update changed the file")
	}
}

// planPath resolves DEVPLAN_CSV (a workspace-relative rootpath) against the
// runfiles tree under Bazel, where the test runs in its package directory.
func planPath() string {
	p := os.Getenv("DEVPLAN_CSV")
	if src := os.Getenv("TEST_SRCDIR"); src != "" && p != "" && !filepath.IsAbs(p) {
		return filepath.Join(src, os.Getenv("TEST_WORKSPACE"), p)
	}
	return p
}

// firstSub is the id of the first sub row of data.
func firstSub(t *testing.T, data []byte) string {
	for _, line := range strings.Split(string(data), "\n") {
		if f := strings.SplitN(line, ",", 3); len(f) == 3 && f[1] == "sub" {
			return f[0]
		}
	}
	t.Fatal("no sub row")
	return ""
}
