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
# nvshare keeps track of an app's allocations correctly while several of its
# threads allocate and free memory at the same time, and they get no more than
# fits together.

. "$(dirname "$0")/../../lib.sh"

HERE=$(cd "$(dirname "$0")" && pwd)

build_nvshare
build_fake_libcuda "$HERE/gpu.c"
gcc -O2 -Wall -Wextra -o "$TEST_TMP/app" "$HERE/app.c" -L"$TEST_TMP" -lcuda -lpthread
start_scheduler

LD_LIBRARY_PATH=$TEST_TMP LD_PRELOAD=$NVSHARE_BIN/libnvshare.so \
	timeout 120 "$TEST_TMP/app" 1 160000 >"$TEST_TMP/one.log" 2>&1 || true
check "one thread allocating and freeing gives all of it back ($(grep -m1 'before=' "$TEST_TMP/one.log"))" \
	grep -qE '^before=([0-9]+) after=\1 failed=0$' "$TEST_TMP/one.log"

for run in 1 2 3 4 5; do
	rc=0
	LD_LIBRARY_PATH=$TEST_TMP LD_PRELOAD=$NVSHARE_BIN/libnvshare.so \
		timeout 120 "$TEST_TMP/app" 8 20000 >"$TEST_TMP/run$run.log" 2>&1 || rc=$?
	result=$(grep -m1 'before=' "$TEST_TMP/run$run.log" || tail -n 1 "$TEST_TMP/run$run.log")
	check "run $run: 8 threads allocating and freeing at once (status $rc: $result)" [ "$rc" = 0 ]
	check "... every allocation succeeded" grep -q 'failed=0$' "$TEST_TMP/run$run.log"
	check "... and freeing all of it gives all of it back" \
		grep -qE '^before=([0-9]+) after=\1 ' "$TEST_TMP/run$run.log"
done

# 8 GiB GPU, 1.5 GiB reserve: 104 allocations of 64 MiB fit
for run in 1 2 3; do
	FAKE_ALLOC_DELAY_US=2000 LD_LIBRARY_PATH=$TEST_TMP LD_PRELOAD=$NVSHARE_BIN/libnvshare.so \
		timeout 120 "$TEST_TMP/app" 8 0 >"$TEST_TMP/fill$run.log" 2>&1 || true
	got=$(sed -n 's/^got=//p' "$TEST_TMP/fill$run.log")
	check "run $run: 8 threads filling the GPU at once get exactly what fits (${got:-?} of 6656 MiB)" \
		[ "${got:-0}" = 6656 ]
done

done_testing
