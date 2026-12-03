/*
 * Copyright (c) 2026 Georgios Alexopoulos
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 *
 *
 * Test app: THREADS threads allocate and free GPU memory at the same time,
 * ROUNDS times each, then it prints the free memory before and after, which
 * must be the same, as "before=MiB after=MiB".
 *
 * With ROUNDS 0, the threads allocate 64 MiB at a time without freeing until
 * that fails, and it prints how much they got, as "got=MiB".
 */

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <stddef.h>

int cuInit(unsigned int flags);
int cuMemGetInfo_v2(size_t *free_bytes, size_t *total_bytes);
int cuMemAlloc_v2(unsigned long long *p, size_t n);
int cuMemFree_v2(unsigned long long p);

static int rounds;
static int failed;
static unsigned long long got;

static void *fill(void *arg)
{
	unsigned long long p;

	(void)arg;
	while (cuMemAlloc_v2(&p, (size_t)64 << 20) == 0)
		__atomic_add_fetch(&got, 64, __ATOMIC_RELAXED);
	return NULL;
}

static void *churn(void *arg)
{
	unsigned int seed = (unsigned int)(size_t)arg;
	unsigned long long p;
	int i;

	for (i = 0; i < rounds; i++) {
		if (cuMemAlloc_v2(&p, 4096 + rand_r(&seed) % (1 << 20)) != 0 ||
		    cuMemFree_v2(p) != 0)
			__atomic_store_n(&failed, 1, __ATOMIC_RELAXED);
	}
	return NULL;
}

int main(int argc, char *argv[])
{
	int threads = argc > 1 ? atoi(argv[1]) : 8, i;
	size_t before, after, total;
	pthread_t tid[64];

	rounds = argc > 2 ? atoi(argv[2]) : 20000;
	if (threads > 64 || cuInit(0) != 0 || cuMemGetInfo_v2(&before, &total) != 0)
		return 1;
	for (i = 0; i < threads; i++)
		pthread_create(&tid[i], NULL, rounds ? churn : fill, (void *)(size_t)(i + 1));
	for (i = 0; i < threads; i++)
		pthread_join(tid[i], NULL);
	if (rounds == 0) {
		printf("got=%llu\n", got);
		return 0;
	}
	if (cuMemGetInfo_v2(&after, &total) != 0)
		return 1;
	printf("before=%zu after=%zu failed=%d\n", before >> 20, after >> 20, failed);
	return 0;
}
