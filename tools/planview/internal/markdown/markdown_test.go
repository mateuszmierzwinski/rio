// SPDX-License-Identifier: MIT

package markdown

import (
	"regexp"
	"strings"
	"testing"
	"time"
)

func web(target string) string {
	if strings.HasPrefix(target, "https://") {
		return target
	}
	return ""
}

func TestRender(t *testing.T) {
	for in, want := range map[string]string{
		"# A `b`":                      "<h2 id=\"s-a-b\">A <code>b</code></h2>",
		"# A\n# A":                     "<h2 id=\"s-a\">A</h2>\n<h2 id=\"s-a-2\">A</h2>",
		"one\ntwo\n\nthree":            "<p>one\ntwo</p>\n<p>three</p>",
		"**bold** and *so* 2*3*4":      "<p><strong>bold</strong> and <em>so</em> 2<em>3</em>4</p>",
		"`a*b*` ``x`y``":               "<p><code>a*b*</code> <code>x`y</code></p>",
		"[t](https://x.y/?a=1&b=2)":    "<p><a href=\"https://x.y/?a=1&amp;b=2\">t</a></p>",
		"[t](javascript:alert(1))":     "<p>t)</p>",
		"a [b] (c)":                    "<p>a [b] (c)</p>",
		"---":                          "<hr>",
		"> a\n> b":                     "<blockquote>\n<p>a\nb</p>\n</blockquote>",
		"```c\nif (a < b) {\n\n}\n```": "<pre><code>if (a &lt; b) {\n\n}\n</code></pre>",
		"```\nopen":                    "<pre><code>open\n</code></pre>",
		"- a\n- b\n  more\n- c":        "<ul>\n<li><p>a</p>\n</li>\n<li><p>b\nmore</p>\n</li>\n<li><p>c</p>\n</li>\n</ul>",
		"1. a\n   - x\n   - y\n2. b":   "<ol>\n<li><p>a</p>\n<ul>\n<li><p>x</p>\n</li>\n<li><p>y</p>\n</li>\n</ul>\n</li>\n<li><p>b</p>\n</li>\n</ol>",
		"| a | b |\n|---|:-:|\n| 1 \\| 2 | `c` |": "<table><thead><tr><th>a</th><th>b</th></tr>\n</thead><tbody>\n" +
			"<tr><td>1 | 2</td><td><code>c</code></td></tr>\n</tbody></table>",
		"a | b": "<p>a | b</p>",
		"":      "",
	} {
		if got := strings.TrimSpace(string(Render(in, web))); got != want {
			t.Errorf("%q\n got %q\nwant %q", in, got, want)
		}
	}
}

// Whatever a document holds, the page gets only tags this package writes, and
// no attribute but id and href.
var tagRe = regexp.MustCompile(`^</?(h[2-7]|p|pre|code|hr|table|thead|tbody|tr|th|td|blockquote|ul|ol|li|strong|em|a)( id="s-[a-z0-9-]*"| href="https://[^"<>]*")?>`)

func onlyOurTags(out string) bool {
	for at := strings.IndexByte(out, '<'); at >= 0; at = strings.IndexByte(out, '<') {
		m := tagRe.FindString(out[at:])
		if m == "" {
			return false
		}
		out = out[at+len(m):]
	}
	return true
}

var hostile = []string{
	"<script>alert(1)</script>", "# <img src=x onerror=alert(1)>", "`</code><script>`", "```\n</code></pre><form>\n```",
	"[x](https://a\" onclick=\"b)", "[<b>](https://x)", "| <svg> |\n|---|\n| <i> |", "> <iframe>", "- <a href=x>", "**<b>**",
	"# \"><script>", "[a](javascript:b)", "[a](data:text/html,<script>)", "&lt;script&gt;", "<!-- x -->",
}

func TestNothingOfTheDocumentIsMarkup(t *testing.T) {
	for _, in := range hostile {
		if out := string(Render(in, web)); !onlyOurTags(out) {
			t.Errorf("%q gave %q", in, out)
		}
	}
}

func FuzzRender(f *testing.F) {
	for _, in := range hostile {
		f.Add(in)
	}
	f.Add("- a\n\n    - b\n1) c\n > d\n```")
	f.Fuzz(func(t *testing.T, in string) {
		began := time.Now()
		defer func() {
			if took := time.Since(began); took > time.Second {
				t.Errorf("%d bytes took %v", len(in), took)
			}
		}()
		if out := string(Render(in, web)); !onlyOurTags(out) {
			t.Errorf("%q gave %q", in, out)
		}
	})
}

// A document made to be slow must not hold the page: these nest, or leave
// every mark open.
func TestNoInputIsSlow(t *testing.T) {
	for _, piece := range []string{"*", "[", "`", "**a", "> ", "- ", "  - a\n", "|", "[a](", "#", "1. "} {
		in := strings.Repeat(piece, 100000/len(piece))
		began := time.Now()
		Render(in, web)
		if took := time.Since(began); took > 5*time.Second {
			t.Errorf("%q repeated took %v", piece, took)
		}
	}
}

func BenchmarkRender(b *testing.B) {
	doc := strings.Repeat("## Head\n\nText with `code`, **bold** and a [link](https://x.y).\n\n| a | b |\n|---|---|\n| 1 | 2 |\n\n- a\n  - b\n\n", 50)
	for b.Loop() {
		Render(doc, web)
	}
}
