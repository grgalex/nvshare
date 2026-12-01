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
# Initialization never hangs the app: not when the scheduler accepts the
# connection but doesn't answer, not when its full queue of connections makes
# connecting block, and not when nvshare's client thread hits a
# fatal error while the app holds a lock its exit handlers need.

. "$(dirname "$0")/../../lib.sh"

HERE=$(cd "$(dirname "$0")" && pwd)

build_nvshare
build_fake_libcuda
gcc -O2 -Wall -Wextra -o "$TEST_TMP/app" "$HERE/app.c" -L"$TEST_TMP" -lcuda -lpthread
gcc -O2 -Wall -Wextra -o "$TEST_TMP/fill" "$HERE/fill.c"
start_scheduler

# run_app NAME [ARG]: run the app under nvshare, recording its exit status
run_app() {
	local rc=0

	LD_LIBRARY_PATH=$TEST_TMP LD_PRELOAD=$NVSHARE_BIN/libnvshare.so \
		timeout 30 "$TEST_TMP/app" "${@:2}" >"$TEST_TMP/$1.log" 2>&1 || rc=$?
	echo "$rc" >"$TEST_TMP/$1.rc"
}

kill -STOP "$SCHEDULER_PID"
run_app frozen
check "a frozen scheduler doesn't hang initialization (status $(cat "$TEST_TMP/frozen.rc"))" \
	[ "$(cat "$TEST_TMP/frozen.rc")" = 0 ]
check "... the app ran" grep -qx done "$TEST_TMP/frozen.log"
check "... and warned" grep -q 'WARN.*running without it' "$TEST_TMP/frozen.log"

"$TEST_TMP/fill" "$NVSHARE_SOCK_DIR/scheduler.sock" >"$TEST_TMP/fill.log" 2>&1 &
fill=$!
for i in $(seq 50); do
	grep -q full "$TEST_TMP/fill.log" && break
	sleep 0.1
done
run_app queue-full
check "a full connection queue doesn't hang initialization (status $(cat "$TEST_TMP/queue-full.rc"))" \
	[ "$(cat "$TEST_TMP/queue-full.rc")" = 0 ]
check "... the app ran" grep -qx done "$TEST_TMP/queue-full.log"
kill "$fill"
wait "$fill" || true
kill -CONT "$SCHEDULER_PID"

run_app thawed
check "once the scheduler answers, an app registers with it" \
	grep -q 'Client ID' "$TEST_TMP/thawed.log"
check "... and runs" grep -qx done "$TEST_TMP/thawed.log"

# A socket path too long is fatal in nvshare's client thread
NVSHARE_SOCK_DIR=/tmp/$(printf 'x%.0s' $(seq 200)) run_app fatal locked-exit
check "a fatal error in nvshare's thread exits the app (status $(cat "$TEST_TMP/fatal.rc"))" \
	[ "$(cat "$TEST_TMP/fatal.rc")" = 1 ]
check "... with the error" grep -q FATAL "$TEST_TMP/fatal.log"

done_testing
