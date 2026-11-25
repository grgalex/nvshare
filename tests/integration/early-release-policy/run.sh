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
# When an application gives the GPU lock back early: once it has submitted
# nothing for a while and its work on the GPU has finished, and never while it
# waits for its kernels, is in a launch call, or blocks its own launches.

. "$(dirname "$0")/../../lib.sh"

HERE=$(cd "$(dirname "$0")" && pwd)

build_nvshare
build_fake_libcuda "$HERE/gpu.c"
mv "$TEST_TMP/libnvidia-ml.so.1" "$TEST_TMP/nvml-broken.so"
build_fake_nvml
mv "$TEST_TMP/libnvidia-ml.so.1" "$TEST_TMP/nvml-idle.so"
gcc -O2 -Wall -Wextra -o "$TEST_TMP/app" "$HERE/app.c" -L"$TEST_TMP" -lcuda
export FAKE_GPU_FILE=$TEST_TMP/gpu
# Idle for 1 s instead of 5 s, to keep the test short
export NVSHARE_EARLY_RELEASE_SECONDS=1
start_scheduler
# Only early release hands the lock over: TQ is longer than any case
"$NVSHARE_BIN/nvsharectl" -T 120

# use_nvml broken|idle
use_nvml() {
	cp "$TEST_TMP/nvml-$1.so" "$TEST_TMP/libnvidia-ml.so.1"
	: >"$FAKE_GPU_FILE"
}

run_app() {
	LD_LIBRARY_PATH=$TEST_TMP LD_PRELOAD=$NVSHARE_BIN/libnvshare.so \
		timeout 60 "$TEST_TMP/app" "${@:2}" >"$TEST_TMP/$1.log" 2>&1
}

# waiter_ms NAME [MS]: start a waiter 1 s from now; print its lock wait in ms.
waiter_ms() {
	sleep 1
	run_app "$1" waiter "${2:-0}"
	sed -n 's/^lock after \([0-9]*\) ms$/\1/p' "$TEST_TMP/$1.log"
}

use_nvml broken
run_app idle idle 20 &
pid=$!
ms=$(waiter_ms waiter-idle)
wait $pid
check "an idle client releases after the idle time (${ms:-?} ms)" [ "${ms:-99999}" -lt 3000 ]

for nvml in broken idle; do
	use_nvml $nvml
	run_app outstanding-$nvml outstanding 15000 20 &
	pid=$!
	ms=$(waiter_ms waiter-outstanding-$nvml)
	wait $pid
	check "nvml $nvml: no release while our kernel runs (${ms:-?} ms)" \
		not_grep OVERLAP "$TEST_TMP/waiter-outstanding-$nvml.log"
done

# 4 kernels of 4 s back to back: the waiter must wait for all of them
use_nvml broken
run_app syncloop syncloop 4000 4 &
pid=$!
ms=$(waiter_ms waiter-syncloop)
wait $pid
check "a client waiting for its kernels keeps the lock (waiter ${ms:-?} ms)" \
	[ "${ms:-0}" -ge 14000 ]

# Kernels end just before the idle time, the app follows up 200 ms later
use_nvml broken
run_app tailloop tailloop 900 12 &
pid=$!
ms=$(waiter_ms waiter-tailloop)
wait $pid
check "a client busy until just before the idle time keeps the lock (waiter ${ms:-?} ms)" \
	[ "${ms:-0}" -ge 11000 ]

use_nvml broken
run_app slowlaunch slowlaunch 3000 10 &
pid=$!
sleep 1
run_app waiter-slowlaunch waiter 15000
wait $pid
check "no release during a launch call" not_grep OVERLAP "$TEST_TMP/slowlaunch.log"

use_nvml broken
run_app launchlat launchlat 25000 12
ms=$(sed -n 's/^launch took \([0-9]*\) ms$/\1/p' "$TEST_TMP/launchlat.log")
check "checking for idleness doesn't block launches (${ms:-?} ms)" [ "${ms:-99999}" -lt 1000 ]

done_testing
