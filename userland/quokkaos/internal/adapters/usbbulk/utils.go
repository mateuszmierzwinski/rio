package usbbulk

import (
	"encoding/binary"
	"fmt"
	"strings"
)

// ParseInterfaces reads the kernel's list: its lines that begin "device".
// A line that does not read whole is passed over.
func ParseInterfaces(text string) []Interface {
	var out []Interface
	for _, line := range strings.Split(text, "\n") {
		var i Interface
		n, _ := fmt.Sscanf(line, "device %d %x:%x interface %d class %x %x %x configuration %d out %x %d in %x %d",
			&i.Device, &i.Vendor, &i.Product, &i.Number, &i.Class, &i.Subclass, &i.Protocol, &i.Configuration,
			&i.Out, &i.PacketOut, &i.In, &i.PacketIn)
		if n == 12 {
			out = append(out, i)
		}
	}
	return out
}

// Matching gives the interfaces of the class, subclass and protocol asked
// for; a negative one matches any.
func Matching(all []Interface, class, subclass, protocol int) []Interface {
	var out []Interface
	for _, i := range all {
		if fits(i.Class, class) && fits(i.Subclass, subclass) && fits(i.Protocol, protocol) {
			out = append(out, i)
		}
	}
	return out
}

func fits(have uint8, want int) bool {
	return want < 0 || int(have) == want
}

// encodeOpen is the request that makes an interface's endpoints ready.
func encodeOpen(i Interface) []byte {
	b := []byte{requestOpen, i.Device, i.Configuration, i.Out, i.In, 0, 0, 0, 0}
	binary.LittleEndian.PutUint16(b[5:], i.PacketOut)
	binary.LittleEndian.PutUint16(b[7:], i.PacketIn)
	return b
}

// encodeSend is the request that sends data.
func encodeSend(device uint8, data []byte) []byte {
	return append([]byte{requestSend, device}, data...)
}

// encodeTake is the request that asks the device for up to max bytes.
func encodeTake(device uint8, max int) []byte {
	b := []byte{requestTake, device, 0, 0, 0, 0}
	binary.LittleEndian.PutUint32(b[2:], uint32(max)) // #nosec G115 -- 1 to TransferMax: Take checks it
	return b
}

// encodeControl is a control request; data is an OUT request's.
func encodeControl(device, kind, request uint8, value, index, length uint16, data []byte) []byte {
	b := []byte{requestControl, device, kind, request, 0, 0, 0, 0, 0, 0}
	binary.LittleEndian.PutUint16(b[4:], value)
	binary.LittleEndian.PutUint16(b[6:], index)
	binary.LittleEndian.PutUint16(b[8:], length)
	return append(b, data...)
}

// decodeAnswer checks an answer is the one for `kind` from `device`, and
// gives what follows its head.
func decodeAnswer(b []byte, kind, device uint8) ([]byte, error) {
	if len(b) < answerHead || b[0] != kind || b[1] != device {
		return nil, ErrAnswer
	}
	if b[2] != 0 {
		return nil, &TransferError{Errno: int(b[2])}
	}
	return b[answerHead:], nil
}
