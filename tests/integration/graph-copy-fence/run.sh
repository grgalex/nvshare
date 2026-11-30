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
# A graph launch is followed by a 1-byte memset on its stream: otherwise a
# sync can return before the graph's copies from managed memory to the host
# have landed. Without context ids, or memory for the memset, a host function
# does the same.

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

# after LOG CASE: the calls the app's CASE made, one per line
after() {
	awk -v c="case $2" '$0 == c { on = 1; next } /^case / { on = 0 } on && !/^\[NVSHARE/' "$TEST_TMP/$1.log"
}

# calls LOG CASE REGEX: how many of the calls CASE made match REGEX
calls() {
	after "$1" "$2" | grep -cx -- "$3" || true
}

run_app main
check "a launch is followed by a 1-byte memset on its stream" \
	[ "$(calls main first 'memset 0x[0-9a-f]* 0 1 0x100')" = 1 ]
check "the same context reuses its buffer" [ "$(calls main again 'alloc.*')" = 0 ]
check "... and its memset follows the launch" \
	[ "$(calls main again 'memset 0x[0-9a-f]* 0 1 0x200')" = 1 ]
check "another context gets its own buffer" [ "$(calls main other-ctx 'alloc 1 ctx 2 .*')" = 1 ]
check "... and its memset follows the launch" \
	[ "$(calls main other-ctx 'memset 0x[0-9a-f]* 0 1 0x300')" = 1 ]
check "buffers differ between contexts" \
	[ "$(after main first | sed -n 's/^memset \(0x[0-9a-f]*\) .*/\1/p')" != \
	  "$(after main other-ctx | sed -n 's/^memset \(0x[0-9a-f]*\) .*/\1/p')" ]
check "a per-thread stream launch uses the per-thread memset" \
	[ "$(calls main ptsz 'memset_ptsz 0x[0-9a-f]* 0 1 (nil)')" = 1 ]
check "nothing after a failed launch" [ "$(calls main failed '\(memset\|hostfunc\).*')" = 0 ]
check "nothing while capturing" [ "$(calls main capturing '\(memset\|hostfunc\).*')" = 0 ]
check "a launch after the capture is followed by a memset" \
	[ "$(calls main after-capture 'memset 0x[0-9a-f]* 0 1 0x400')" = 1 ]

check "no allocation while another stream's capture is open" \
	[ "$(calls main new-ctx-during-capture 'alloc.*')" = 0 ]
check "... a host function on the stream instead" \
	[ "$(calls main new-ctx-during-capture 'hostfunc 0x600')" = 1 ]
check "after the capture, the context gets its buffer and memset" \
	[ "$(calls main new-ctx-after-capture 'memset 0x[0-9a-f]* 0 1 0x600')" = 1 ]
check "no allocation ever happened during a capture" not_grep 'during capture' "$TEST_TMP/main.log"

FAKE_NO_CTX_ID=1 run_app noid
check "without context ids, a host function on the stream" \
	[ "$(calls noid first 'hostfunc 0x100')" = 1 ]
check "... and no memset" [ "$(calls noid first 'memset.*')" = 0 ]

FAKE_ALLOC_FAIL=1 run_app noalloc
check "without memory for the memset, a host function on the stream" \
	[ "$(calls noalloc first 'hostfunc 0x100')" = 1 ]
check "... and no memset" [ "$(calls noalloc first 'memset.*')" = 0 ]
check "the app finished" grep -qx 'case end' "$TEST_TMP/noalloc.log"

done_testing
