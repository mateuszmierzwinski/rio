package att

import "encoding/binary"

// ExchangeMTURequest asks the server to agree on units of up to `mtu` bytes.
func ExchangeMTURequest(mtu uint16) []byte {
	return binary.LittleEndian.AppendUint16([]byte{OpExchangeMTURequest}, mtu)
}

// ParseMTU reads the server's side of that agreement: the largest unit it takes.
func ParseMTU(pdu []byte) (uint16, error) {
	if len(pdu) != 3 || pdu[0] != OpExchangeMTUResponse {
		return 0, ErrMalformed
	}
	return binary.LittleEndian.Uint16(pdu[1:]), nil
}

// ranged is a request that searches the handles from start to end for a 16-bit type.
func ranged(op byte, start, end, kind uint16) []byte {
	pdu := []byte{op, 0, 0, 0, 0, 0, 0}
	binary.LittleEndian.PutUint16(pdu[1:], start)
	binary.LittleEndian.PutUint16(pdu[3:], end)
	binary.LittleEndian.PutUint16(pdu[5:], kind)
	return pdu
}

// PrimaryServicesRequest asks for the primary services from handle `start` on.
func PrimaryServicesRequest(start uint16) []byte {
	return ranged(OpReadByGroupRequest, start, LastHandle, TypePrimaryService)
}

// ReadByTypeRequest asks for the attributes of one 16-bit type between two handles.
func ReadByTypeRequest(start, end, kind uint16) []byte {
	return ranged(OpReadByTypeRequest, start, end, kind)
}

// ParseRefusal reads an error answer; false when the unit is not one.
func ParseRefusal(pdu []byte) (Refusal, bool) {
	if len(pdu) != 5 || pdu[0] != OpError {
		return Refusal{}, false
	}
	return Refusal{Request: pdu[1], Handle: binary.LittleEndian.Uint16(pdu[2:]), Code: pdu[4]}, true
}

// entries cuts a list answer into its entries: the unit's second byte says
// how long each is, and the rest must be a whole number of them, at least one.
func entries(pdu []byte, op byte, least int) ([][]byte, error) {
	if len(pdu) < 2 || pdu[0] != op {
		return nil, ErrMalformed
	}
	each, rest := int(pdu[1]), pdu[2:]
	if each < least || len(rest) == 0 || len(rest)%each != 0 {
		return nil, ErrMalformed
	}
	out := make([][]byte, 0, len(rest)/each)
	for ; len(rest) > 0; rest = rest[each:] {
		out = append(out, rest[:each])
	}
	return out, nil
}

// ParseServices reads the answer to PrimaryServicesRequest. A service's name
// is 2 or 16 bytes; a service that ends before it starts is refused, since a
// client that believed it would search the same handles for ever.
func ParseServices(pdu []byte) ([]Service, error) {
	list, err := entries(pdu, OpReadByGroupResponse, 6)
	if err != nil || (len(list[0]) != 6 && len(list[0]) != 20) {
		return nil, ErrMalformed
	}
	out := make([]Service, 0, len(list))
	for _, e := range list {
		s := Service{Start: binary.LittleEndian.Uint16(e), End: binary.LittleEndian.Uint16(e[2:]), Name: UUID(e[4:])}
		if s.Start == 0 || s.End < s.Start {
			return nil, ErrMalformed
		}
		out = append(out, s)
	}
	return out, nil
}

// ParseAttributes reads the answer to ReadByTypeRequest: each attribute's handle and value.
func ParseAttributes(pdu []byte) ([]Attribute, error) {
	list, err := entries(pdu, OpReadByTypeResponse, 2)
	if err != nil {
		return nil, err
	}
	out := make([]Attribute, 0, len(list))
	for _, e := range list {
		out = append(out, Attribute{Handle: binary.LittleEndian.Uint16(e), Value: e[2:]})
	}
	return out, nil
}

// isRequest says whether a unit is one that must be answered: the requests
// have even first bytes up to 0x18 and no command or signature bit set
// (Vol 3 Part F, 3.4.8); answers, notices and commands are let go by.
func isRequest(op byte) bool {
	return op >= OpExchangeMTURequest && op <= 0x18 && op%2 == 0 && op != 0x14 && op != 0x1a
}

// AnswerWithNothingToServe is what a device with no attributes of its own
// says to a unit another device sent it: its unit size to a request for
// one, "not supported" to any other request, and nothing (nil) to what
// needs no answer. The other side waits thirty seconds for an answer and
// then ends the connection, so a request is never left unanswered.
func AnswerWithNothingToServe(pdu []byte) []byte {
	if len(pdu) == 0 || !isRequest(pdu[0]) {
		return nil
	}
	if pdu[0] == OpExchangeMTURequest {
		return []byte{OpExchangeMTUResponse, DefaultMTU, 0}
	}
	return []byte{OpError, pdu[0], 0, 0, CodeNotSupported}
}

