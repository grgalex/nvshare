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
 * A fake GPU whose memory is host memory: allocations are malloc()ed, copies
 * copy at once. Prints each copy and event call, with M for managed, D for
 * other device and H for host memory, so the test can check how nvshare
 * copies. FAKE_CUDA_ALLOC_FAIL makes cuMemAlloc fail, FAKE_CUDA_EVENTS_BUSY
 * makes every event look still pending. fake_copy_pause() makes the next
 * copy to the host take a while.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

typedef unsigned long long CUdeviceptr;

#define MAX_ALLOCS 64

static struct { char *base; size_t size; int managed; } allocs[MAX_ALLOCS];
static int nallocs;

static int add_alloc(CUdeviceptr *p, size_t n, int managed)
{
	if (nallocs == MAX_ALLOCS || (*p = (CUdeviceptr)malloc(n)) == 0)
		return 2; /* CUDA_ERROR_OUT_OF_MEMORY */
	allocs[nallocs].base = (char *)*p;
	allocs[nallocs].size = n;
	allocs[nallocs].managed = managed;
	nallocs++;
	return 0;
}

/* 'M', 'D' or 'H' */
static char kind(const void *p)
{
	for (int i = 0; i < nallocs; i++)
		if ((char *)p >= allocs[i].base && (char *)p < allocs[i].base + allocs[i].size)
			return allocs[i].managed ? 'M' : 'D';
	return 'H';
}

/* For the test app: device memory nvshare didn't turn into managed memory */
CUdeviceptr fake_device_alloc(size_t n)
{
	CUdeviceptr p = 0;

	add_alloc(&p, n, 0);
	return p;
}

int cuMemAllocManaged(CUdeviceptr *p, size_t n, unsigned int flags)
{
	(void)flags;
	return add_alloc(p, n, 1);
}

int cuMemAlloc_v2(CUdeviceptr *p, size_t n)
{
	printf("cuMemAlloc_v2 %zu\n", n);
	if (getenv("FAKE_CUDA_ALLOC_FAIL") != NULL)
		return 2;
	return add_alloc(p, n, 0);
}

int cuMemFree_v2(CUdeviceptr p)
{
	printf("cuMemFree_v2\n");
	for (int i = 0; i < nallocs; i++)
		if (allocs[i].base == (char *)p)
			allocs[i].size = 0;
	free((void *)p);
	return 0;
}

/*
 * Context handles 0x1000, 0x2000, ..., and the id of the context each one is
 * now. Handle 0x1000 is the primary context of device 0.
 */
#define NCTX 8
static unsigned long long ctx_ids[NCTX] = {1, 2, 3, 4, 5, 6, 7, 8}, next_ctx_id = 9;
static int cur_ctx, saved_ctx;
static int primary_refs = 1;

static int ctx_index(void *ctx)
{
	return (int)((long)ctx / 0x1000 - 1);
}

int cuCtxGetCurrent(void **ctx)
{
	*ctx = (void *)(0x1000L * (cur_ctx + 1));
	return 0;
}

int cuCtxGetId(void *ctx, unsigned long long *id)
{
	*id = ctx_ids[ctx_index(ctx)];
	return 0;
}

int cuCtxPushCurrent_v2(void *ctx)
{
	saved_ctx = cur_ctx;
	cur_ctx = ctx_index(ctx);
	return 0;
}

int cuCtxPopCurrent_v2(void **ctx)
{
	if (ctx != NULL)
		cuCtxGetCurrent(ctx);
	cur_ctx = saved_ctx;
	return 0;
}

int cuCtxDestroy_v2(void *ctx)
{
	printf("cuCtxDestroy_v2\n");
	ctx_ids[ctx_index(ctx)] = next_ctx_id++;
	return 0;
}

int cuDevicePrimaryCtxGetState(int dev, unsigned int *flags, int *active)
{
	(void)dev;
	*flags = 0;
	*active = primary_refs > 0;
	return 0;
}

int cuDevicePrimaryCtxRetain(void **ctx, int dev)
{
	(void)dev;
	if (primary_refs++ == 0)
		ctx_ids[0] = next_ctx_id++;
	*ctx = (void *)0x1000;
	return 0;
}

/* The primary context goes away with its last reference */
int cuDevicePrimaryCtxRelease_v2(int dev)
{
	(void)dev;
	printf("cuDevicePrimaryCtxRelease_v2\n");
	primary_refs--;
	return 0;
}

