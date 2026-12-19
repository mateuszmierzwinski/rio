// Command gothreadnames is threadnames for Go (plan K1.6): two goroutines,
// each locked to its thread, name those threads with prctl and sleep so that
// somebody can look.
package main

import (
	"flag"
	"fmt"
	"os"
	"runtime"
	"sync"
	"syscall"
	"time"
	"unsafe"
)

var seconds = flag.Int("seconds", 60, "how long to stay")

// nameThread names the calling thread; the caller holds it locked.
func nameThread(name string) error {
	p, err := syscall.BytePtrFromString(name)
	if err != nil {
		return err
	}
	_, _, errno := syscall.RawSyscall(syscall.SYS_PRCTL, syscall.PR_SET_NAME, uintptr(unsafe.Pointer(p)), 0)
	if errno != 0 {
		return errno
	}
	return nil
}

func main() {
	flag.Parse()
	var named, done sync.WaitGroup
	for _, name := range []string{"go-reader", "go-writer"} {
		named.Add(1)
		done.Go(func() {
			runtime.LockOSThread()
			err := nameThread(name)
			named.Done()
			if err != nil {
				fmt.Println("names: FAILED", err)
				os.Exit(1)
			}
			// A sleep in the kernel: time.Sleep would give the thread up.
			ts := syscall.NsecToTimespec(int64(*seconds) * int64(time.Second))
			for syscall.Nanosleep(&ts, &ts) == syscall.EINTR {
			}
		})
	}
	named.Wait()
	fmt.Println("names: ready")
	done.Wait()
}
