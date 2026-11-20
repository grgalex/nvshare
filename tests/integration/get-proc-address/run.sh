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
# The CUDA runtime gets cuGetProcAddress through cuGetProcAddress itself, and
# looks up everything else with what it got. That lookup must behave like the
# driver's, and still return functions that wait for the GPU lock.

. "$(dirname "$0")/../../lib.sh"

HERE=$(cd "$(dirname "$0")" && pwd)

build_nvshare
build_fake_libcuda
gcc -O2 -Wall -Wextra -o "$TEST_TMP/app" "$HERE/app.c" -L"$TEST_TMP" -lcuda
start_scheduler

requests() {
	grep -c "Received REQ_LOCK" "$SCHEDULER_LOG" || true
}

# run DESCRIPTION ARGS...: run the app with ARGS, check that it finished.
run() {
	local desc=$1 rc=0
	shift
	LD_LIBRARY_PATH=$TEST_TMP LD_PRELOAD=$NVSHARE_BIN/libnvshare.so \
		timeout 10 "$TEST_TMP/app" "$@" >"$TEST_TMP/app.log" 2>&1 || rc=$?
	check "$desc: runs (status $rc)" [ "$rc" -eq 0 ]
}

for via in v1 v2; do
	# From CUDA 12.0, a missing symbol is not an error: NULL, status not found.
	run "$via 12080 missing" "$via" 12080 cuNoSuchSymbol
	check "$via 12080 missing: NULL, status not found" \
		grep -qx "returned 0 status 1 function NULL" "$TEST_TMP/app.log"

	before=$(requests)
	run "$via 12080 cuLaunchKernel" "$via" 12080 cuLaunchKernel
	check "$via 12080 cuLaunchKernel: found, status success" \
		grep -qx "returned 0 status 0 function found" "$TEST_TMP/app.log"
	check "$via 12080 cuLaunchKernel: calls it" grep -qx "called cuLaunchKernel" "$TEST_TMP/app.log"
	check "$via 12080 cuLaunchKernel: waits for the GPU lock" [ "$(requests)" -gt "$before" ]

	# Before CUDA 12.0, a missing symbol is an error, as before.
	run "$via 11030 missing" "$via" 11030 cuNoSuchSymbol
	check "$via 11030 missing: error, untouched" \
		grep -qx "returned 500 status 77 function untouched" "$TEST_TMP/app.log"

	before=$(requests)
	run "$via 11030 cuLaunchKernel" "$via" 11030 cuLaunchKernel
	check "$via 11030 cuLaunchKernel: found" \
		grep -qx "returned 0 status 77 function found" "$TEST_TMP/app.log"
	check "$via 11030 cuLaunchKernel: calls it" grep -qx "called cuLaunchKernel" "$TEST_TMP/app.log"
	check "$via 11030 cuLaunchKernel: waits for the GPU lock" [ "$(requests)" -gt "$before" ]
done

done_testing
