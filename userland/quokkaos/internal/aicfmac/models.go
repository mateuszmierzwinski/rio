// Package aicfmac speaks to an AICSemi AIC8800 Wi-Fi adapter whose firmware
// runs (USB a69c:8801): the messages that bring it up as a station and make
// it scan. The firmware is a full MAC: it sends and receives 802.11 itself
// and is told what to do in messages. Written from the facts of the maker's
// driver (plan K10.6; Matt, 2026-12-30: that driver may be read, nothing of
// it copied) and from IEEE 802.11.
package aicfmac

// Message ids: the task in the top six bits, the message in the rest. A
// request's confirmation is its id plus one unless said otherwise.
const (
	MsgReset          uint16 = 0x0000
	MsgStart          uint16 = 0x0002
	MsgVersion        uint16 = 0x0004
	MsgAddInterface   uint16 = 0x0006
	MsgSetCoexistence uint16 = 0x0065
	MsgRadioCalibrate uint16 = 0x0069
	MsgGetAddress     uint16 = 0x0073
	MsgTxPowerIndex   uint16 = 0x0077
	MsgStackStart     uint16 = 0x007b
	MsgFirmwareName   uint16 = 0x0080
	MsgMemoryWrite    uint16 = 0x0402
	MsgMaskedWrite    uint16 = 0x0411
	MsgScanStart      uint16 = 0x1000
	MsgScanDone       uint16 = 0x1001 // comes by itself when a scan ends
	MsgScanResult     uint16 = 0x1004 // one for each beacon or probe response heard
	MsgScanAccepted   uint16 = 0x1009 // a scan request's confirmation
	MsgConfigure      uint16 = 0x1400
	MsgChannels       uint16 = 0x1402
)

const (
	hostTask  uint16 = 100
	frameType byte   = 0x11
	headBytes        = 16
)

// Bands, as the firmware numbers them.
const (
	Band2G4 byte = 0
	Band5G  byte = 1
)

// Address is a station's or an access point's address.
type Address [6]byte

// Channel is one channel the adapter may use.
type Channel struct {
	MHz  uint16
	Band byte
}

// Security is how a network guards what is sent on it.
type Security int

// The kinds of security a beacon can say.
const (
	Open       Security = iota
	WEP                 // the old kind: privacy with no WPA or RSN element
	WPA                 // WPA's element only
	WPA2                // an RSN element with a pre-shared key
	WPA3                // an RSN element with SAE and no pre-shared key
	Enterprise          // an RSN element whose keys come from a server
)

// Network is one network heard in a scan.
type Network struct {
	SSID     string
	BSSID    Address
	MHz      uint16
	Band     byte
	RSSI     int8 // dBm
	Security Security
}

// Asker sends one request to the firmware and waits for its confirmation.
type Asker interface {
	// Ask gives the confirmation's parameters. confirm is the id waited for.
	Ask(request []byte, confirm uint16) ([]byte, error)
}

// Bringup is what bringing the adapter up found.
type Bringup struct {
	Firmware  string  // the firmware's own name for itself
	Address   Address // the adapter's
	Has5G     bool
	Interface byte // the station interface's index, for every later message
}
