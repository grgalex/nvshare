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
	"path/filepath"
	"strings"
	"testing"

	"golang.org/x/net/context"
	pluginapi "k8s.io/kubelet/pkg/apis/deviceplugin/v1beta1"
)

func allocate(t *testing.T) *pluginapi.ContainerAllocateResponse {
	m := &NvshareDevicePlugin{devs: []*pluginapi.Device{{ID: "GPU-x__0", Health: pluginapi.Healthy}}}
	resp, err := m.Allocate(context.Background(), &pluginapi.AllocateRequest{
		ContainerRequests: []*pluginapi.ContainerAllocateRequest{{DevicesIDs: []string{"GPU-x__0"}}},
	})
	if err != nil || len(resp.ContainerResponses) != 1 {
		t.Fatalf("Allocate: %v, %v", resp, err)
	}
	return resp.ContainerResponses[0]
}

func mounted(r *pluginapi.ContainerAllocateResponse, host string) *pluginapi.Mount {
	for _, m := range r.Mounts {
		if m.HostPath == host {
			return m
		}
	}
	return nil
}

// A restarted scheduler replaces its socket: Pods must see the directory, not
// the old socket file
func TestAllocateMountsTheSocketDirectory(t *testing.T) {
	r := allocate(t)
	m := mounted(r, "/var/run/nvshare")
	if m == nil || m.ContainerPath != "/var/run/nvshare" || !m.ReadOnly {
		t.Fatalf("no read-only mount of /var/run/nvshare: %v", r.Mounts)
	}
	if mounted(r, "/var/run/nvshare/scheduler.sock") != nil {
		t.Fatalf("the socket file is mounted: %v", r.Mounts)
	}
}

// A writable bind of libnvshare in the socket's directory would be writable in
// every Pod: the directory's read-only mount doesn't cover mounts in it
func TestLibnvshareIsntInTheSocketDirectory(t *testing.T) {
	for _, m := range allocate(t).Mounts {
		if strings.HasSuffix(m.HostPath, "libnvshare.so") &&
			filepath.Dir(m.HostPath) == "/var/run/nvshare" {
			t.Fatalf("libnvshare is in the socket's directory: %v", m)
		}
	}
}

func TestAllocatePreloadsLibnvshare(t *testing.T) {
	r := allocate(t)
	if r.Envs["LD_PRELOAD"] != "/usr/lib/nvshare/libnvshare.so" {
		t.Fatalf("LD_PRELOAD = %q", r.Envs["LD_PRELOAD"])
	}
	var m *pluginapi.Mount
	for _, x := range r.Mounts {
		if x.ContainerPath == "/usr/lib/nvshare/libnvshare.so" {
			m = x
		}
	}
	if m == nil || !m.ReadOnly {
		t.Fatalf("libnvshare isn't mounted: %v", r.Mounts)
	}
}
