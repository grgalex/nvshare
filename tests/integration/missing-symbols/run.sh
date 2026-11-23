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
# On a driver without a function, looking it up under nvshare finds nothing,
# like without nvshare, so applications fall back to what the driver has (#18).

. "$(dirname "$0")/../../lib.sh"

HERE=$(cd "$(dirname "$0")" && pwd)

build_nvshare
build_fake_libcuda
mkdir "$TEST_TMP/old"
TEST_TMP=$TEST_TMP/old build_fake_libcuda -DFAKE_CUDA_OLD_DRIVER
gcc -O2 -Wall -Wextra -o "$TEST_TMP/app" "$HERE/app.c" -L"$TEST_TMP" -lcuda -ldl
start_scheduler

NEWER="cuGetProcAddress_v2 cuLaunchKernelEx cuGraphLaunch cuGraphLaunch_ptsz"
COMMON="cuGetProcAddress cuLaunchKernel_ptsz cuMemcpyHtoD_v2 cuMemAlloc_v2 cuLaunchKernel"

requests() {
	grep -c "Received REQ_LOCK" "$SCHEDULER_LOG" || true
}

# run LIBDIR ARGS...: run the app against the fake driver in LIBDIR.
run() {
	local dir=$1 rc=0
	shift
	LD_LIBRARY_PATH=$dir LD_PRELOAD=$NVSHARE_BIN/libnvshare.so \
		timeout 10 "$TEST_TMP/app" "$@" >"$TEST_TMP/app.log" 2>&1 || rc=$?
	check "app $* runs (status $rc)" [ "$rc" -eq 0 ]
}

for driver in new old; do
	[ "$driver" = new ] && dir=$TEST_TMP || dir=$TEST_TMP/old
	before=$(requests)
	run "$dir" dlsym $NEWER cuStreamBeginCaptureToGraph $COMMON
	for sym in $NEWER; do
		[ "$driver" = new ] && want=libnvshare || want="NULL dlerror"
		check "$driver driver: dlsym($sym) is $want" grep -qx "$sym $want" "$TEST_TMP/app.log"
	done
	check "$driver driver: dlsym(cuStreamBeginCaptureToGraph) is NULL dlerror" \
		grep -qx "cuStreamBeginCaptureToGraph NULL dlerror" "$TEST_TMP/app.log"
	for sym in $COMMON; do
		check "$driver driver: dlsym($sym) is libnvshare" grep -qx "$sym libnvshare" "$TEST_TMP/app.log"
	done
	check "$driver driver: cuLaunchKernel runs" grep -qx "called cuLaunchKernel" "$TEST_TMP/app.log"
	check "$driver driver: cuLaunchKernel waits for the GPU lock" [ "$(requests)" -gt "$before" ]
done

# cuGetProcAddress() of what the driver lacks: not found, like the driver.
run "$TEST_TMP/old" procaddress cuGetProcAddress_v2
check "old driver: cuGetProcAddress(cuGetProcAddress_v2) is not found" \
	grep -qx "returned 500 function untouched" "$TEST_TMP/app.log"
run "$TEST_TMP/old" procaddress cuGetProcAddress cuNoSuchSymbol
check "old driver: cuGetProcAddress(cuGetProcAddress) is ours" \
	grep -qx "returned 0 function libnvshare" "$TEST_TMP/app.log"
check "old driver: and works like the driver's" \
	grep -qx "cuNoSuchSymbol: returned 500 function untouched" "$TEST_TMP/app.log"
run "$TEST_TMP" procaddress cuGetProcAddress_v2
check "new driver: cuGetProcAddress(cuGetProcAddress_v2) is ours" \
	grep -qx "returned 0 function libnvshare" "$TEST_TMP/app.log"

done_testing
