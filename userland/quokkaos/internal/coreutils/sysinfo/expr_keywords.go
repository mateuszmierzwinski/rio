package sysinfo

import "unicode/utf8"

// apply is + TOKEN: the next argument as a string, even a keyword or
// operator.
func (plusKeyword) apply(p *exprParser, _ bool) (exprValue, error) {
	tok, ok := p.peek()
	if !ok {
		return exprValue{}, p.missingArgument()
	}
	p.pos++
	return stringValue(tok), nil
}

// apply is length STRING, in characters.
func (lengthKeyword) apply(p *exprParser, eval bool) (exprValue, error) {
	v, err := p.parseUnary(eval)
	if err != nil {
		return v, err
	}
	return intValue(int64(utf8.RuneCountInString(v.String()))), nil
}

// apply is match STRING REGEX, the same as STRING : REGEX.
func (matchKeyword) apply(p *exprParser, eval bool) (exprValue, error) {
	vals, err := p.unaryOperands(eval, 2)
	if err != nil || !eval {
		return exprValue{}, err
	}
	return exprMatch(vals[0].String(), vals[1].String())
}

// apply is substr STRING POS LENGTH, in characters from 1; "" when POS or
// LENGTH is not a positive integer or POS is past the end.
func (substrKeyword) apply(p *exprParser, eval bool) (exprValue, error) {
	vals, err := p.unaryOperands(eval, 3)
	if err != nil {
		return exprValue{}, err
	}
	return stringValue(exprSubstr(vals[0].String(), vals[1].String(), vals[2].String())), nil
}

// apply is index STRING CHARS: where in STRING the first of CHARS is, from
// 1; 0 when none is.
func (indexKeyword) apply(p *exprParser, eval bool) (exprValue, error) {
	vals, err := p.unaryOperands(eval, 2)
	if err != nil {
		return exprValue{}, err
	}
	return intValue(int64(exprIndex(vals[0].String(), vals[1].String()))), nil
}

// unaryOperands reads a keyword's n operands.
func (p *exprParser) unaryOperands(eval bool, n int) ([]exprValue, error) {
	vals := make([]exprValue, 0, n)
	for range n {
		v, err := p.parseUnary(eval)
		if err != nil {
			return nil, err
		}
		vals = append(vals, v)
	}
	return vals, nil
}
