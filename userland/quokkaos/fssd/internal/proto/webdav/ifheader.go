package webdav

import "strings"

// maxIfConditions caps the conditions one If header may hold, on top of its
// byte cap: each one may cost a lookup.
const maxIfConditions = 64

// ifParser reads an If header (RFC 4918 §10.4):
//
//	If = 1*No-tag-list | 1*Tagged-list
//	Tagged-list = Resource-Tag 1*List;  List = "(" 1*Condition ")"
//	Condition = ["Not"] (State-token | "[" entity-tag "]")
//
// It refuses anything outside that grammar rather than guessing.
type ifParser struct {
	s            string
	i            int
	conds        int
	tag          string
	tagged       bool
	awaitingList bool
}

// parseIf parses an If header into its lists.
func parseIf(h string) ([]ifList, error) {
	p := &ifParser{s: h}
	var lists []ifList
	for p.skipSpace(); !p.done(); p.skipSpace() {
		if err := p.step(&lists); err != nil {
			return nil, err
		}
	}
	if len(lists) == 0 || p.awaitingList {
		return nil, errBadIfHeader
	}
	return lists, nil
}

// step reads one resource tag or one list.
func (p *ifParser) step(lists *[]ifList) error {
	switch p.s[p.i] {
	case '<':
		return p.resourceTag(len(*lists) > 0)
	case '(':
		l, err := p.list()
		if err != nil {
			return err
		}
		l.Tag, p.awaitingList = p.tag, false
		*lists = append(*lists, l)
		return nil
	}
	return errBadIfHeader
}

// resourceTag reads a Resource-Tag; untagged and tagged lists do not mix,
// and a tag must be followed by a list.
func (p *ifParser) resourceTag(seenLists bool) error {
	if p.awaitingList || seenLists && !p.tagged {
		return errBadIfHeader
	}
	tag, err := p.codedURL()
	if err != nil {
		return err
	}
	p.tag, p.tagged, p.awaitingList = tag, true, true
	return nil
}

// list reads one parenthesised list of conditions.
func (p *ifParser) list() (ifList, error) {
	p.i++
	var l ifList
	for {
		p.skipSpace()
		if p.done() {
			return ifList{}, errBadIfHeader
		}
		if p.s[p.i] == ')' {
			p.i++
			break
		}
		c, err := p.condition()
		if err != nil {
			return ifList{}, err
		}
		l.Conditions = append(l.Conditions, c)
	}
	if len(l.Conditions) == 0 {
		return ifList{}, errBadIfHeader
	}
	return l, nil
}

// condition reads one possibly negated state token or entity tag.
func (p *ifParser) condition() (ifCondition, error) {
	if p.conds++; p.conds > maxIfConditions {
		return ifCondition{}, errBadIfHeader
	}
	var c ifCondition
	if p.atNot() {
		c.Not = true
		p.i += 3
		p.skipSpace()
	}
	var err error
	switch {
	case p.done():
		err = errBadIfHeader
	case p.s[p.i] == '<':
		c.Token, err = p.codedURL()
	case p.s[p.i] == '[':
		c.ETag, err = p.entityTag()
	default:
		err = errBadIfHeader
	}
	return c, err
}

// atNot reports whether the input continues with the keyword "Not".
func (p *ifParser) atNot() bool {
	return len(p.s)-p.i > 3 && strings.EqualFold(p.s[p.i:p.i+3], "Not") &&
		strings.IndexByte(" \t<[", p.s[p.i+3]) >= 0
}

// codedURL reads "<...>" and returns what is between the brackets.
func (p *ifParser) codedURL() (string, error) {
	j := strings.IndexByte(p.s[p.i:], '>')
	if j < 2 {
		return "", errBadIfHeader
	}
	v := p.s[p.i+1 : p.i+j]
	if strings.ContainsAny(v, " \t<") {
		return "", errBadIfHeader
	}
	p.i += j + 1
	return v, nil
}

// entityTag reads "[etag]" and returns the tag, quotes kept.
func (p *ifParser) entityTag() (string, error) {
	j := strings.IndexByte(p.s[p.i:], ']')
	if j < 2 {
		return "", errBadIfHeader
	}
	v := strings.TrimSpace(p.s[p.i+1 : p.i+j])
	p.i += j + 1
	return v, nil
}

func (p *ifParser) skipSpace() {
	for !p.done() && (p.s[p.i] == ' ' || p.s[p.i] == '\t') {
		p.i++
	}
}

func (p *ifParser) done() bool {
	return p.i >= len(p.s)
}

// evalIf is an If header's verdict: true when any one list holds.
func evalIf(lists []ifList, o ifOracle) bool {
	for _, l := range lists {
		if listHolds(l, o) {
			return true
		}
	}
	return false
}

// listHolds reports whether every condition of a list holds.
func listHolds(l ifList, o ifOracle) bool {
	for _, c := range l.Conditions {
		if !conditionHolds(c, l.Tag, o) {
			return false
		}
	}
	return true
}

// conditionHolds evaluates one condition against its resource's state.
func conditionHolds(c ifCondition, tag string, o ifOracle) bool {
	var v bool
	if c.Token != "" {
		v = o.tokenMatches(tag, c.Token)
	} else {
		v = o.etagMatches(tag, strings.TrimPrefix(c.ETag, "W/"))
	}
	return v != c.Not
}

// submittedTokens are the lock tokens an If header submits: every state
// token not under "Not" (RFC 4918 §10.4.1).
func submittedTokens(lists []ifList) []string {
	var out []string
	for _, l := range lists {
		for _, c := range l.Conditions {
			if c.Token != "" && !c.Not {
				out = append(out, c.Token)
			}
		}
	}
	return out
}
