// SPDX-License-Identifier: MIT

package main

import (
	"html/template"
	"os"
	"path/filepath"
	"strings"
	"testing"
	"time"
)

const shotPlan = "E,track,,Present,,,,,,,,,\nE4,task,E,Desktop,,,,,,,,,\n" +
	"E4.3,sub,E4,Desktop,,,claude,M,doing,,,,\n" +
	"E4.9,sub,E4,GTK,,,claude,M,done,,,refs/ui/gtk.png,\n"

// shotRepo is a repository with the plan and two pictures, gtk.png the newer.
func shotRepo(t *testing.T) config {
	t.Helper()
	root := t.TempDir()
	for _, dir := range []string{"docs/plan", "refs/ui"} {
		if err := os.MkdirAll(filepath.Join(root, dir), 0o700); err != nil {
			t.Fatal(err)
		}
	}
	at := time.Date(2026, 12, 22, 10, 0, 0, 0, time.UTC)
	for i, name := range []string{"desk.png", "gtk.png"} {
		p := filepath.Join(root, "refs", "ui", name)
		if err := os.WriteFile(p, []byte("png"), 0o600); err != nil {
			t.Fatal(err)
		}
		_ = os.Chtimes(p, at.Add(time.Duration(i)*time.Hour), at.Add(time.Duration(i)*time.Hour))
	}
	return config{csvPath: filepath.Join(root, "docs", "plan", "devplan.csv"), shotsDir: "refs/ui",
		shotsRow: "E4.3", shotsCount: 8}
}

func TestAScreenshotIsCommentedOnTheRowThatNamesIt(t *testing.T) {
	p := parseStr(shotPlan)
	if got := rowOfShot(p, "refs/ui/gtk.png", "E4.3"); got != "E4.9" {
		t.Errorf("gtk.png on %s, want E4.9 (its evidence names it)", got)
	}
	if got := rowOfShot(p, "refs/ui/desk.png", "E4.3"); got != "E4.3" {
		t.Errorf("desk.png on %s, want the fallback E4.3", got)
	}
}

func TestScreenshotsNewestFirstWithTheirReviewPages(t *testing.T) {
	cfg := shotRepo(t)
	views := screenshots(cfg, parseStr(shotPlan))
	if len(views) != 2 || views[0].Name != "gtk.png" || views[1].Name != "desk.png" {
		t.Fatalf("views %+v", views)
	}
	if views[0].Href != "review?doc=refs%2Fui%2Fgtk.png&row=E4.9" {
		t.Errorf("href %q", views[0].Href)
	}
	cfg.shotsDir = "docs"
	if got := screenshots(cfg, parseStr(shotPlan)); got != nil {
		t.Errorf("pictures outside refs/: %+v", got)
	}
	cfg.shotsDir = ""
	if got := screenshots(cfg, parseStr(shotPlan)); got != nil {
		t.Errorf("no directory, yet %+v", got)
	}
}

func TestANewPictureChangesTheSignature(t *testing.T) {
	a := []shotView{{Path: "refs/ui/a.png", stamp: 1}}
	again := []shotView{{Path: "refs/ui/a.png", stamp: 1}}
	b := []shotView{{Path: "refs/ui/a.png", stamp: 2}}
	if shotsSignature(a) == shotsSignature(b) || shotsSignature(a) != shotsSignature(again) {
		t.Error("the signature does not follow the pictures")
	}
}

func TestTheDashboardShowsThePictures(t *testing.T) {
	src, err := webFS.ReadFile("web/page.html")
	if err != nil {
		t.Fatal(err)
	}
	tmpl := template.Must(template.New("page").Funcs(funcs).Parse(string(src)))
	p := parseStr(shotPlan)
	d := pageData{Title: "t", Plan: p, Shots: screenshots(shotRepo(t), p)}
	var b strings.Builder
	if err := tmpl.Execute(&b, d); err != nil {
		t.Fatal(err)
	}
	for _, want := range []string{`src="doc?path=refs%2fui%2fgtk.png"`, `href="review?doc=refs%2fui%2fgtk.png&amp;row=E4.9"`,
		"newest screenshots", `class="shot newest"`} {
		if !strings.Contains(strings.ToLower(b.String()), strings.ToLower(want)) {
			t.Errorf("the page lacks %s", want)
		}
	}
}

func BenchmarkRowOfShot(b *testing.B) {
	p := parseStr(shotPlan)
	for b.Loop() {
		_ = rowOfShot(p, "refs/ui/desk.png", "E4.3")
	}
}
