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
# The Kubernetes device plugin's unit tests (kubernetes/device-plugin).

. "$(dirname "$0")/../../lib.sh"

[ -n "$(command -v go)" ] || skip_all "go not found"

cd "$NVSHARE_ROOT/kubernetes/device-plugin"
if go test ./... >"$TEST_TMP/go-test.log" 2>&1; then rc=0; else rc=$?; fi
sed 's/^/#   /' "$TEST_TMP/go-test.log"
check "go test passes (status $rc)" [ "$rc" = 0 ]

done_testing
