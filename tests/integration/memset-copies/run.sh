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
# Memsets, 2D/3D, peer and array copies, prefetches, discards, decompressions
# and batched copies wait for the GPU lock, in their legacy and per-thread
# default stream variants.

. "$(dirname "$0")/../../lib.sh"

HERE=$(cd "$(dirname "$0")" && pwd)
PER_THREAD=2 # CU_GET_PROC_ADDRESS_PER_THREAD_DEFAULT_STREAM

build_nvshare
build_fake_libcuda
gcc -O2 -Wall -Wextra -o "$TEST_TMP/app" "$HERE/../per-thread-stream/app.c" \
	-L"$TEST_TMP" -lcuda -ldl
start_scheduler

# Name requested by the runtime, legacy variant, per-thread variant.
FUNCTIONS="
cuMemsetD8 cuMemsetD8_v2 cuMemsetD8_v2_ptds
cuMemsetD16 cuMemsetD16_v2 cuMemsetD16_v2_ptds
cuMemsetD32 cuMemsetD32_v2 cuMemsetD32_v2_ptds
cuMemsetD2D8 cuMemsetD2D8_v2 cuMemsetD2D8_v2_ptds
cuMemsetD2D16 cuMemsetD2D16_v2 cuMemsetD2D16_v2_ptds
cuMemsetD2D32 cuMemsetD2D32_v2 cuMemsetD2D32_v2_ptds
cuMemsetD8Async cuMemsetD8Async cuMemsetD8Async_ptsz
cuMemsetD16Async cuMemsetD16Async cuMemsetD16Async_ptsz
cuMemsetD32Async cuMemsetD32Async cuMemsetD32Async_ptsz
cuMemsetD2D8Async cuMemsetD2D8Async cuMemsetD2D8Async_ptsz
cuMemsetD2D16Async cuMemsetD2D16Async cuMemsetD2D16Async_ptsz
cuMemsetD2D32Async cuMemsetD2D32Async cuMemsetD2D32Async_ptsz
cuMemcpy2D cuMemcpy2D_v2 cuMemcpy2D_v2_ptds
cuMemcpy2DUnaligned cuMemcpy2DUnaligned_v2 cuMemcpy2DUnaligned_v2_ptds
cuMemcpy2DAsync cuMemcpy2DAsync_v2 cuMemcpy2DAsync_v2_ptsz
cuMemcpy3D cuMemcpy3D_v2 cuMemcpy3D_v2_ptds
cuMemcpy3DAsync cuMemcpy3DAsync_v2 cuMemcpy3DAsync_v2_ptsz
cuMemcpy3DPeer cuMemcpy3DPeer cuMemcpy3DPeer_ptds
cuMemcpy3DPeerAsync cuMemcpy3DPeerAsync cuMemcpy3DPeerAsync_ptsz
cuMemcpyPeer cuMemcpyPeer cuMemcpyPeer_ptds
cuMemcpyPeerAsync cuMemcpyPeerAsync cuMemcpyPeerAsync_ptsz
cuMemcpyAtoH cuMemcpyAtoH_v2 cuMemcpyAtoH_v2_ptds
cuMemcpyAtoHAsync cuMemcpyAtoHAsync_v2 cuMemcpyAtoHAsync_v2_ptsz
cuMemcpyHtoA cuMemcpyHtoA_v2 cuMemcpyHtoA_v2_ptds
cuMemcpyHtoAAsync cuMemcpyHtoAAsync_v2 cuMemcpyHtoAAsync_v2_ptsz
cuMemcpyAtoD cuMemcpyAtoD_v2 cuMemcpyAtoD_v2_ptds
cuMemcpyDtoA cuMemcpyDtoA_v2 cuMemcpyDtoA_v2_ptds
cuMemcpyAtoA cuMemcpyAtoA_v2 cuMemcpyAtoA_v2_ptds
cuMemPrefetchAsync cuMemPrefetchAsync_v2 cuMemPrefetchAsync_v2_ptsz
cuMemcpyBatchAsync cuMemcpyBatchAsync_v2 cuMemcpyBatchAsync_v2_ptsz
cuMemcpy3DBatchAsync cuMemcpy3DBatchAsync_v2 cuMemcpy3DBatchAsync_v2_ptsz
cuMemPrefetchBatchAsync cuMemPrefetchBatchAsync cuMemPrefetchBatchAsync_ptsz
cuMemDiscardBatchAsync cuMemDiscardBatchAsync cuMemDiscardBatchAsync_ptsz
cuMemDiscardAndPrefetchBatchAsync cuMemDiscardAndPrefetchBatchAsync cuMemDiscardAndPrefetchBatchAsync_ptsz
cuMemBatchDecompressAsync cuMemBatchDecompressAsync cuMemBatchDecompressAsync_ptsz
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
	LD_LIBRARY_PATH=$TEST_TMP LD_PRELOAD=$NVSHARE_BIN/libnvshare.so \
		timeout 10 "$TEST_TMP/app" "$@" >"$TEST_TMP/app.log" 2>&1 || rc=$?
	check "$desc: calls $variant (status $rc)" grep -qx "called $variant" "$TEST_TMP/app.log"
	check "$desc: waits for the GPU lock" [ "$(requests)" -gt "$before" ]
}

while read -r name legacy per_thread; do
	[ -n "$name" ] || continue
	expect "cuGetProcAddress($name)" "$legacy" procaddress "$name" 0
	expect "cuGetProcAddress($name, per-thread)" "$per_thread" procaddress "$name" "$PER_THREAD"
	expect "dlsym($legacy)" "$legacy" dlsym "$legacy"
	expect "dlsym($per_thread)" "$per_thread" dlsym "$per_thread"
done <<<"$FUNCTIONS"

# Variants that newer runtimes replaced (CUDA 12.2 and 13.0), still used by older ones.
for old in cuMemPrefetchAsync cuMemcpyBatchAsync cuMemcpy3DBatchAsync; do
	expect "dlsym($old)" "$old" dlsym "$old"
	expect "dlsym(${old}_ptsz)" "${old}_ptsz" dlsym "${old}_ptsz"
done

done_testing
