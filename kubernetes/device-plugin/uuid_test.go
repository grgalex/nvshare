/*
 * Copyright (c) 2026 Georgios Alexopoulos
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

package main

import (
	"fmt"
	"os"
	"path/filepath"
	"testing"
)

const uuid0 = "GPU-4251c5d9-0b33-6082-c9e4-02acda51418c"
const uuid1 = "GPU-9a0c11e2-5d6f-4b7a-8e33-0f1d2c3b4a59"

// information is a GPU's /proc/driver/nvidia/gpus/<bus>/information.
func information(uuid string, minor int) string {
	return fmt.Sprintf("Model: \t\t NVIDIA A100 80GB PCIe\nIRQ:   \t\t 211\n"+
		"GPU UUID: \t %s\nVideo BIOS: \t 92.00.a0.00.05\nBus Type: \t PCIe\n"+
		"DMA Size: \t 47 bits\nDevice Minor: \t %d\n", uuid, minor)
}

// fakeProc makes a /proc/driver/nvidia/gpus with a GPU per bus ID, each with
// the given information file.
func fakeProc(t *testing.T, gpus map[string]string) string {
	dir := t.TempDir()
	for bus, info := range gpus {
		if err := os.Mkdir(filepath.Join(dir, bus), 0755); err != nil {
			t.Fatal(err)
		}
		if err := os.WriteFile(filepath.Join(dir, bus, "information"), []byte(info), 0644); err != nil {
			t.Fatal(err)
		}
	}
	return dir
}

// fakeDev makes a /dev with the given files, e.g. nvidia0, nvidiactl.
func fakeDev(t *testing.T, names ...string) string {
	dir := t.TempDir()
	for _, n := range names {
		if err := os.WriteFile(filepath.Join(dir, n), nil, 0644); err != nil {
			t.Fatal(err)
		}
	}
	return dir
}

func TestGPUUUIDOneGPU(t *testing.T) {
	proc := fakeProc(t, map[string]string{"0000:21:00.0": information(uuid0, 0)})
	uuid, err := gpuUUID(proc, fakeDev(t, "nvidia0", "nvidiactl", "nvidia-uvm"))
	if err != nil || uuid != uuid0 {
		t.Fatalf("got %q, %v", uuid, err)
	}
}

// With CDI, /proc shows all of the node's GPUs, /dev only ours
func TestGPUUUIDOneOfTwoGPUs(t *testing.T) {
	proc := fakeProc(t, map[string]string{
		"0000:21:00.0": information(uuid0, 0),
		"0000:41:00.0": information(uuid1, 1),
	})
	uuid, err := gpuUUID(proc, fakeDev(t, "nvidia1", "nvidiactl", "nvidia-uvm"))
	if err != nil || uuid != uuid1 {
		t.Fatalf("got %q, %v", uuid, err)
	}
}

func TestGPUUUIDTwoDevices(t *testing.T) {
	proc := fakeProc(t, map[string]string{
		"0000:21:00.0": information(uuid0, 0),
		"0000:41:00.0": information(uuid1, 1),
	})
	if uuid, err := gpuUUID(proc, fakeDev(t, "nvidia0", "nvidia1")); err == nil {
		t.Fatalf("got %q, want an error", uuid)
	}
}

func TestGPUUUIDNoGPU(t *testing.T) {
	if uuid, err := gpuUUID(fakeProc(t, nil), fakeDev(t, "nvidiactl")); err == nil {
		t.Fatalf("got %q, want an error", uuid)
	}
}

func TestGPUUUIDDeviceNotInProc(t *testing.T) {
	proc := fakeProc(t, map[string]string{"0000:21:00.0": information(uuid0, 0)})
	if uuid, err := gpuUUID(proc, fakeDev(t, "nvidia3")); err == nil {
		t.Fatalf("got %q, want an error", uuid)
	}
}

func TestGPUUUIDNoUUID(t *testing.T) {
	proc := fakeProc(t, map[string]string{"0000:21:00.0": "Model: \t\t NVIDIA A100\nDevice Minor: \t 0\n"})
	if uuid, err := gpuUUID(proc, fakeDev(t, "nvidia0")); err == nil {
		t.Fatalf("got %q, want an error", uuid)
	}
}

func TestGPUUUIDMissingProc(t *testing.T) {
	if uuid, err := gpuUUID(filepath.Join(t.TempDir(), "none"), fakeDev(t, "nvidia0")); err == nil {
		t.Fatalf("got %q, want an error", uuid)
	}
}

func TestNeedsLookup(t *testing.T) {
	for value, want := range map[string]bool{
		"void": true, "all": true, "none": true, "": true,
		"GPU-4251c5d9-0b33-6082-c9e4-02acda51418c": false,
		"/var/run/nvidia-container-devices":        false,
	} {
		if got := needsUUIDLookup(value); got != want {
			t.Errorf("needsUUIDLookup(%q) = %v, want %v", value, got, want)
		}
	}
}
