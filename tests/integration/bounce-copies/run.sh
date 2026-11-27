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
# Copies from managed memory to the host go through a device buffer, which
# makes them use the copy engine. They must keep their data, stream order and
# sync semantics, and other copies must be left alone.

. "$(dirname "$0")/../../lib.sh"

HERE=$(cd "$(dirname "$0")" && pwd)
MIB=1048576

build_nvshare
build_fake_libcuda "$HERE/mem.c"
gcc -O2 -Wall -Wextra -o "$TEST_TMP/app" "$HERE/app.c" -L"$TEST_TMP" -lcuda -lpthread
start_scheduler

# run NAME [ENV...]: run the app with ENV, its output in $TEST_TMP/NAME.log.
run() {
	local name=$1 rc=0
	shift
	env "$@" LD_LIBRARY_PATH=$TEST_TMP LD_PRELOAD=$NVSHARE_BIN/libnvshare.so \
		timeout 60 "$TEST_TMP/app" "${MODE:-all}" >"$TEST_TMP/$name.log" 2>&1 || rc=$?
	check "$name: runs (status $rc)" [ "$rc" -eq 0 ]
}

# case_log CASE: the lines the app printed for CASE.
case_log() {
	sed -n "/^CASE $1\$/,/^CASE /p" "$TEST_TMP/all.log"
}

# has CASE PATTERN [COUNT]: CASE printed a line matching PATTERN, COUNT times.
has() {
	[ "$(case_log "$1" | grep -c -- "$2")" -eq "${3:-1}" ]
}

run all
check "all data arrives intact" not_grep "BAD" "$TEST_TMP/all.log"
check "sync: bounced through a device buffer" \
	has sync "^cuMemcpyDtoDAsync_v2 D<-M $MIB s=(nil)"
check "sync: copied out of it synchronously" has sync "^cuMemcpyDtoH_v2 H<-D $MIB"
check "async: both bounced on their stream" \
	has async "^cuMemcpyDtoDAsync_v2 D<-M $MIB s=0x100" 2
check "async: copied out asynchronously" \
	has async "^cuMemcpyDtoHAsync_v2 H<-D $MIB s=0x100" 2
check "no copy waits for another stream" not_grep "cuStreamWaitEvent" "$TEST_TMP/all.log"
check "small: copied directly" has small "^cuMemcpyDtoH_v2 H<-M 4096"
check "device: copied directly" has device "^cuMemcpyDtoH_v2 H<-D $MIB"
check "device: not bounced" has device "cuMemcpyDtoDAsync" 0
check "large: bounced in chunks" has large "^cuMemcpyDtoDAsync_v2 D<-M" 3
check "large: chunks of 16 MiB" has large "^cuMemcpyDtoDAsync_v2 D<-M $((16 * MIB))" 2
check "large: copied out in chunks" has large "^cuMemcpyDtoH_v2 H<-D" 3
check "offset: bounced" has offset "^cuMemcpyDtoDAsync_v2 D<-M $((MIB + 7))"
check "ptds: bounced on the per-thread stream" has ptds "^cuMemcpyDtoDAsync_v2 D<-M $MIB s=0x2"
check "ptds: copied out with the per-thread variant" has ptds "^cuMemcpyDtoH_v2_ptds H<-D $MIB"
check "ptsz: bounced on the per-thread stream" has ptsz "^cuMemcpyDtoDAsync_v2 D<-M $MIB s=0x2"
check "ptsz: copied out with the per-thread variant" has ptsz "^cuMemcpyDtoHAsync_v2_ptsz H<-D $MIB"
check "memcpy-host: bounced" has memcpy-host "^cuMemcpyDtoDAsync_v2 D<-M $MIB s=(nil)"
check "memcpy-host: copied out" has memcpy-host "^cuMemcpy H<-D $MIB"
check "memcpy-device: copied directly" has memcpy-device "^cuMemcpy D<-M $MIB"
check "memcpyasync-host: bounced" has memcpyasync-host "^cuMemcpyDtoDAsync_v2 D<-M $MIB s=0x100"
check "memcpyasync-host: copied out" has memcpyasync-host "^cuMemcpyAsync H<-D $MIB s=0x100"
check "capture: copied directly" has capture "^cuMemcpyDtoHAsync_v2 H<-M $MIB s=0x200"
check "contexts: one more buffer, for the second" has contexts "^cuMemAlloc_v2 " 1
check "contexts: none freed" has contexts "^cuMemFree_v2" 0
check "contexts: all bounced" has contexts "^cuMemcpyDtoDAsync_v2 D<-M" 10
check "churn: every context bounced" has churn "^cuMemcpyDtoDAsync_v2 D<-M $MIB" 6
check "churn: none copied directly" has churn " H<-M " 0
check "churn: buffers freed before each destroy" \
	[ "$(case_log churn | grep -E "^cuMemFree_v2|^cuCtxDestroy_v2" | uniq -c | awk '{print $1}' | sort -u | tr '\n' ' ')" = "1 " ]
