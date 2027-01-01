package ipp

import (
	"encoding/binary"
	"io"
)

// Integer is a value of four bytes: a number.
func Integer(n int32) Value { return four(TagInteger, n) }

// Enum is a number that stands for one of a list.
func Enum(n int32) Value { return four(TagEnum, n) }

func four(tag Tag, n int32) Value {
	return Value{Tag: tag, Bytes: binary.BigEndian.AppendUint32(nil, uint32(n))} // #nosec G115 -- IPP's integers are 32 bits in two's complement on the wire
}

// Boolean is a value of one byte.
func Boolean(b bool) Value {
	if b {
		return Value{Tag: TagBoolean, Bytes: []byte{1}}
	}
	return Value{Tag: TagBoolean, Bytes: []byte{0}}
}

// String is a value whose bytes are its text: a keyword, a name, a URI.
func String(tag Tag, s string) Value { return Value{Tag: tag, Bytes: []byte(s)} }

// Strings is one value of a kind for each text.
func Strings(tag Tag, texts ...string) []Value {
	values := make([]Value, 0, len(texts))
	for _, s := range texts {
		values = append(values, String(tag, s))
	}
	return values
}

// Resolution is dots across and down an inch.
func Resolution(across, down int32) Value {
	b := binary.BigEndian.AppendUint32(nil, uint32(across)) // #nosec G115 -- IPP's integers are 32 bits in two's complement on the wire
	b = binary.BigEndian.AppendUint32(b, uint32(down))      // #nosec G115 -- IPP's integers are 32 bits in two's complement on the wire
	return Value{Tag: TagResolution, Bytes: append(b, 3)}   // 3: dots an inch
}

// Int reads a number or an enum.
func (v Value) Int() (int32, error) {
	if len(v.Bytes) != 4 {
		return 0, ErrWrongLength
	}
	return int32(binary.BigEndian.Uint32(v.Bytes)), nil // #nosec G115 -- IPP's integers are 32 bits in two's complement on the wire
}

// Text reads a value as its text.
func (v Value) Text() string { return string(v.Bytes) }

// DotsAnInch reads a resolution: across and down.
func (v Value) DotsAnInch() (across, down int32, err error) {
	if v.Tag != TagResolution || len(v.Bytes) != 9 {
		return 0, 0, ErrWrongLength
	}
	return int32(binary.BigEndian.Uint32(v.Bytes)), int32(binary.BigEndian.Uint32(v.Bytes[4:])), nil // #nosec G115 -- IPP's integers are 32 bits in two's complement on the wire
}

// NewRequest is a request for an operation, with the two attributes every
// request begins with.
func NewRequest(op uint16, id uint32) Message {
	m := Message{Major: 2, Minor: 0, Code: op, RequestID: id}
	m.Add(TagOperation, "attributes-charset", String(TagCharset, "utf-8"))
	m.Add(TagOperation, "attributes-natural-language", String(TagLanguage, "en"))
	return m
}

// NewResponse answers a request: its version and number, and a status.
func NewResponse(to Message, status uint16) Message {
	m := NewRequest(status, to.RequestID)
	m.Major, m.Minor = to.Major, to.Minor
	return m
}

// Add puts an attribute in the last group when that is of this kind, and
// in a new group otherwise.
func (m *Message) Add(group Tag, name string, values ...Value) {
	if len(m.Groups) == 0 || m.Groups[len(m.Groups)-1].Tag != group {
		m.Groups = append(m.Groups, Group{Tag: group})
	}
	g := &m.Groups[len(m.Groups)-1]
	g.Attributes = append(g.Attributes, Attribute{Name: name, Values: values})
}

// NewGroup begins a further group of a kind: one job of many, one printer of many.
func (m *Message) NewGroup(group Tag) {
	m.Groups = append(m.Groups, Group{Tag: group})
}

// Find gives the first attribute of this name in any group.
func (m Message) Find(name string) (Attribute, bool) {
	for _, g := range m.Groups {
		if a, ok := g.Find(name); ok {
			return a, true
		}
	}
	return Attribute{}, false
}

// Find gives the group's attribute of this name.
func (g Group) Find(name string) (Attribute, bool) {
	for _, a := range g.Attributes {
		if a.Name == name {
			return a, true
		}
	}
	return Attribute{}, false
}

// Text gives an attribute's first value as text, and "" when there is none.
func (m Message) Text(name string) string {
	a, ok := m.Find(name)
	if !ok || len(a.Values) == 0 {
		return ""
	}
	return a.Values[0].Text()
}

