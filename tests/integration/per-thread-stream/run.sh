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
#
# Applications that use the per-thread default stream keep it under nvshare,
# and their launches and copies still wait for the GPU lock.

. "$(dirname "$0")/../../lib.sh"

HERE=$(cd "$(dirname "$0")" && pwd)
PER_THREAD=2 # CU_GET_PROC_ADDRESS_PER_THREAD_DEFAULT_STREAM
FAKE_ENV=

build_nvshare
build_fake_libcuda
gcc -O2 -Wall -Wextra -o "$TEST_TMP/app" "$HERE/app.c" -L"$TEST_TMP" -lcuda -ldl
start_scheduler

# Name requested by the runtime, legacy variant, per-thread variant.
FUNCTIONS="
cuLaunchKernel cuLaunchKernel cuLaunchKernel_ptsz
cuMemcpy cuMemcpy cuMemcpy_ptds
cuMemcpyAsync cuMemcpyAsync cuMemcpyAsync_ptsz
cuMemcpyDtoH cuMemcpyDtoH_v2 cuMemcpyDtoH_v2_ptds
cuMemcpyDtoHAsync cuMemcpyDtoHAsync_v2 cuMemcpyDtoHAsync_v2_ptsz
cuMemcpyHtoD cuMemcpyHtoD_v2 cuMemcpyHtoD_v2_ptds
cuMemcpyHtoDAsync cuMemcpyHtoDAsync_v2 cuMemcpyHtoDAsync_v2_ptsz
cuMemcpyDtoD cuMemcpyDtoD_v2 cuMemcpyDtoD_v2_ptds
cuMemcpyDtoDAsync cuMemcpyDtoDAsync_v2 cuMemcpyDtoDAsync_v2_ptsz
cuGraphLaunch cuGraphLaunch cuGraphLaunch_ptsz
"

requests() {
	grep -c "Received REQ_LOCK" "$SCHEDULER_LOG" || true
}

# expect DESCRIPTION VARIANT ARGS...: run the app with ARGS, check that it
# called VARIANT of the fake driver and asked for the GPU lock.
expect() {
	local desc=$1 variant=$2 before rc=0
	shift 2
	before=$(requests)
	env $FAKE_ENV LD_LIBRARY_PATH=$TEST_TMP \
		LD_PRELOAD=$NVSHARE_BIN/libnvshare.so \
		timeout 10 "$TEST_TMP/app" "$@" >"$TEST_TMP/app.log" 2>&1 || rc=$?
	check "$desc: calls $variant (status $rc)" grep -qx "called $variant" "$TEST_TMP/app.log"
	check "$desc: waits for the GPU lock" [ "$(requests)" -gt "$before" ]
	if [ "$1" = procaddress ]; then
		check "$desc: reports success" grep -qx "status 0" "$TEST_TMP/app.log"
	fi
}

while read -r name legacy per_thread; do
	[ -n "$name" ] || continue
	expect "cuGetProcAddress($name)" "$legacy" procaddress "$name" 0
	expect "cuGetProcAddress($name, per-thread)" "$per_thread" procaddress "$name" "$PER_THREAD"
	expect "dlsym($legacy)" "$legacy" dlsym "$legacy"
	expect "dlsym($per_thread)" "$per_thread" dlsym "$per_thread"
	check "libnvshare exports $per_thread" grep -qx "$per_thread" \
		<(nm -D --defined-only "$NVSHARE_BIN/libnvshare.so" | awk '{print $3}')
done <<<"$FUNCTIONS"

# If the driver's answer is unknown, or its lookup fails, keep the legacy
# default stream hooks, as before.
FAKE_ENV=FAKE_CUDA_UNKNOWN_PROCS=1
expect "unknown cuGetProcAddress(cuLaunchKernel)" cuLaunchKernel procaddress cuLaunchKernel "$PER_THREAD"
check "unknown cuGetProcAddress(cuLaunchKernel): no warning" not_grep "Can't hook" "$TEST_TMP/app.log"
expect "unknown cuGetProcAddress(cuMemcpyHtoD)" cuMemcpyHtoD_v2 procaddress cuMemcpyHtoD "$PER_THREAD"
FAKE_ENV=FAKE_CUDA_FAIL_PROCS=1
expect "failed cuGetProcAddress(cuLaunchKernel)" cuLaunchKernel procaddress cuLaunchKernel "$PER_THREAD"
expect "failed cuGetProcAddress(cuMemcpyDtoDAsync)" cuMemcpyDtoDAsync_v2 procaddress cuMemcpyDtoDAsync "$PER_THREAD"

# What the driver doesn't have stays missing: NULL, status not found.
for name in cuFooBar cuStreamBeginCaptureToGraph; do
	rc=0
	LD_LIBRARY_PATH=$TEST_TMP LD_PRELOAD=$NVSHARE_BIN/libnvshare.so \
		timeout 10 "$TEST_TMP/app" procaddress "$name" "$PER_THREAD" \
		>"$TEST_TMP/app.log" 2>&1 || rc=$?
	check "missing $name: lookup succeeds (status $rc)" [ "$rc" -eq 0 ]
	check "missing $name: no function" grep -qx "no function" "$TEST_TMP/app.log"
	check "missing $name: status not found" grep -qx "status 1" "$TEST_TMP/app.log"
	check "missing $name: no warning" not_grep "Can't hook" "$TEST_TMP/app.log"
done

done_testing