check "release-during-copy: data intact" [ "$(case_log release-during-copy | grep -c "^data ok")" -eq 2 ]
check "release-during-copy: nothing freed" has release-during-copy "^cuMemFree_v2" 0
check "release-during-copy: buffer kept" has release-during-copy "^cuMemAlloc_v2 " 0
check "release-during-copy: both bounced" has release-during-copy "^cuMemcpyDtoDAsync_v2 D<-M $MIB" 2
check "final-release: nothing freed" has final-release "^cuMemFree_v2" 0
check "final-release: bounced through a new buffer" has final-release "^cuMemAlloc_v2 "
check "final-release: data intact" has final-release "^data ok"
check "primary-reset: buffers freed first" \
	[ "$(case_log primary-reset | grep -m1 -E "^cuMemFree_v2|^cuDevicePrimaryCtxReset_v2")" = "cuMemFree_v2" ]
check "primary-reset: bounced through a new buffer" has primary-reset "^cuMemAlloc_v2 "
check "reset: bounced through a new buffer" has reset "^cuMemAlloc_v2 "
check "reset: the old one isn't freed" has reset "^cuMemFree_v2" 0
check "reset: bounced" has reset "^cuMemcpyDtoDAsync_v2 D<-M $MIB"
largest=$(awk '/^cuMemAlloc_v2 /{if ($2 > m) m = $2} END{print m + 0}' "$TEST_TMP/all.log")
check "buffers: none larger than 16 MiB ($largest)" [ "$largest" -le $((16 * MIB)) ]
check "threads: data intact" has threads "^thread [01] data ok" 2
check "threads: all bounced" has threads " H<-M " 0

# Every earlier copy still pending: a new stream with an old handle gets its
# own buffer; once all four are busy (the first case holds one), copy directly
# rather than wait.
MODE=streams run streams FAKE_CUDA_EVENTS_BUSY=1
check "streams: a reused handle gets another buffer" \
	[ "$(sed -n '/^CASE reuse2$/,/^CASE /p' "$TEST_TMP/streams.log" | grep -c "^cuMemAlloc_v2 ")" -eq 1 ]
check "streams: four bounced" [ "$(grep -c "^cuMemcpyDtoDAsync_v2 D<-M" "$TEST_TMP/streams.log")" -eq 4 ]
check "streams: then copied directly" [ "$(grep -c "^cuMemcpyDtoHAsync_v2 H<-M" "$TEST_TMP/streams.log")" -eq 5 ]
check "streams: data intact" not_grep "BAD" "$TEST_TMP/streams.log"
check "streams: at most four buffers" [ "$(grep -c "^cuMemAlloc_v2 " "$TEST_TMP/streams.log")" -le 4 ]

MODE=basic run disabled NVSHARE_DISABLE_BOUNCE_COPIES=1
check "disabled: copied directly" grep -q "^cuMemcpyDtoH_v2 H<-M $MIB" "$TEST_TMP/disabled.log"
check "disabled: data intact" grep -q "^data ok" "$TEST_TMP/disabled.log"

MODE=basic run allocfail FAKE_CUDA_ALLOC_FAIL=1
check "no buffer: copied directly" grep -q "^cuMemcpyDtoH_v2 H<-M $MIB" "$TEST_TMP/allocfail.log"
check "no buffer: data intact" grep -q "^data ok" "$TEST_TMP/allocfail.log"

done_testing