// Texts gives every value of an attribute as text.
func (m Message) Texts(name string) []string {
	a, _ := m.Find(name)
	texts := make([]string, 0, len(a.Values))
	for _, v := range a.Values {
		texts = append(texts, v.Text())
	}
	return texts
}

// Number gives an attribute's first value as a number.
func (m Message) Number(name string) (int32, error) {
	a, ok := m.Find(name)
	if !ok || len(a.Values) == 0 {
		return 0, ErrNotFound
	}
	return a.Values[0].Int()
}

// Encode writes the message as the wire has it, ending with the end tag: a
// document follows it.
func (m Message) Encode() []byte {
	b := []byte{m.Major, m.Minor}
	b = binary.BigEndian.AppendUint16(b, m.Code)
	b = binary.BigEndian.AppendUint32(b, m.RequestID)
	for _, g := range m.Groups {
		b = append(b, byte(g.Tag))
		for _, a := range g.Attributes {
			b = appendAttribute(b, a)
		}
	}
	return append(b, byte(TagEnd))
}

// lengthMost is the longest name or value the wire's 16-bit length carries.
const lengthMost = 0xffff

// appendAttribute writes an attribute: its first value with the name, the others with none.
func appendAttribute(b []byte, a Attribute) []byte {
	for i, v := range a.Values {
		name := a.Name
		if i > 0 {
			name = ""
		}
		value := v.Bytes
		if len(name) > lengthMost {
			name = name[:lengthMost]
		}
		if len(value) > lengthMost {
			value = value[:lengthMost]
		}
		b = append(b, byte(v.Tag))
		b = binary.BigEndian.AppendUint16(b, uint16(len(name))) // #nosec G115 -- cut to lengthMost above
		b = append(b, name...)
		b = binary.BigEndian.AppendUint16(b, uint16(len(value))) // #nosec G115 -- cut to lengthMost above
		b = append(b, value...)
	}
	return b
}

// reader reads a message's bytes and counts them against what is taken.
type reader struct {
	from   io.Reader
	taken  int
	values int
}

// bytes reads exactly n bytes.
func (r *reader) bytes(n int) ([]byte, error) {
	if r.taken+n > MaxAttributeBytes {
		return nil, ErrTooLarge
	}
	b := make([]byte, n)
	if _, err := io.ReadFull(r.from, b); err != nil {
		return nil, ErrTruncated
	}
	r.taken += n
	return b, nil
}

// field reads a length of two bytes and that many bytes.
func (r *reader) field() ([]byte, error) {
	length, err := r.bytes(2)
	if err != nil {
		return nil, err
	}
	return r.bytes(int(binary.BigEndian.Uint16(length)))
}

// Decode reads a message up to and with its end tag, and leaves the reader
// at the document. A message that is not whole, that is larger than is
// taken, or that is put together wrongly is refused.
func Decode(from io.Reader) (Message, error) {
	r := &reader{from: from}
	head, err := r.bytes(8)
	if err != nil {
		return Message{}, err
	}
	m := Message{Major: head[0], Minor: head[1], Code: binary.BigEndian.Uint16(head[2:]), RequestID: binary.BigEndian.Uint32(head[4:])}
	for {
		tag, err := r.bytes(1)
		if err != nil {
			return Message{}, err
		}
		if Tag(tag[0]) == TagEnd {
			return m, nil
		}
		if err := r.take(&m, Tag(tag[0])); err != nil {
			return Message{}, err
		}
	}
}

// take reads what a tag begins: a group, or a value of an attribute.
func (r *reader) take(m *Message, tag Tag) error {
	if tag < 0x10 {
		if tag == 0 {
			return ErrBadTag
		}
		m.Groups = append(m.Groups, Group{Tag: tag})
		return nil
	}
	name, err := r.field()
	if err != nil {
		return err
	}
	value, err := r.field()
	if err != nil {
		return err
	}
	if r.values++; r.values > MaxValues {
		return ErrTooLarge
	}
	return place(m, string(name), Value{Tag: tag, Bytes: value})
}

// place puts a value where it belongs: with a name it begins an attribute
// of the last group, without one it is a further value of the last attribute.
func place(m *Message, name string, v Value) error {
	if len(m.Groups) == 0 {
		return ErrNoGroup
	}
	g := &m.Groups[len(m.Groups)-1]
	if name != "" {
		g.Attributes = append(g.Attributes, Attribute{Name: name, Values: []Value{v}})
		return nil
	}
	if len(g.Attributes) == 0 {
		return ErrNoName
	}
	last := &g.Attributes[len(g.Attributes)-1]
	last.Values = append(last.Values, v)
	return nil
}
