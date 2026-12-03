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
 * Fake driver for alloc-race: an 8 GiB GPU, all of it free, whose managed
 * allocations get increasing fake addresses, safely from any thread. With
 * FAKE_ALLOC_DELAY_US, each takes that long, like large ones on a real GPU.
 */

#include <stddef.h>
#include <stdlib.h>
#include <unistd.h>

int cuMemGetInfo_v2(size_t *free_bytes, size_t *total_bytes)
{
	*free_bytes = (size_t)8 << 30;
	*total_bytes = (size_t)8 << 30;
	return 0;
}

int cuMemAllocManaged(unsigned long long *p, size_t n, unsigned int flags)
{
	static unsigned long long next = 0x100000000ULL;

	const char *delay = getenv("FAKE_ALLOC_DELAY_US");

	(void)flags;
	if (delay != NULL)
		usleep(atoi(delay));
	*p = __atomic_fetch_add(&next, n + 4096, __ATOMIC_RELAXED);
	return 0;
}

int cuMemFree_v2(unsigned long long p)
{
	(void)p;
	return 0;
}
