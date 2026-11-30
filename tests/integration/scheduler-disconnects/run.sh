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
# The scheduler survives clients that disappear, also several at once, and
# keeps scheduling the others. With AddressSanitizer, it never touches the
# memory of a client it has removed.

. "$(dirname "$0")/../../lib.sh"

HERE=$(cd "$(dirname "$0")" && pwd)
# The holder keeps the lock until it dies
export NVSHARE_EARLY_RELEASE_SECONDS=86400

build_nvshare
build_fake_libcuda
gcc -O2 -Wall -Wextra -o "$TEST_TMP/app" "$HERE/app.c" -L"$TEST_TMP" -lcuda

# start_app NAME ARGS...: start the app in the background, its pid in APP_PID.
# No timeout(1): the test kills the app itself, and a holder exits by 60 s.
start_app() {
	local name=$1
	shift
	LD_LIBRARY_PATH=$TEST_TMP LD_PRELOAD=$NVSHARE_BIN/libnvshare.so \
		"$TEST_TMP/app" "$@" >"$TEST_TMP/$name.log" 2>&1 &
	APP_PID=$!
}

# wait_lines FILE PATTERN COUNT: wait until FILE has COUNT lines matching.
wait_lines() {
	local i
	for i in $(seq 100); do
		[ "$(grep -c -- "$2" "$1" || true)" -ge "$3" ] && return 0
		sleep 0.1
	done
	return 1
}

# A new client gets the lock: the scheduler still works.
scheduler_works() {
	local rc=0
	LD_LIBRARY_PATH=$TEST_TMP LD_PRELOAD=$NVSHARE_BIN/libnvshare.so \
		timeout 10 "$TEST_TMP/app" wait >"$TEST_TMP/after.log" 2>&1 || rc=$?
	[ "$rc" -eq 0 ] && grep -qx "got lock" "$TEST_TMP/after.log"
}

# The lock holder and the client waiting for it die while the scheduler
# can't react, so it sees both go in one batch of events: it hands the lock
# to the second after removing the first.
both_die() {
	local holder waiter
	start_app holder hold 60
	holder=$APP_PID
	wait_lines "$TEST_TMP/holder.log" "^holding" 1 || die "the holder didn't get the lock"
	start_app waiter wait
	waiter=$APP_PID
	wait_lines "$SCHEDULER_LOG" "Received REQ_LOCK" 2 || die "the waiter didn't ask for the lock"
	kill -STOP "$SCHEDULER_PID"
	kill -9 "$holder"
	sleep 0.2
	kill -9 "$waiter"
	sleep 0.3
	kill -CONT "$SCHEDULER_PID"
	wait "$holder" "$waiter" || true
	wait_lines "$SCHEDULER_LOG" "Removing client" 2 || true
}

# One client goes while another is registered.
one_dies() {
	local first
	start_app first hold 60
	first=$APP_PID
	wait_lines "$TEST_TMP/first.log" "^holding" 1 || die "the first client didn't get the lock"
	start_app second hold 5
	wait_lines "$SCHEDULER_LOG" "Received REGISTER" 2 || die "the second client didn't register"
	kill -9 "$first"
	wait "$first" || true
	wait_lines "$SCHEDULER_LOG" "Removing client" 1 || true
}

# (Re)start the scheduler from the binaries in $1.
restart_scheduler() {
	if [ -n "$SCHEDULER_PID" ] && kill -0 "$SCHEDULER_PID"; then
		kill "$SCHEDULER_PID"
		wait "$SCHEDULER_PID" || true
	fi
	rm -f "$NVSHARE_SOCK_DIR/scheduler.sock"
	NVSHARE_BIN=$1 start_scheduler
	"$NVSHARE_BIN/nvsharectl" -T 120
}

# no_asan_report: the scheduler log has no AddressSanitizer error.
no_asan_report() {
	not_grep "ERROR: AddressSanitizer" "$SCHEDULER_LOG"
}

start_scheduler
"$NVSHARE_BIN/nvsharectl" -T 120
both_die
check "both die at once: the scheduler survives" kill -0 "$SCHEDULER_PID"
check "both die at once: it keeps scheduling" scheduler_works

# The scheduler built with AddressSanitizer, if the compiler can
ASAN=$TEST_TMP/asan
mkdir "$ASAN"
cp "$NVSHARE_BIN/libnvshare.so" "$NVSHARE_BIN/nvsharectl" "$ASAN/"
if ! gcc -g -O1 -fsanitize=address -fno-omit-frame-pointer -std=gnu99 \
     -o "$ASAN/nvshare-scheduler" "$NVSHARE_ROOT/src/scheduler.c" \
     "$NVSHARE_ROOT/src/comm.c" "$NVSHARE_ROOT/src/common.c" -lpthread \
     >"$TEST_TMP/asan-build.log" 2>&1; then
	cat "$TEST_TMP/asan-build.log"
	echo "# No AddressSanitizer: skipping its checks"
	done_testing
	exit 0
fi
export ASAN_OPTIONS=detect_leaks=0

restart_scheduler "$ASAN"
one_dies
check "asan, one dies: no use of freed memory" no_asan_report
check "asan, one dies: it keeps scheduling" scheduler_works

restart_scheduler "$ASAN"
both_die
check "asan, both die at once: no use of freed memory" no_asan_report
check "asan, both die at once: it keeps scheduling" scheduler_works

done_testing
