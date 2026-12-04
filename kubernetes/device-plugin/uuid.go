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
	"bufio"
	"fmt"
	"os"
	"path/filepath"
	"regexp"
	"strings"
)

// The node's GPUs, as the NVIDIA driver shows them, and our devices: with
// CDI, the NVIDIA container runtime adds only our GPU's /dev/nvidiaN.
const (
	NvidiaProcGPUsDir = "/proc/driver/nvidia/gpus"
	DevDir            = "/dev"
)

var gpuDevice = regexp.MustCompile(`^nvidia([0-9]+)$`)

// needsUUIDLookup tells whether NVIDIA_VISIBLE_DEVICES doesn't name our GPU.
// With CDI, the NVIDIA container runtime gives us the GPU and sets it to
// "void" in our environment.
func needsUUIDLookup(value string) bool {
	switch value {
	case "", "void", "all", "none":
		return true
	}
	return false
}

// gpuUUID returns the UUID of the GPU whose /dev/nvidiaN is the only one in
// devDir, from its information in procDir, a /proc/driver/nvidia/gpus.
func gpuUUID(procDir, devDir string) (string, error) {
	devs, err := os.ReadDir(devDir)
	if err != nil {
		return "", err
	}
	var minors []string
	for _, d := range devs {
		if m := gpuDevice.FindStringSubmatch(d.Name()); m != nil {
			minors = append(minors, m[1])
		}
	}
	if len(minors) != 1 {
		return "", fmt.Errorf("found %d GPU devices in %s, want 1", len(minors), devDir)
	}
	infos, err := filepath.Glob(filepath.Join(procDir, "*", "information"))
	if err != nil {
		return "", err
	}
	for _, info := range infos {
		fields, err := readInformation(info)
		if err != nil {
			return "", err
		}
		if fields["Device Minor"] != minors[0] {
			continue
		}
		if fields["GPU UUID"] == "" {
			return "", fmt.Errorf("no GPU UUID in %s", info)
		}
		return fields["GPU UUID"], nil
	}
	return "", fmt.Errorf("no GPU with device minor %s in %s", minors[0], procDir)
}

// readInformation returns the "key: value" fields of an information file.
func readInformation(path string) (map[string]string, error) {
	f, err := os.Open(path)
	if err != nil {
		return nil, err
	}
	defer f.Close()
	fields := make(map[string]string)
	scanner := bufio.NewScanner(f)
	for scanner.Scan() {
		if key, value, found := strings.Cut(scanner.Text(), ":"); found {
			fields[strings.TrimSpace(key)] = strings.TrimSpace(value)
		}
	}
	return fields, scanner.Err()
}
