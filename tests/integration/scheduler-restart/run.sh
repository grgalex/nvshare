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
# Applications keep running when the scheduler isn't there or goes away, and
# return to scheduling when it's back.

. "$(dirname "$0")/../../lib.sh"

HERE=$(cd "$(dirname "$0")" && pwd)
# A holder keeps the lock until it exits
export NVSHARE_EARLY_RELEASE_SECONDS=86400

build_nvshare
build_fake_libcuda
gcc -O2 -Wall -Wextra -o "$TEST_TMP/app" "$HERE/app.c" -L"$TEST_TMP" -lcuda

# start_app NAME ARGS...: start the app in the background, its pid in APP_PID.
start_app() {
	local name=$1
	shift
	LD_LIBRARY_PATH=$TEST_TMP LD_PRELOAD=$NVSHARE_BIN/libnvshare.so \
		timeout 30 "$TEST_TMP/app" "$@" >"$TEST_TMP/$name.log" 2>&1 &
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

kill_scheduler() {
	kill -9 "$SCHEDULER_PID"
	wait "$SCHEDULER_PID" || true
	SCHEDULER_PID=
	rm -f "$NVSHARE_SOCK_DIR/scheduler.sock"
}

# finished PID NAME: the app PID exited successfully.
finished() {
	local rc=0
	wait "$1" || rc=$?
	echo "# $2 exited with status $rc"
	[ "$rc" -eq 0 ]
}

# No scheduler at all
start_app alone loop 2
pid=$APP_PID
check "no scheduler: the app runs" finished "$pid" alone
check "no scheduler: and finishes" grep -qx "done" "$TEST_TMP/alone.log"
check "no scheduler: it says so" grep -q "WARN.*scheduler" "$TEST_TMP/alone.log"

# The scheduler goes away while an app runs
start_scheduler
"$NVSHARE_BIN/nvsharectl" -T 120
start_app survivor loop 4
pid=$APP_PID
wait_lines "$SCHEDULER_LOG" "Received REQ_LOCK" 1 || die "the app didn't ask for the lock"
kill_scheduler
check "scheduler gone: the app runs on" finished "$pid" survivor
check "scheduler gone: and finishes" grep -qx "done" "$TEST_TMP/survivor.log"

# The scheduler comes back: the app returns to it
start_scheduler
"$NVSHARE_BIN/nvsharectl" -T 120
start_app returner loop 8
pid=$APP_PID
wait_lines "$SCHEDULER_LOG" "Received REQ_LOCK" 1 || die "the app didn't ask for the lock"
kill_scheduler
sleep 1
start_scheduler
check "scheduler back: the app registers again" wait_lines "$SCHEDULER_LOG" "Registered client" 1
check "scheduler back: and asks it for the lock" wait_lines "$SCHEDULER_LOG" "Received REQ_LOCK" 1
check "scheduler back: the app finishes" finished "$pid" returner

# An app waiting for the lock when the scheduler goes away
kill_scheduler
start_scheduler
"$NVSHARE_BIN/nvsharectl" -T 120
start_app holder hold 4
holder=$APP_PID
wait_lines "$TEST_TMP/holder.log" "^holding" 1 || die "the holder didn't get the lock"
start_app waiter wait
waiter=$APP_PID
wait_lines "$SCHEDULER_LOG" "Received REQ_LOCK" 2 || die "the waiter didn't ask for the lock"
kill_scheduler
check "waiting when it goes: the waiter goes on" wait_lines "$TEST_TMP/waiter.log" "^got lock" 1
check "waiting when it goes: and exits" finished "$waiter" waiter
check "waiting when it goes: the holder too" finished "$holder" holder

done_testing
