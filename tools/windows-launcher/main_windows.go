package main

import (
	"bufio"
	"embed"
	"encoding/binary"
	"fmt"
	"os"
	"path/filepath"
	"strings"
	"syscall"
	"time"
	"unsafe"
)

//go:embed payload/gasm-run.exe payload/opengta.wasm
var engine embed.FS

var releaseVersion = "dev"

// Unpack into a private, per-process folder. Concurrent games can use separate engine versions.
func runtimeFolder() (string, error) {
	dir, e := os.MkdirTemp("", "OpenGTA-runtime-")
	if e != nil {
		return "", e
	}
	for _, n := range []string{"gasm-run.exe", "opengta.wasm"} {
		b, err := engine.ReadFile("payload/" + n)
		if err == nil {
			err = os.WriteFile(filepath.Join(dir, n), b, 0700)
		}
		if err != nil {
			os.RemoveAll(dir)
			return "", err
		}
	}
	return dir, nil
}

type padState struct {
	Packet         uint32
	Buttons        uint16
	LT, RT         byte
	LX, LY, RX, RY int16
}

func padBits(s padState) uint32 {
	var b uint32
	for i, mask := range []uint16{0x2000, 0x1000, 0x8000, 0x4000, 0x100, 0x200, 0x20, 0x10, 1, 2, 4, 8} {
		if s.Buttons&mask != 0 {
			b |= 1 << i
		}
	}
	if s.LX < -12000 {
		b |= 1 << 10
	}
	if s.LX > 12000 {
		b |= 1 << 11
	}
	if s.LY > 12000 || s.RT > 90 {
		b |= 1 << 8
	}
	if s.LY < -12000 || s.LT > 90 {
		b |= 1 << 9
	}
	return 0x58490000 | b
}
func pollController(f *os.File, stop <-chan struct{}, done chan<- struct{}) {
	defer close(done)
	dll := syscall.NewLazyDLL(filepath.Join(os.Getenv("SystemRoot"), "System32", "xinput1_4.dll"))
	get := dll.NewProc("XInputGetState")
	if get.Find() != nil {
		return
	}
	tick := time.NewTicker(8 * time.Millisecond)
	defer tick.Stop()
	var last [12]byte
	var slot uintptr
	for {
		select {
		case <-stop:
			return
		case <-tick.C:
		}
		var value [12]byte
		for i := uintptr(0); i < 4; i++ {
			var s padState
			idx := (slot + i) % 4
			r, _, _ := get.Call(idx, uintptr(unsafe.Pointer(&s)))
			if r == 0 {
				slot = idx
				binary.LittleEndian.PutUint32(value[:4], padBits(s))
				binary.LittleEndian.PutUint16(value[4:6], uint16(s.LX))
				binary.LittleEndian.PutUint16(value[6:8], uint16(s.LY))
				value[8], value[9], value[10] = s.LT, s.RT, byte(s.Buttons&15)
				break
			}
		}
		if value != last {
			if _, err := f.WriteAt(value[:], 0); err == nil {
				last = value
			}
		}
	}
}
func launch(reader *bufio.Reader) error {
	exe, e := os.Executable()
	if e != nil {
		return e
	}
	root := filepath.Dir(exe)
	fmt.Printf("OpenGTA Modern %s\n\n", releaseVersion)
	fmt.Println("1  Widescreen - uses your saved controls and camera\n2  Classic    - original camera and 4:3 framing\nR  Continue saved game (manual save preferred)\nA  Restore latest mission autosave\n\nXbox controls work in both. M/View opens the map. Esc/Menu pauses. F10 toggles fullscreen.")
	fmt.Print("Choose 1, 2, R or A [Enter for widescreen]: ")
	choice, e := reader.ReadString('\n')
	if e != nil {
		return e
	}
	choice = strings.ToLower(strings.TrimSpace(choice))
	if choice != "" && choice != "1" && choice != "2" && choice != "r" && choice != "a" {
		return fmt.Errorf("choose 1, 2, R or A")
	}
	data, e := gameData(root)
	if e != nil {
		return e
	}
	f, e := os.CreateTemp("", "opengta-pad-*")
	if e != nil {
		return e
	}
	defer os.Remove(f.Name())
	defer f.Close()
	if _, e = f.Write(make([]byte, 12)); e != nil {
		return e
	}
	runDir, e := runtimeFolder()
	if e != nil {
		return e
	}
	defer os.RemoveAll(runDir)
	args := []string{
		filepath.Join(runDir, "opengta.wasm"),
		"--asset-dir", data,
		"--asset", "controller.state=" + f.Name(),
		"--fullscreen-key", "F10",
		"--copy-key", "none",
		"--no-splash",
	}
	if choice == "2" {
		args = append(args, "--param", "wide=0", "--param", "classic_session=1", "--window", "960x720")
	} else {
		args = append(args, "--param", "wide=1", "--param", "stable_camera=1", "--window", "1280x720", "--fullscreen")
	}
	args = append(args, os.Args[1:]...)
	args = append(args, "--param", "clean_checkpoint_reload=1")
	stop, done := make(chan struct{}), make(chan struct{})
	go pollController(f, stop, done)
	defer func() { close(stop); <-done }()
	return runEngine(filepath.Join(runDir, "gasm-run.exe"), root, args, choice)
}
func main() {
	reader := bufio.NewReader(os.Stdin)
	if e := launch(reader); e != nil {
		fmt.Println("\nOpenGTA:", e, "\nPress Enter to close.")
		reader.ReadString('\n')
		os.Exit(1)
	}
}