// CharacteristicsRequest asks for the characteristics declared between two handles.
func CharacteristicsRequest(start, end uint16) []byte {
	return ranged(OpReadByTypeRequest, start, end, TypeCharacteristic)
}

// ParseCharacteristics reads the answer to CharacteristicsRequest: each
// entry is the declaration's handle, the properties, the value's handle and
// a name of 2 or 16 bytes. A value that is not after its declaration is
// refused: a client that followed it would walk backwards.
func ParseCharacteristics(pdu []byte) ([]Characteristic, error) {
	found, err := ParseAttributes(pdu)
	if err != nil {
		return nil, err
	}
	out := make([]Characteristic, 0, len(found))
	for _, a := range found {
		if len(a.Value) != 5 && len(a.Value) != 19 {
			return nil, ErrMalformed
		}
		c := Characteristic{Declared: a.Handle, Properties: a.Value[0], Value: binary.LittleEndian.Uint16(a.Value[1:]), Name: UUID(a.Value[3:])}
		if c.Declared == 0 || c.Value <= c.Declared {
			return nil, ErrMalformed
		}
		out = append(out, c)
	}
	return out, nil
}

// WriteRequest writes a value to one attribute and asks for an answer.
func WriteRequest(handle uint16, value []byte) []byte {
	pdu := binary.LittleEndian.AppendUint16([]byte{OpWriteRequest}, handle)
	return append(pdu, value...)
}

// NotifyOn is the value that, written to a characteristic's notify switch, turns its notices on.
func NotifyOn() []byte {
	return []byte{0x01, 0x00}
}

// ParseNotice reads a unit as a value sent unasked; false when it is not one.
func ParseNotice(pdu []byte) (Notice, bool) {
	if len(pdu) < 3 || pdu[0] != OpNotification {
		return Notice{}, false
	}
	return Notice{Handle: binary.LittleEndian.Uint16(pdu[1:]), Value: pdu[3:]}, true
}

// Is says whether a name is this 16-bit one.
func (u UUID) Is(short uint16) bool {
	return len(u) == 2 && binary.LittleEndian.Uint16(u) == short
}

// FindInfoRequest asks what each attribute between two handles is.
func FindInfoRequest(start, end uint16) []byte {
	pdu := binary.LittleEndian.AppendUint16([]byte{OpFindInfoRequest}, start)
	return binary.LittleEndian.AppendUint16(pdu, end)
}

// ParseFindInfo reads the answer: its second byte says whether the types
// are 2 bytes (1) or 16 (2), and the rest is whole pairs of a handle and a type.
func ParseFindInfo(pdu []byte) ([]Described, error) {
	if len(pdu) < 2 || pdu[0] != OpFindInfoResponse || (pdu[1] != 1 && pdu[1] != 2) {
		return nil, ErrMalformed
	}
	each, rest := 4, pdu[2:]
	if pdu[1] == 2 {
		each = 18
	}
	if len(rest) == 0 || len(rest)%each != 0 {
		return nil, ErrMalformed
	}
	out := make([]Described, 0, len(rest)/each)
	for ; len(rest) > 0; rest = rest[each:] {
		out = append(out, Described{Handle: binary.LittleEndian.Uint16(rest), Type: UUID(rest[2:each])})
	}
	return out, nil
}

// WriteCommand writes a value to one attribute and asks for no answer.
func WriteCommand(handle uint16, value []byte) []byte {
	pdu := binary.LittleEndian.AppendUint16([]byte{OpWriteCommand}, handle)
	return append(pdu, value...)
}

// ReadRequest asks for an attribute's value from its beginning.
func ReadRequest(handle uint16) []byte {
	return binary.LittleEndian.AppendUint16([]byte{OpReadRequest}, handle)
}

// ReadBlobRequest asks for an attribute's value from an offset: the rest of one longer than a unit.
func ReadBlobRequest(handle, offset uint16) []byte {
	pdu := binary.LittleEndian.AppendUint16([]byte{OpReadBlobRequest}, handle)
	return binary.LittleEndian.AppendUint16(pdu, offset)
}

// ParseRead reads the answer to either read: the bytes of the value it carries.
func ParseRead(pdu []byte) ([]byte, error) {
	if len(pdu) < 1 || (pdu[0] != OpReadResponse && pdu[0] != OpReadBlobResponse) {
		return nil, ErrMalformed
	}
	return pdu[1:], nil
}
