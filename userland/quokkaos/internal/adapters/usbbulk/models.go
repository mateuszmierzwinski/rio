package usbbulk

const (
	// DevicePath is the kernel's node.
	DevicePath = "/dev/usbbulk"
	// ListPath says what may be opened through it.
	ListPath = "/proc/usbbulk"

	// TransferMax is the most one transfer carries.
	TransferMax = 32768

	requestControl = 1
	requestOpen    = 4
	requestSend    = 5
	requestTake    = 6
	answerControl  = 3
	answerHead     = 3
	controlMax     = 256
)

// Interface is one interface of a device that a program may open: as the
// kernel lists it.
type Interface struct {
	Device        uint8
	Vendor        uint16
	Product       uint16
	Number        uint8
	Class         uint8
	Subclass      uint8
	Protocol      uint8
	Configuration uint8
	Out           uint8
	In            uint8
	PacketOut     uint16
	PacketIn      uint16
}
