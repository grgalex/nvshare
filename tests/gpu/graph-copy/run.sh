#!/bin/bash
#
# Copyright (c) 2026 Georgios Alexopoulos
#
# Licensed under the Apache License, Version 2.0 (the "License");
# you may not use this file except in compliance with the License.
# You may obtain a copy of the License at
#
#     http://www.apache.org/licenses/LICENSE-2.0
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS,
# WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
# See the License for the specific language governing permissions and
# limitations under the License.
#
# A graph's copy from GPU memory to the host is complete once its stream is
# synced. nvshare makes GPU memory managed, which hits an NVIDIA driver bug: the
# sync returns before the copy has landed, unless more work follows the graph,
# which nvshare adds.
#
# Also reports whether the driver still has the bug, without nvshare. Once it
# doesn't, the workaround (fence_graph() in src/hook.c) may be removable.

. "$(dirname "$0")/../../lib.sh"

HERE=$(cd "$(dirname "$0")" && pwd)
NVCC=${NVCC:-nvcc}

[ -e /dev/nvidiactl ] || skip_all "no NVIDIA GPU found"
[ -n "$(command -v "$NVCC")" ] || skip_all "$NVCC not found"

build_nvshare
"$NVCC" -O2 -o "$TEST_TMP/repro" "$HERE/repro.cu"
start_scheduler

# incomplete LOG: how many launches were incomplete after the sync
incomplete() {
	sed -n 's/^incomplete \([0-9]*\) of .*/\1/p' "$1"
}

# The repro exits 1 when a copy was incomplete
LD_PRELOAD=$NVSHARE_BIN/libnvshare.so timeout 120 "$TEST_TMP/repro" \
	>"$TEST_TMP/nvshare.log" 2>&1 || true
n=$(incomplete "$TEST_TMP/nvshare.log")
check "under nvshare, graph copies are complete after the sync (${n:-?} of 20 incomplete)" \
	[ "${n:-1}" = 0 ]

timeout 120 "$TEST_TMP/repro" managed >"$TEST_TMP/driver.log" 2>&1 || true
n=$(incomplete "$TEST_TMP/driver.log")
driver=$(nvidia-smi --query-gpu=driver_version --format=csv,noheader | head -1)
if [ "${n:-0}" -gt 0 ]; then
	echo "# driver $driver still has the graph copy bug ($n of 20 incomplete)"
else
	echo "# NOTE: driver $driver no longer shows the graph copy bug" \
		"(${n:-?} of 20 incomplete): the workaround may be removable"
fi

done_testing
