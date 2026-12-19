// SPDX-License-Identifier: MIT

// Package markdown renders the Markdown of this repository's documents as
// HTML: headings, paragraphs, nested lists, tables, code, quotes, rules, and
// emphasis, code and links inside a line.
//
// **Everything from the document is escaped**; HTML in it is shown, not used.
// The only markup is what this package writes, so a document cannot put a
// script or a form on the page that carries the reviewer's approval.
package markdown

import (
	"fmt"
	"html"
	"html/template"
	"regexp"
	"strings"
)

// Linker turns a link's target into one the page can follow, or "" to show
// the link's text only.
type Linker func(target string) string

var (
	headingRe = regexp.MustCompile(`^(#{1,6})\s+(.+?)\s*#*$`)
	ruleRe    = regexp.MustCompile(`^ {0,3}(-{3,}|\*{3,}|_{3,})\s*$`)
	itemRe    = regexp.MustCompile(`^(\s*)([-*+]|\d{1,4}[.)])\s+(.*)$`)
	columnRe  = regexp.MustCompile(`^\|?\s*:?-+:?\s*(\|\s*:?-+:?\s*)*\|?\s*$`)
	slugRe    = regexp.MustCompile(`[^a-z0-9]+`)
)

// maxDepth bounds how deep lists and quotes nest.
const maxDepth = 8

type renderer struct {
	out  strings.Builder
	link Linker
	ids  map[string]int
}

// Render returns text as HTML.
func Render(text string, link Linker) template.HTML {
	r := &renderer{link: link, ids: map[string]int{}}
	r.blocks(strings.Split(strings.ReplaceAll(text, "\r\n", "\n"), "\n"), 0)
	return template.HTML(r.out.String()) //nolint:gosec // every piece of the document went through html.EscapeString
}

// blocks renders lines as a sequence of blocks; each taker returns how many
// lines it used, 0 when the block is not its kind.
func (r *renderer) blocks(lines []string, depth int) {
	takers := []func([]string, int) int{r.blank, r.fence, r.heading, r.rule, r.table, r.quote, r.list, r.paragraph}
	for len(lines) > 0 {
		for _, take := range takers {
			if n := take(lines, depth); n > 0 {
				lines = lines[n:]
				break
			}
		}
	}
}

func (r *renderer) blank(lines []string, _ int) int {
	if strings.TrimSpace(lines[0]) == "" {
		return 1
	}
	return 0
}

func (r *renderer) fence(lines []string, _ int) int {
	mark := strings.TrimSpace(lines[0])
	if !strings.HasPrefix(mark, "```") {
		return 0
	}
	indent := len(lines[0]) - len(strings.TrimLeft(lines[0], " "))
	r.out.WriteString("<pre><code>")
	for i, line := range lines[1:] {
		if strings.TrimSpace(line) == "```" {
			r.out.WriteString("</code></pre>\n")
			return i + 2
		}
		r.out.WriteString(html.EscapeString(dedent(line, indent)) + "\n")
	}
	r.out.WriteString("</code></pre>\n")
	return len(lines)
}

func (r *renderer) heading(lines []string, _ int) int {
	m := headingRe.FindStringSubmatch(lines[0])
	if m == nil {
		return 0
	}
	fmt.Fprintf(&r.out, "<h%d id=\"%s\">%s</h%d>\n", len(m[1])+1, r.slug(m[2]), r.inline(m[2]), len(m[1])+1)
	return 1
}

// slug is a heading's anchor: letters and digits only, and one of its own.
func (r *renderer) slug(text string) string {
	s := "s-" + strings.Trim(slugRe.ReplaceAllString(strings.ToLower(text), "-"), "-")
	r.ids[s]++
	if n := r.ids[s]; n > 1 {
		return fmt.Sprintf("%s-%d", s, n)
	}
	return s
}

func (r *renderer) rule(lines []string, _ int) int {
	if !ruleRe.MatchString(lines[0]) {
		return 0
	}
	r.out.WriteString("<hr>\n")
	return 1
}

func (r *renderer) table(lines []string, _ int) int {
	if len(lines) < 2 || !strings.Contains(lines[0], "|") || !columnRe.MatchString(lines[1]) ||
		len(cells(lines[0])) != len(cells(lines[1])) {
		return 0
	}
	r.out.WriteString("<table><thead>")
	r.tableRow(lines[0], "th")
	r.out.WriteString("</thead><tbody>\n")
	n := 2
	for ; n < len(lines) && strings.Contains(lines[n], "|") && strings.TrimSpace(lines[n]) != ""; n++ {
		r.tableRow(lines[n], "td")
	}
	r.out.WriteString("</tbody></table>\n")
	return n
}

func (r *renderer) tableRow(line, cell string) {
	r.out.WriteString("<tr>")
	for _, c := range cells(line) {
		r.out.WriteString("<" + cell + ">" + r.inline(c) + "</" + cell + ">")
	}
	r.out.WriteString("</tr>\n")
}

func (r *renderer) quote(lines []string, depth int) int {
	var inner []string
	for _, line := range lines {
		rest, found := strings.CutPrefix(strings.TrimLeft(line, " "), ">")
		if !found {
			break
		}
		inner = append(inner, strings.TrimPrefix(rest, " "))
	}
	if len(inner) == 0 || depth >= maxDepth {
		return 0
	}
	r.out.WriteString("<blockquote>\n")
	r.blocks(inner, depth+1)
	r.out.WriteString("</blockquote>\n")
	return len(inner)
}

