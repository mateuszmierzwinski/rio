package hidmap

const (
	typeMain   = 0
	typeGlobal = 1
	typeLocal  = 2

	mainInput      = 8
	mainCollection = 10

	globalUsagePage  = 0
	globalLogicalMin = 1
	globalReportSize = 7
	globalReportID   = 8
	globalReportCnt  = 9

	localUsage    = 0
	localUsageMin = 1

	pageDesktop = 1
	pageButtons = 9
	usageX      = 0x30
	usageY      = 0x31
	usageWheel  = 0x38

	inputConstant = 1 << 0
	inputRelative = 1 << 2
	longItem      = 0xfe
)

// reader walks a report map and keeps what the items so far have said.
type reader struct {
	page     uint32
	signed   bool // the logical minimum is below nought
	size     int  // bits a field
	count    int  // fields in the next main item
	id       byte
	usages   []uint32
	usageMin uint32
	hasMin   bool
	bit      map[byte]int // bits of input reports so far, by report id
	found    map[byte]*Mouse
}

// itemValue reads an item's data as a number: unsigned, and signed.
func itemValue(data []byte) (unsigned uint32, signed int32) {
	for i, b := range data {
		unsigned |= uint32(b) << (8 * i)
	}
	shift := 32 - 8*len(data)
	if len(data) == 0 {
		return 0, 0
	}
	return unsigned, int32(unsigned<<shift) >> shift // #nosec G115 -- sign extension of what was read
}

// global takes an item that holds for every item after it.
func (r *reader) global(tag byte, data []byte) {
	unsigned, signed := itemValue(data)
	switch tag {
	case globalUsagePage:
		r.page = unsigned
	case globalLogicalMin:
		r.signed = signed < 0
	case globalReportSize:
		r.size = int(unsigned & 0xff)
	case globalReportID:
		r.id = byte(unsigned) // #nosec G115 -- a report's id is one byte: the item's low byte
	case globalReportCnt:
		r.count = int(unsigned & 0xff)
	}
}

// local takes an item that holds for the next main item only.
func (r *reader) local(tag byte, data []byte) {
	unsigned, _ := itemValue(data)
	switch tag {
	case localUsage:
		if len(r.usages) < maxUsages {
			r.usages = append(r.usages, unsigned)
		}
	case localUsageMin:
		r.usageMin, r.hasMin = unsigned, true
	}
}

// usageOf gives the usage of the n-th field of the item in hand: the n-th
// named one (the last for those past the list), or the range's n-th.
func (r *reader) usageOf(n int) uint32 {
	if len(r.usages) > 0 {
		if n < len(r.usages) {
			return r.usages[n]
		}
		return r.usages[len(r.usages)-1]
	}
	if r.hasMin {
		return r.usageMin + uint32(n) // #nosec G115 -- a field's place, below 256
	}
	return 0
}

// input takes an input item: its fields are placed in the report, and the
// ones a mouse is made of are noted. A constant item only takes its room.
func (r *reader) input(flags uint32) {
	at := r.bit[r.id]
	r.bit[r.id] = at + r.size*r.count
	if flags&inputConstant != 0 || r.size == 0 || r.size > maxFieldBits {
		return
	}
	m := r.found[r.id]
	if m == nil {
		m = &Mouse{ReportID: r.id}
		r.found[r.id] = m
	}
	relative := flags&inputRelative != 0
	if r.page == pageButtons && r.size == 1 && m.Buttons.Bits == 0 {
		m.Buttons = Field{Bit: at, Bits: r.count}
	}
	for n := 0; r.page == pageDesktop && relative && n < r.count; n++ {
		field := Field{Bit: at + n*r.size, Bits: r.size, Signed: r.signed}
		r.place(m, r.usageOf(n), field)
	}
}

// place notes a field that is one of a mouse's axes or its wheel; the first of each kind counts.
func (r *reader) place(m *Mouse, usage uint32, field Field) {
	switch {
	case usage == usageX && m.X.Bits == 0:
		m.X = field
	case usage == usageY && m.Y.Bits == 0:
		m.Y = field
	case usage == usageWheel && m.Wheel.Bits == 0:
		m.Wheel = field
	}
}

// item takes one item of the map; after a main item the local ones are forgotten.
func (r *reader) item(kind, tag byte, data []byte) {
	switch kind {
	case typeGlobal:
		r.global(tag, data)
	case typeLocal:
		r.local(tag, data)
	case typeMain:
		if unsigned, _ := itemValue(data); tag == mainInput {
			r.input(unsigned)
		}
		r.usages, r.hasMin = r.usages[:0], false
	}
}

// FindMouse reads a report map and gives the first report that carries a
// relative X and a relative Y: a mouse's. A map cut short, longer than
// MaxMapBytes or whose reports are longer than any mouse's is refused.
func FindMouse(reportMap []byte) (Mouse, error) {
	if len(reportMap) > MaxMapBytes {
		return Mouse{}, ErrMalformed
	}
	r := &reader{bit: map[byte]int{}, found: map[byte]*Mouse{}}
	var order []byte
	for at := 0; at < len(reportMap); {
		head := reportMap[at]
		size := []int{0, 1, 2, 4}[head&3]
		if head == longItem || at+1+size > len(reportMap) {
			return Mouse{}, ErrMalformed
		}
		r.item(head>>2&3, head>>4, reportMap[at+1:at+1+size])
		if r.bit[r.id] > maxReportBits {
			return Mouse{}, ErrMalformed
		}
		if _, seen := r.found[r.id]; seen && (len(order) == 0 || order[len(order)-1] != r.id) {
			order = append(order, r.id)
		}
		at += 1 + size
	}
	return r.firstMouse(order)
}

// firstMouse picks, in the order the reports appeared, the first with both axes.
func (r *reader) firstMouse(order []byte) (Mouse, error) {
	for _, id := range order {
		if m := r.found[id]; m.X.Bits != 0 && m.Y.Bits != 0 {
			m.Bytes = (r.bit[id] + 7) / 8
			return *m, nil
		}
	}
	return Mouse{}, ErrNoMouse
}

// value reads a field out of a report: its bits, lowest first, signed when the field is.
func (f Field) value(report []byte) int {
	if f.Bits == 0 || f.Bits > maxFieldBits || (f.Bit+f.Bits+7)/8 > len(report) {
		return 0
	}
	var v uint64
	for i := 0; i < f.Bits; i++ {
		bit := f.Bit + i
		v |= uint64(report[bit/8]>>(bit%8)&1) << i
	}
	if f.Signed && v&(1<<(f.Bits-1)) != 0 {
		return int(v) - 1<<f.Bits // #nosec G115 -- at most 32 bits
	}
	return int(v) // #nosec G115 -- at most 32 bits
}

// Read reads one report of the mouse (without its id): ok is false for one shorter than the mouse's report.
func (m Mouse) Read(report []byte) (Motion, bool) {
	if len(report) < m.Bytes || m.Bytes == 0 {
		return Motion{}, false
	}
	buttons := Field{Bit: m.Buttons.Bit, Bits: min(m.Buttons.Bits, 3)}
	return Motion{Buttons: uint8(buttons.value(report)), DX: m.X.value(report), DY: m.Y.value(report), Wheel: m.Wheel.value(report)}, true // #nosec G115 -- three bits
}
