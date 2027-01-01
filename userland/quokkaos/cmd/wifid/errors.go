package main

import "errors"

var (
	errOutsideDirectory = errors.New("a firmware file's name that leaves its directory")
	errNothingCame      = errors.New("nothing came from the adapter in time")
	errNoAdapter        = errors.New("no Wi-Fi adapter is there")
	errNotHeard         = errors.New("no network of that name was heard")
	errNotWPA2          = errors.New("the network is not guarded by WPA2 with a password")
	errRefused          = errors.New("the network refused this station")
	errDropped          = errors.New("the access point dropped the station")
	errWrongPassword    = errors.New("the password is wrong")
	errNoKey            = errors.New("no key is kept for that network: wifid -password <name>")
	errAPRefused        = errors.New("the adapter would not become an access point")
	errBeaconTooLong    = errors.New("the network's name makes its beacon longer than the adapter takes")
	errNoHotspotKey     = errors.New("no password is kept for the hotspot: wifid -password <its name>")
)
