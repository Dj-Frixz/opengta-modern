package main

import (
	"os"
	"os/exec"
)

// Guest exit codes declared in src/app.h. The runner propagates them
// after closing the guest, so a save replay always gets a fresh instance.
const (
	reloadManual = 42
	reloadAuto   = 43
)

func runEngine(exe, dir string, args []string, menuChoice string) error {
	launch := ""
	switch menuChoice {
	case "r":
		launch = "resume_checkpoint=1"
	case "a":
		launch = "resume_autosave=1"
	}
	for {
		commandArgs := append([]string(nil), args...)
		if launch != "" {
			commandArgs = append(commandArgs, "--param", launch)
		}
		cmd := exec.Command(exe, commandArgs...)
		cmd.Dir = dir
		cmd.Stdout, cmd.Stderr = os.Stdout, os.Stderr
		err := cmd.Run()
		exit, ok := err.(*exec.ExitError)
		if !ok {
			return err
		}
		switch exit.ExitCode() {
		case reloadManual:
			launch = "launch_checkpoint=manual"
		case reloadAuto:
			launch = "launch_checkpoint=auto"
		default:
			return err
		}
	}
}
