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
# usage: run.sh [WORKLOAD...]
#
# Run pairs of test Pods (tests/kubernetes/manifests/nvshare-WORKLOAD-pod-
# {1,2}.yaml, default: pytorch-small tf-small) on the Kubernetes cluster that
# kubectl is configured for, with nvshare deployed (kubernetes/manifests), and
# check that both finish and share the GPU through nvshare-scheduler. Set
# TIMEOUT (seconds) to bound each pair.

. "$(dirname "$0")/../lib.sh"

NS=nvshare-test
TIMEOUT=${TIMEOUT:-900}
WORKLOADS=${*:-pytorch-small tf-small}
M=$TESTS_DIR/kubernetes/manifests

[ -n "$(command -v kubectl)" ] || skip_all "kubectl not found"
kubectl get nodes >"$TEST_TMP/nodes" || skip_all "no Kubernetes cluster reachable"
scheduler=$(kubectl -n nvshare-system get pods -l name=nvshare-scheduler -o name | head -n 1)
[ -n "$scheduler" ] || skip_all "nvshare is not deployed"
# The device plugin may still be registering
for i in $(seq 30); do
	gpus=$(kubectl get nodes -o jsonpath='{.items[*].status.allocatable.nvshare\.com/gpu}')
	[ -n "$gpus" ] && break
	sleep 2
done
[ -n "$gpus" ] || die "no node has nvshare.com/gpu"

kubectl delete namespace "$NS" --ignore-not-found --wait=true >"$TEST_TMP/ns.log"
kubectl create namespace "$NS" >>"$TEST_TMP/ns.log"

for w in $WORKLOADS; do
	since=$(date -u +%Y-%m-%dT%H:%M:%SZ)
	kubectl -n "$NS" apply -f "$M/nvshare-$w-pod-1.yaml" -f "$M/nvshare-$w-pod-2.yaml" >"$TEST_TMP/$w.apply"
	pods=$(kubectl -n "$NS" get -f "$M/nvshare-$w-pod-1.yaml" -f "$M/nvshare-$w-pod-2.yaml" -o name)
	end=$(( $(date +%s) + TIMEOUT ))
	while [ "$(date +%s)" -lt "$end" ]; do
		phases=$(kubectl -n "$NS" get $pods -o jsonpath='{.items[*].status.phase}')
		case "$phases" in *Pending*|*Running*) sleep 5;; *) break;; esac
	done
	kubectl -n nvshare-system logs "$scheduler" --since-time="$since" >"$TEST_TMP/$w.scheduler"
	for p in $pods; do
		name=${p#pod/}
		kubectl -n "$NS" logs "$p" >"$TEST_TMP/$name.log" || true
		check "$w: $name succeeded ($(kubectl -n "$NS" get "$p" -o jsonpath='{.status.phase}'))" \
			[ "$(kubectl -n "$NS" get "$p" -o jsonpath='{.status.phase}')" = Succeeded ]
		check "... and printed PASS" grep -qx PASS "$TEST_TMP/$name.log"
		id=$(sed -n "s/.*Registered client \([0-9a-f]*\) with Pod name = $name,.*/\1/p" "$TEST_TMP/$w.scheduler" | head -n 1)
		check "... registered with nvshare-scheduler (${id:-no client})" [ -n "$id" ]
		check "... and got the GPU lock" grep -q "Sent LOCK_OK to client ${id:-none}" "$TEST_TMP/$w.scheduler"
		if ! grep -qx PASS "$TEST_TMP/$name.log"; then
			tail -n 20 "$TEST_TMP/$name.log" | sed 's/^/#   /'
		fi
	done
	kubectl -n "$NS" delete $pods --wait=true >"$TEST_TMP/$w.delete"
done

kubectl -n "$NS" apply -f "$M/nvshare-readonly-pod.yaml" >"$TEST_TMP/readonly.apply"
for i in $(seq 60); do
	phase=$(kubectl -n "$NS" get pod nvshare-readonly -o jsonpath='{.status.phase}')
	case "$phase" in Succeeded|Failed) break;; esac
	sleep 2
done
kubectl -n "$NS" logs nvshare-readonly >"$TEST_TMP/readonly.log" || true
sed 's/^/#   /' "$TEST_TMP/readonly.log"
check "Pods can't change the libnvshare.so other Pods use" not_grep writable "$TEST_TMP/readonly.log"
check "... which they do see" grep -q '^read-only /usr/lib/nvshare/libnvshare.so$' "$TEST_TMP/readonly.log"

kubectl delete namespace "$NS" --wait=false >>"$TEST_TMP/ns.log"
done_testing
