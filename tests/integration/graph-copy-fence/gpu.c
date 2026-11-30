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
 * Fake driver for graph-copy-fence: logs graph launches, 1-byte memsets,
 * allocations and host functions, with their stream, and allocations made
 * while a capture is open, which would break it. Contexts are numbered by the
 * app; FAKE_NO_CTX_ID makes cuCtxGetId fail, FAKE_ALLOC_FAIL makes cuMemAlloc
 * fail.
 */

#include <stdio.h>
#include <stdlib.h>

static unsigned long ctx = 1;
static void *capturing;

int cuStreamBeginCapture_v2(void *stream, int mode)
{
	(void)mode;
	capturing = stream;
	return 0;
}

int cuStreamEndCapture(void *stream, void **graph)
{
	(void)stream;
	capturing = NULL;
	*graph = (void *)0x1;
	return 0;
}

int cuStreamIsCapturing(void *stream, int *status)
{
	*status = capturing != NULL && stream == capturing;
	return 0;
}

void fake_set_ctx(unsigned long c) { ctx = c; }

int cuCtxGetCurrent(void **pctx)
{
	*pctx = (void *)ctx;
	return 0;
}

int cuCtxGetId(void *c, unsigned long long *id)
{
	if (getenv("FAKE_NO_CTX_ID") != NULL)
		return 801; /* CUDA_ERROR_NOT_SUPPORTED */
	*id = 1000 + (unsigned long)c;
	return 0;
}

int cuMemAlloc_v2(unsigned long long *p, size_t n)
{
	static unsigned long long next = 0x10000;

	if (getenv("FAKE_ALLOC_FAIL") != NULL)
		return 2; /* CUDA_ERROR_OUT_OF_MEMORY */
	*p = next;
	next += 0x1000;
	printf("alloc %zu ctx %lu -> 0x%llx%s\n", n, ctx, *p,
	       capturing != NULL ? " during capture" : "");
	return 0;
}

static int graph(const char *name, void *exec, void *stream)
{
	printf("%s %p\n", name, stream);
	return exec == (void *)0xbad ? 1 : 0; /* CUDA_ERROR_INVALID_VALUE */
}

int cuGraphLaunch(void *exec, void *stream) { return graph("graph", exec, stream); }
int cuGraphLaunch_ptsz(void *exec, void *stream) { return graph("graph_ptsz", exec, stream); }

static int memset8(const char *name, unsigned long long p, unsigned char v, size_t n, void *stream)
{
	printf("%s 0x%llx %u %zu %p\n", name, p, v, n, stream);
	return 0;
}

int cuMemsetD8Async(unsigned long long p, unsigned char v, size_t n, void *s) { return memset8("memset", p, v, n, s); }
int cuMemsetD8Async_ptsz(unsigned long long p, unsigned char v, size_t n, void *s) { return memset8("memset_ptsz", p, v, n, s); }

int cuLaunchHostFunc(void *stream, void (*fn)(void *), void *data)
{
	printf("hostfunc %p\n", stream);
	fn(data);
	return 0;
}
