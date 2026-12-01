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
# Every log line, of the scheduler, nvsharectl and applications, starts with
# [NVSHARE][<UTC time, to the millisecond>][LEVEL]: (#1).

. "$(dirname "$0")/../../lib.sh"

HERE=$(cd "$(dirname "$0")" && pwd)

build_nvshare
build_fake_libcuda
gcc -O2 -Wall -Wextra -o "$TEST_TMP/app" "$HERE/app.c" -L"$TEST_TMP" -lcuda
start_scheduler

LINE='^\[NVSHARE\]\[[0-9]{4}-[0-9]{2}-[0-9]{2}T[0-9]{2}:[0-9]{2}:[0-9]{2}\.[0-9]{3}Z\]\[(INFO|WARN|DEBUG|FATAL)\]: '

# only_stamped LOG: LOG has log lines, and all of them are in the format
only_stamped() {
	grep -q NVSHARE "$1" && ! grep NVSHARE "$1" | grep -qvE "$LINE"
}

# recent LOG: the first line's time is within a minute of now
recent() {
	local t

	t=$(grep -m1 -oE '[0-9]{4}-[0-9]{2}-[0-9]{2}T[0-9:]{8}' "$1") || return 1
	t=$(date -u -d "$t" +%s) || return 1
	[ $(( $(date -u +%s) - t )) -lt 60 ] && [ $(( t - $(date -u +%s) )) -lt 60 ]
}

"$NVSHARE_BIN/nvsharectl" -T 2 >"$TEST_TMP/ctl.log" 2>&1
NVSHARE_DEBUG=1 LD_LIBRARY_PATH=$TEST_TMP LD_PRELOAD=$NVSHARE_BIN/libnvshare.so \
	timeout 30 "$TEST_TMP/app" >"$TEST_TMP/app.log" 2>&1
NVSHARE_SOCK_DIR=/tmp/$(printf 'x%.0s' $(seq 200)) LD_LIBRARY_PATH=$TEST_TMP \
	LD_PRELOAD=$NVSHARE_BIN/libnvshare.so timeout 30 "$TEST_TMP/app" \
	>"$TEST_TMP/fatal.log" 2>&1 || true

check "the scheduler's lines are timestamped" only_stamped "$SCHEDULER_LOG"
check "... with the current UTC time" recent "$SCHEDULER_LOG"
check "nvsharectl's lines are timestamped" only_stamped "$TEST_TMP/ctl.log"
check "an application's lines are timestamped, debug included" only_stamped "$TEST_TMP/app.log"
check "... with the current UTC time" recent "$TEST_TMP/app.log"
check "the app ran" grep -qx PASS "$TEST_TMP/app.log"
check "fatal errors are timestamped" only_stamped "$TEST_TMP/fatal.log"
check "... and say what failed" grep -q 'FATAL.*nvshare_get_scheduler_path' "$TEST_TMP/fatal.log"

done_testing