int cuDevicePrimaryCtxReset_v2(int dev)
{
	(void)dev;
	printf("cuDevicePrimaryCtxReset_v2\n");
	ctx_ids[0] = next_ctx_id++;
	return 0;
}

/* For the test app: make context which (0 to 7) current */
void fake_ctx_use(int which)
{
	cur_ctx = which;
}

/* For the test app: like cudaDeviceReset() without nvshare seeing it */
void fake_ctx_reset(void)
{
	ctx_ids[cur_ctx] = next_ctx_id++;
}

static unsigned long long stream_gen;

int cuStreamGetId(void *stream, unsigned long long *id)
{
	*id = (unsigned long long)(long)stream + (stream_gen << 32);
	return 0;
}

/* For the test app: like destroying streams and getting the handles back */
void fake_streams_recreate(void)
{
	stream_gen++;
}

int cuPointerGetAttributes(unsigned int n, int *attrs, void **data, CUdeviceptr p)
{
	char k = kind((void *)p);

	for (unsigned int i = 0; i < n; i++) {
		if (attrs[i] == 8) /* CU_POINTER_ATTRIBUTE_IS_MANAGED */
			*(unsigned int *)data[i] = k == 'M';
		else if (attrs[i] == 2) /* CU_POINTER_ATTRIBUTE_MEMORY_TYPE */
			*(unsigned int *)data[i] = k == 'H' ? 0 : 2;
	}
	return 0;
}

static int pause_copy;

/* For the test app: the next copy to the host takes 300 ms */
void fake_copy_pause(void)
{
	pause_copy = 1;
}

static int copy(const char *op, void *dst, const void *src, size_t n, void *stream)
{
	if (pause_copy && kind(dst) == 'H') {
		pause_copy = 0;
		usleep(300000);
	}
	printf("%s %c<-%c %zu s=%p\n", op, kind(dst), kind(src), n, stream);
	memcpy(dst, src, n);
	return 0;
}

#define COPY_SYNC(name, d, s) \
	int name(d dst, s src, size_t n) \
	{ return copy(#name, (void *)dst, (const void *)src, n, NULL); }
#define COPY_ASYNC(name, d, s) \
	int name(d dst, s src, size_t n, void *stream) \
	{ return copy(#name, (void *)dst, (const void *)src, n, stream); }

COPY_SYNC(cuMemcpyDtoH_v2, void *, CUdeviceptr)
COPY_SYNC(cuMemcpyDtoH_v2_ptds, void *, CUdeviceptr)
COPY_SYNC(cuMemcpy, CUdeviceptr, CUdeviceptr)
COPY_SYNC(cuMemcpy_ptds, CUdeviceptr, CUdeviceptr)
COPY_SYNC(cuMemcpyHtoD_v2, CUdeviceptr, const void *)
COPY_ASYNC(cuMemcpyDtoHAsync_v2, void *, CUdeviceptr)
COPY_ASYNC(cuMemcpyDtoHAsync_v2_ptsz, void *, CUdeviceptr)
COPY_ASYNC(cuMemcpyAsync, CUdeviceptr, CUdeviceptr)
COPY_ASYNC(cuMemcpyAsync_ptsz, CUdeviceptr, CUdeviceptr)
COPY_ASYNC(cuMemcpyDtoDAsync_v2, CUdeviceptr, CUdeviceptr)

static int nevents;

int cuEventCreate(void **event, unsigned int flags)
{
	(void)flags;
	*event = (void *)(long)++nevents;
	return 0;
}

int cuEventRecord(void *event, void *stream)
{
	printf("cuEventRecord e=%p s=%p\n", event, stream);
	return 0;
}

int cuStreamWaitEvent(void *stream, void *event, unsigned int flags)
{
	(void)flags;
	printf("cuStreamWaitEvent s=%p e=%p\n", stream, event);
	return 0;
}

int cuEventQuery(void *event)
{
	(void)event;
	return getenv("FAKE_CUDA_EVENTS_BUSY") != NULL ? 600 : 0; /* CUDA_ERROR_NOT_READY */
}

int cuEventSynchronize(void *event)
{
	printf("cuEventSynchronize e=%p\n", event);
	return 0;
}

int cuEventDestroy_v2(void *event)
{
	printf("cuEventDestroy_v2 e=%p\n", event);
	return 0;
}
