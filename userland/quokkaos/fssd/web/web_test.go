package web

import (
	"io/fs"
	"regexp"
	"strings"
	"testing"
)

// htmlSinks are the DOM calls that parse a string as markup. The panel
// builds every page with textContent and createElement; none may appear.
var htmlSinks = regexp.MustCompile(`innerHTML|outerHTML|insertAdjacentHTML|document\.write|\beval\(|new Function\(`)

func TestEveryPageAndAssetIsEmbedded(t *testing.T) {
	for _, name := range []string{"app.html", "login.html", "static/js/app.js", "static/js/login.js", "static/css/backoffice.css",
		"static/fonts/plus-jakarta-sans-latin.woff2", "static/fonts/OFL-plus-jakarta-sans.txt", "static/img/icons.svg"} {
		if _, err := fs.Stat(FS(), name); err != nil {
			t.Errorf("%s not embedded: %v", name, err)
		}
	}
}

func TestNoHTMLSinksInScripts(t *testing.T) {
	err := fs.WalkDir(FS(), "static/js", func(p string, d fs.DirEntry, err error) error {
		if err != nil || d.IsDir() {
			return err
		}
		b, _ := fs.ReadFile(FS(), p)
		if m := htmlSinks.FindString(string(b)); m != "" {
			t.Errorf("%s uses %s", p, m)
		}
		return nil
	})
	if err != nil {
		t.Fatal(err)
	}
}

func TestNoInlineScriptOrStyle(t *testing.T) {
	inline := regexp.MustCompile(`<script(?:\s[^>]*)?>[^<]|<style|\sstyle=|\son[a-z]+=`)
	for _, name := range []string{"app.html", "login.html"} {
		b, _ := fs.ReadFile(FS(), name)
		if m := inline.FindString(string(b)); m != "" {
			t.Errorf("%s has inline code %q (the CSP forbids it)", name, m)
		}
		if !strings.Contains(string(b), "fssd · QuokkaOS") {
			t.Errorf("%s lacks the brand", name)
		}
	}
}
