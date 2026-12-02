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
 * Test app: allocates and frees GPU memory, printing "STEP free=MiB" after
 * each step, and "STEP status=N" for allocations.
 */

#include <stdio.h>
#include <stddef.h>

int cuInit(unsigned int flags);
int cuMemGetInfo_v2(size_t *free_bytes, size_t *total_bytes);
int cuMemAlloc_v2(unsigned long long *p, size_t n);
int cuMemFree_v2(unsigned long long p);

static void report(const char *step)
{
	size_t free_bytes, total_bytes;

	if (cuMemGetInfo_v2(&free_bytes, &total_bytes) == 0)
		printf("%s free=%zu\n", step, free_bytes >> 20);
}

static unsigned long long alloc(const char *step, size_t gib)
{
	unsigned long long p = 0;

	printf("%s status=%d\n", step, cuMemAlloc_v2(&p, gib << 30));
	report(step);
	return p;
}

int main(void)
{
	unsigned long long a;

	setvbuf(stdout, NULL, _IOLBF, 0);
	if (cuInit(0) != 0)
		return 1;
	report("start");
	a = alloc("alloc-1g", 1);
	alloc("alloc-2g", 2);
	cuMemFree_v2(a);
	report("free-1g");
	alloc("alloc-5g", 5);
	return 0;
}
