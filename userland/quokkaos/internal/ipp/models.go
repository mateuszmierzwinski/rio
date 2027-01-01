// Package ipp is the Internet Printing Protocol's messages (RFC 8010, RFC
// 8011): written and read, and nothing else. No network, no file. RIO's
// print service speaks it to printers and is spoken to in it by programs
// (plan E5.7).
package ipp

// Tag is a delimiter or a value's kind, as the wire has it.
type Tag byte

// Group tags.
const (
	TagOperation   Tag = 0x01
	TagJob         Tag = 0x02
	TagEnd         Tag = 0x03
	TagPrinter     Tag = 0x04
	TagUnsupported Tag = 0x05
)

// Value tags.
const (
	TagNoValue       Tag = 0x13
	TagInteger       Tag = 0x21
	TagBoolean       Tag = 0x22
	TagEnum          Tag = 0x23
	TagOctetString   Tag = 0x30
	TagDateTime      Tag = 0x31
	TagResolution    Tag = 0x32
	TagRange         Tag = 0x33
	TagBegCollection Tag = 0x34
	TagEndCollection Tag = 0x37
	TagText          Tag = 0x41
	TagName          Tag = 0x42
	TagKeyword       Tag = 0x44
	TagURI           Tag = 0x45
	TagURIScheme     Tag = 0x46
	TagCharset       Tag = 0x47
	TagLanguage      Tag = 0x48
	TagMimeType      Tag = 0x49
	TagMemberName    Tag = 0x4a
)

// Operations (RFC 8011, and the ones CUPS added that its tools use).
const (
	OpPrintJob             uint16 = 0x0002
	OpValidateJob          uint16 = 0x0004
	OpCancelJob            uint16 = 0x0008
	OpGetJobAttributes     uint16 = 0x0009
	OpGetJobs              uint16 = 0x000a
	OpGetPrinterAttributes uint16 = 0x000b
	OpCupsGetDefault       uint16 = 0x4001
	OpCupsGetPrinters      uint16 = 0x4002
	OpCupsAddPrinter       uint16 = 0x4003
	OpCupsDeletePrinter    uint16 = 0x4004
	OpCupsSetDefault       uint16 = 0x400a
)

// Status codes.
const (
	StatusOK                 uint16 = 0x0000
	StatusBadRequest         uint16 = 0x0400
	StatusForbidden          uint16 = 0x0401
	StatusNotPossible        uint16 = 0x0404
	StatusNotFound           uint16 = 0x0406
	StatusDocumentFormat     uint16 = 0x040a
	StatusAttributes         uint16 = 0x040b
	StatusInternalError      uint16 = 0x0500
	StatusOperationNotKnown  uint16 = 0x0501
	StatusServiceUnavailable uint16 = 0x0502
)

// Job states (the job-state attribute's numbers).
const (
	JobPending    int32 = 3
	JobHeld       int32 = 4
	JobProcessing int32 = 5
	JobStopped    int32 = 6
	JobCanceled   int32 = 7
	JobAborted    int32 = 8
	JobCompleted  int32 = 9
)

// Printer states.
const (
	PrinterIdle       int32 = 3
	PrinterProcessing int32 = 4
	PrinterStopped    int32 = 5
)

// What this package will hold of one message: a printer's whole
// description is some tens of kilobytes.
const (
	MaxAttributeBytes = 1 << 20
	MaxValues         = 16384
)

// Value is one value of an attribute, as its bytes.
type Value struct {
	Tag   Tag
	Bytes []byte
}

// Attribute is a name and its values. A collection's members are values
// too, in the order the wire has them (begin, member names, values, end).
type Attribute struct {
	Name   string
	Values []Value
}

// Group is the attributes under one delimiter.
type Group struct {
	Tag        Tag
	Attributes []Attribute
}

// Message is a request or a response without its document: Code is the
// operation of a request and the status of a response.
type Message struct {
	Major, Minor byte
	Code         uint16
	RequestID    uint32
	Groups       []Group
}
