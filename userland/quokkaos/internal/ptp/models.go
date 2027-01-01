package ptp

// Operation codes (PTP, ISO 15740; MTP uses the same for these).
const (
	opGetDeviceInfo    uint16 = 0x1001
	opOpenSession      uint16 = 0x1002
	opCloseSession     uint16 = 0x1003
	opGetStorageIDs    uint16 = 0x1004
	opGetStorageInfo   uint16 = 0x1005
	opGetObjectHandles uint16 = 0x1007
	opGetObjectInfo    uint16 = 0x1008
	opGetObject        uint16 = 0x1009
)

// Container kinds.
const (
	kindCommand  uint16 = 1
	kindData     uint16 = 2
	kindResponse uint16 = 3
)

// Response codes this package names.
const (
	respOK                 uint16 = 0x2001
	respSessionAlreadyOpen uint16 = 0x201E
)

const (
	// RootFolder names a storage's top folder in Children.
	RootFolder uint32 = 0xFFFFFFFF
	// FormatFolder is the object format of a folder (an association).
	FormatFolder uint16 = 0x3001

	headerBytes   = 12
	transferBytes = 32768   // one transfer asked of the device: the kernel's most
	maxHandles    = 200_000 // the handles of one folder
	maxDataset    = 1 << 20 // a dataset held in memory (device, storage and object info, handle lists)
	maxText       = 255     // a PTP string's characters: its length is one byte
	sessionID     = 1
)

// container is one PTP container as it travels: a command, a data block's
// start, or a response.
type container struct {
	Length uint32 // of the whole container, its header included
	Kind   uint16
	Code   uint16
	ID     uint32
	Params []uint32 // a command's or a response's
}

// DeviceInfo is what a device says of itself.
type DeviceInfo struct {
	Manufacturer string
	Model        string
	Version      string
	Serial       string
	// Extension is the vendor extension's text: "microsoft.com: 1.0;" and more for MTP.
	Extension string
}

// Storage is one storage of the device.
type Storage struct {
	ID          uint32
	Description string
	Label       string
	Capacity    uint64 // bytes
	Free        uint64 // bytes
}

// Object is a file or a folder on the device.
type Object struct {
	Handle   uint32
	Storage  uint32
	Format   uint16
	Size     uint32 // 0xFFFFFFFF for a file of 4 GiB or more
	Parent   uint32
	Name     string
	Modified string // as the device writes it: YYYYMMDDThhmmss
}

// IsFolder says whether the object is a folder.
func (o Object) IsFolder() bool { return o.Format == FormatFolder }
