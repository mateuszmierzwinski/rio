// Package hidmap reads a human-interface device's report map (the USB HID
// report descriptor, which Bluetooth's HID service hands out unchanged) far
// enough to find a mouse in it: which report carries the movement, and
// where in that report the buttons, the two axes and the wheel lie. A mouse
// that offers no boot-protocol report is read through it (plan K10.5).
// Written from the HID specification (Device Class Definition 1.11). Pure.
package hidmap

// Field is where one value lies in a report: its first bit, how many bits, and whether it is signed.
type Field struct {
	Bit    int
	Bits   int
	Signed bool
}

// Mouse is where a mouse's values lie in its input report.
type Mouse struct {
	ReportID byte  // 0: the device has one report and names none
	Buttons  Field // one bit a button, the first button lowest; Bits is how many there are
	X, Y     Field
	Wheel    Field // Bits 0: no wheel
	Bytes    int   // the report's length without its id
}

// Motion is one report of a mouse, read.
type Motion struct {
	Buttons uint8 // bit 0 left, 1 right, 2 middle
	DX, DY  int
	Wheel   int
}

// Limits on what is read of a report map: a device's map is a few hundred bytes.
const (
	MaxMapBytes   = 4096
	maxFieldBits  = 32
	maxUsages     = 64
	maxReportBits = 8 * 64
)
