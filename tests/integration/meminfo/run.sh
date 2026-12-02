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
# The free memory nvshare reports is what the app may still allocate: GPU
# memory minus the reserve, minus what the app has allocated. With
# single-process oversubscription, it stays GPU memory minus the reserve, so
# apps that size their memory by it keep growing past the GPU's.

. "$(dirname "$0")/../../lib.sh"

HERE=$(cd "$(dirname "$0")" && pwd)

build_nvshare
build_fake_libcuda "$HERE/gpu.c"
gcc -O2 -Wall -Wextra -o "$TEST_TMP/app" "$HERE/app.c" -L"$TEST_TMP" -lcuda
start_scheduler

run_app() {
	LD_LIBRARY_PATH=$TEST_TMP LD_PRELOAD=$NVSHARE_BIN/libnvshare.so \
		timeout 30 "$TEST_TMP/app" >"$TEST_TMP/$1.log" 2>&1
}

# value LOG STEP KEY: KEY's value at STEP
value() {
	sed -n "s/^$2 $3=\([0-9-]*\)$/\1/p" "$TEST_TMP/$1.log"
}

# 8 GiB GPU, 1.5 GiB reserve
run_app main
check "free memory at the start is GPU memory minus the reserve ($(value main start free) MiB)" \
	[ "$(value main start free)" = 6656 ]
check "allocating 1 GiB leaves 1 GiB less ($(value main alloc-1g free) MiB)" \
	[ "$(value main alloc-1g free)" = 5632 ]
check "allocating 2 GiB more leaves 2 GiB less ($(value main alloc-2g free) MiB)" \
	[ "$(value main alloc-2g free)" = 3584 ]
check "freeing 1 GiB gives it back ($(value main free-1g free) MiB)" \
	[ "$(value main free-1g free)" = 4608 ]
check "allocating more than is free fails ($(value main alloc-5g status))" \
	[ "$(value main alloc-5g status)" = 2 ]
check "... and leaves free memory as it was ($(value main alloc-5g free) MiB)" \
	[ "$(value main alloc-5g free)" = 4608 ]

NVSHARE_ENABLE_SINGLE_OVERSUB=1 run_app oversub
check "with single-process oversubscription, allocating past the GPU's memory works" \
	[ "$(value oversub alloc-5g status)" = 0 ]
for step in start alloc-1g alloc-2g free-1g alloc-5g; do
	check "... and free memory stays GPU memory minus the reserve after $step ($(value oversub $step free) MiB)" \
		[ "$(value oversub $step free)" = 6656 ]
done

done_testing
