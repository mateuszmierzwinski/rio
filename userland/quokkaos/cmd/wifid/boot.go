package main

import (
	"fmt"
	"log"
	"slices"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/aicboot"
)

// bootLink is the device as the boot ROM's link: transfers only; an adapter
// that comes or goes while the ROM is spoken to is remembered for whoever waits for it.
type bootLink struct {
	dev  device
	seen []packet // arrivals and leavings met while waiting for transfers
}

func (l *bootLink) Send(transfer []byte) error { return l.dev.Write(toData, transfer) }

func (l *bootLink) Receive(within time.Duration) ([]byte, error) {
	for deadline := time.Now().Add(within); ; {
		p, err := l.dev.Read(time.Until(deadline))
		if err != nil {
			return nil, err
		}
		if p.kind == packetBytes {
			return p.bytes, nil
		}
		l.seen = append(l.seen, p)
	}
}

// waitFor reads until an adapter with one of these product ids is there.
func waitFor(dev device, within time.Duration, products ...uint16) (uint16, error) {
	if s, asks := dev.(standing); asks {
		if there, ok := s.Present(); ok && slices.Contains(products, there) {
			return there, nil
		}
	}
	for deadline := time.Now().Add(within); time.Now().Before(deadline); {
		p, err := dev.Read(time.Until(deadline))
		if err != nil {
			break
		}
		for _, want := range products {
			if p.kind == packetCame && p.product == want {
				return want, nil
			}
		}
	}
	return 0, errNoAdapter
}

const (
	adapterWithin = 5 * time.Second  // for an adapter to be there at all
	restartWithin = 15 * time.Second // for it to come back with its firmware running
)

// startFirmware brings the adapter to where its firmware runs: one that
// waits for it is identified and given the maker's files, and comes back as
// another device; one that runs already is left as it is.
func startFirmware(dev device, files aicboot.FileReader, logger *log.Logger) error {
	product, err := waitFor(dev, adapterWithin, productBoot, productRunning)
	if err != nil {
		return err
	}
	if product == productRunning {
		logger.Printf("the adapter's firmware runs already")
		return nil
	}
	up := aicboot.NewUploader(&bootLink{dev: dev}, files, realSleep{})
	chip, err := up.Identify()
	if err != nil {
		return err
	}
	logger.Printf("an AIC8800 waiting for its firmware: revision %02x, sub-revision %02x", chip.Revision, chip.SubRevision)
	began := time.Now()
	if err := up.Upload(chip); err != nil {
		return fmt.Errorf("uploading the firmware: %w", err)
	}
	logger.Printf("firmware uploaded and started in %d ms", time.Since(began).Milliseconds())
	if _, err := waitFor(dev, restartWithin, productRunning); err != nil {
		return fmt.Errorf("the adapter did not come back with its firmware running: %w", err)
	}
	logger.Printf("the adapter is back with its firmware running")
	return nil
}

// radioOff sends an adapter whose firmware runs back to its boot ROM, where
// its radio is silent; one that waits for its firmware already is left.
func radioOff(dev device, logger *log.Logger) error {
	product, err := waitFor(dev, adapterWithin, productBoot, productRunning)
	if err != nil {
		return err
	}
	if product == productBoot {
		logger.Printf("the adapter's radio is off already")
		return nil
	}
	if err := dev.Write(toMessages, aicboot.StartRequest(aicboot.RebootDelay, aicboot.StartReboot)); err != nil {
		return err
	}
	if _, err := waitFor(dev, restartWithin, productBoot); err != nil {
		return fmt.Errorf("the adapter did not go back to waiting for its firmware: %w", err)
	}
	logger.Printf("the adapter's radio is off")
	return nil
}