// list takes every item at the first one's indentation, with what is indented
// under each.
func (r *renderer) list(lines []string, depth int) int {
	first := itemRe.FindStringSubmatch(lines[0])
	if first == nil || depth >= maxDepth {
		return 0
	}
	indent, tag := len(first[1]), "ul"
	if first[2][0] >= '0' && first[2][0] <= '9' {
		tag = "ol"
	}
	r.out.WriteString("<" + tag + ">\n")
	n := 0
	for n < len(lines) {
		m := itemRe.FindStringSubmatch(lines[n])
		if m == nil || len(m[1]) != indent {
			break
		}
		used := r.item(lines[n:], m, depth)
		n += used
	}
	r.out.WriteString("</" + tag + ">\n")
	return n
}

// item renders one item and returns its lines.
func (r *renderer) item(lines []string, m []string, depth int) int {
	body := len(lines[0]) - len(m[3])
	inner := []string{m[3]}
	n := 1
	for ; n < len(lines); n++ {
		line := lines[n]
		lead := len(line) - len(strings.TrimLeft(line, " "))
		switch {
		case strings.TrimSpace(line) == "":
			if n+1 >= len(lines) || !strings.HasPrefix(lines[n+1], strings.Repeat(" ", len(m[1])+2)) {
				r.writeItem(inner, depth)
				return n
			}
		case lead <= len(m[1]) && (itemRe.MatchString(line) || startsBlock(line)):
			r.writeItem(inner, depth)
			return n
		}
		inner = append(inner, dedent(line, body))
	}
	r.writeItem(inner, depth)
	return n
}

func (r *renderer) writeItem(inner []string, depth int) {
	r.out.WriteString("<li>")
	r.blocks(inner, depth+1)
	r.out.WriteString("</li>\n")
}

func (r *renderer) paragraph(lines []string, _ int) int {
	n := 1
	for n < len(lines) && strings.TrimSpace(lines[n]) != "" && !startsBlock(lines[n]) && !itemRe.MatchString(lines[n]) {
		n++
	}
	for i := range n {
		lines[i] = strings.TrimSpace(lines[i])
	}
	r.out.WriteString("<p>" + r.inline(strings.Join(lines[:n], "\n")) + "</p>\n")
	return n
}

// startsBlock reports whether a line ends the paragraph before it.
func startsBlock(line string) bool {
	t := strings.TrimSpace(line)
	return strings.HasPrefix(t, "```") || strings.HasPrefix(t, ">") || headingRe.MatchString(line) || ruleRe.MatchString(line)
}

// ── inside a line ─────────────────────────────────────────────────────────

// inline renders code, strong, emphasis and links; code goes first, as
// nothing in it is markup.
func (r *renderer) inline(s string) string {
	var out strings.Builder
	for s != "" {
		at := strings.IndexAny(s, "`*[")
		if at < 0 {
			break
		}
		out.WriteString(html.EscapeString(s[:at]))
		s = s[at:]
		piece, used := r.span(s)
		out.WriteString(piece)
		s = s[used:]
	}
	return out.String() + html.EscapeString(s)
}

// span renders the markup s begins with, or its first character.
func (r *renderer) span(s string) (string, int) {
	for _, m := range []struct{ mark, open, close string }{
		{"``", "<code>", "</code>"}, {"`", "<code>", "</code>"}, {"**", "<strong>", "</strong>"}, {"*", "<em>", "</em>"},
	} {
		if !strings.HasPrefix(s, m.mark) {
			continue
		}
		end := strings.Index(s[len(m.mark):], m.mark)
		if end <= 0 {
			continue
		}
		body := s[len(m.mark) : len(m.mark)+end]
		used := end + 2*len(m.mark)
		if m.mark[0] == '`' {
			return m.open + html.EscapeString(strings.TrimSpace(body)) + m.close, used
		}
		if body[0] == ' ' || body[0] == '*' {
			continue
		}
		return m.open + r.inline(body) + m.close, used
	}
	if s[0] == '[' {
		if piece, used := r.anchor(s); used > 0 {
			return piece, used
		}
	}
	return html.EscapeString(s[:1]), 1
}

func (r *renderer) anchor(s string) (string, int) {
	mid := strings.Index(s, "](")
	if mid < 0 || strings.Contains(s[1:mid], "[") {
		return "", 0
	}
	end := strings.IndexByte(s[mid:], ')')
	if end < 0 {
		return "", 0
	}
	text, used := r.inline(s[1:mid]), mid+end+1
	if to := r.link(s[mid+2 : mid+end]); to != "" {
		return `<a href="` + html.EscapeString(to) + `">` + text + "</a>", used
	}
	return text, used
}

// ── helpers ───────────────────────────────────────────────────────────────

// cells splits a table row; a `\|` is a character of its cell.
func cells(line string) []string {
	const bar = "\x00"
	line = strings.ReplaceAll(strings.TrimSpace(line), `\|`, bar)
	line = strings.TrimSuffix(strings.TrimPrefix(line, "|"), "|")
	parts := strings.Split(line, "|")
	for i := range parts {
		parts[i] = strings.ReplaceAll(strings.TrimSpace(parts[i]), bar, "|")
	}
	return parts
}

// dedent takes up to n leading spaces off a line.
func dedent(line string, n int) string {
	for n > 0 && strings.HasPrefix(line, " ") {
		line, n = line[1:], n-1
	}
	return line
}
