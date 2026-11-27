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
 * usage: app all|basic|streams
 *
 * Copies from managed (cuMemAlloc under nvshare) and other memory to the host,
 * printing "CASE name" before each case and whether the data arrived intact.
 */

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

typedef unsigned long long CUdeviceptr;

int cuInit(unsigned int flags);
int cuMemAlloc_v2(CUdeviceptr *p, size_t n);
int cuMemcpyDtoH_v2(void *dst, CUdeviceptr src, size_t n);
int cuMemcpyDtoH_v2_ptds(void *dst, CUdeviceptr src, size_t n);
int cuMemcpyDtoHAsync_v2(void *dst, CUdeviceptr src, size_t n, void *stream);
int cuMemcpyDtoHAsync_v2_ptsz(void *dst, CUdeviceptr src, size_t n, void *stream);
int cuMemcpy(CUdeviceptr dst, CUdeviceptr src, size_t n);
int cuMemcpyAsync(CUdeviceptr dst, CUdeviceptr src, size_t n, void *stream);
int cuStreamBeginCapture_v2(void *stream, int mode);
int cuStreamEndCapture(void *stream, void **graph);
CUdeviceptr fake_device_alloc(size_t n);
void fake_ctx_reset(void);
void fake_ctx_use(int which);
void fake_streams_recreate(void);
int cuCtxDestroy_v2(void *ctx);
int cuDevicePrimaryCtxReset_v2(int dev);
int cuDevicePrimaryCtxRetain(void **ctx, int dev);
int cuDevicePrimaryCtxRelease_v2(int dev);
void fake_copy_pause(void);

#define MIB (1024 * 1024)
#define SIZE (48 * MIB)

static char *managed, *device, *host;

static void fill(char *p, size_t n, int seed)
{
	for (size_t i = 0; i < n; i++)
		p[i] = (char)(i * 7 + seed);
}

static void check(const char *dst, const char *src, size_t n)
{
	printf("data %s\n", memcmp(dst, src, n) == 0 ? "ok" : "BAD");
	memset(host, 0, SIZE);
}

static void *copy_fn(void *arg)
{
	(void)arg;
	cuMemcpyDtoH_v2(host, (CUdeviceptr)managed, MIB);
	check(host, managed, MIB);
	return NULL;
}

static void *thread_fn(void *arg)
{
	long id = (long)arg;
	char *dst = host + id * 4 * MIB;
	int bad = 0;

	for (int i = 0; i < 50; i++) {
		cuMemcpyDtoHAsync_v2(dst, (CUdeviceptr)(managed + id * 4 * MIB), MIB,
				     (void *)(0x100 + id));
		bad |= memcmp(dst, managed + id * 4 * MIB, MIB) != 0;
	}
	printf("thread %ld data %s\n", id, bad ? "BAD" : "ok");
	return NULL;
}

int main(int argc, char *argv[])
{
	CUdeviceptr m;
	void *s = (void *)0x100, *capture = (void *)0x200, *graph;
	pthread_t t[2];

	if (argc != 2 || cuInit(0) != 0 || cuMemAlloc_v2(&m, SIZE) != 0)
		return 1;
	managed = (char *)m;
	device = (char *)fake_device_alloc(SIZE);
	host = calloc(1, SIZE);
	fill(managed, SIZE, 1);
	fill(device, SIZE, 2);

	printf("CASE sync\n");
	cuMemcpyDtoH_v2(host, m, MIB);
	check(host, managed, MIB);
	if (strcmp(argv[1], "basic") == 0)
		return 0;
	if (strcmp(argv[1], "streams") == 0) {
		/* A new stream with the handle of one whose copy is still pending */
		printf("CASE reuse1\n");
		cuMemcpyDtoHAsync_v2(host, m, MIB, (void *)0x500);
		check(host, managed, MIB);
		fake_streams_recreate();
		printf("CASE reuse2\n");
		cuMemcpyDtoHAsync_v2(host, m, MIB, (void *)0x500);
		check(host, managed, MIB);
		/* More streams than buffers, with every earlier copy still pending */
		for (long i = 0; i < 6; i++) {
			printf("CASE stream%ld\n", i);
			cuMemcpyDtoHAsync_v2(host, m, MIB, (void *)(0x300 + i));
			check(host, managed, MIB);
		}
		printf("CASE end\n");
		return 0;
	}

	printf("CASE async\n");
	cuMemcpyDtoHAsync_v2(host, m, MIB, s);
	cuMemcpyDtoHAsync_v2(host + MIB, m + MIB, MIB, s);
	check(host, managed, 2 * MIB);

	printf("CASE small\n");
	cuMemcpyDtoH_v2(host, m, 4096);
	check(host, managed, 4096);

	printf("CASE device\n");
	cuMemcpyDtoH_v2(host, (CUdeviceptr)device, MIB);
	check(host, device, MIB);

	printf("CASE large\n");
	cuMemcpyDtoH_v2(host, m, 40 * MIB);
	check(host, managed, 40 * MIB);

	printf("CASE offset\n");
	cuMemcpyDtoH_v2(host + 3, m + 12345, MIB + 7);
	check(host + 3, managed + 12345, MIB + 7);

	printf("CASE ptds\n");
	cuMemcpyDtoH_v2_ptds(host, m, MIB);
	check(host, managed, MIB);

	printf("CASE ptsz\n");
	cuMemcpyDtoHAsync_v2_ptsz(host, m, MIB, NULL);
	check(host, managed, MIB);

	printf("CASE memcpy-host\n");
	cuMemcpy((CUdeviceptr)host, m, MIB);
	check(host, managed, MIB);

	printf("CASE memcpy-device\n");
	cuMemcpy((CUdeviceptr)device, m, MIB);
	check(device, managed, MIB);

	printf("CASE memcpyasync-host\n");
	cuMemcpyAsync((CUdeviceptr)host, m, MIB, s);
	check(host, managed, MIB);

	printf("CASE capture\n");
	cuStreamBeginCapture_v2(capture, 0);
	cuMemcpyDtoHAsync_v2(host, m, MIB, capture);
	cuStreamEndCapture(capture, &graph);
	check(host, managed, MIB);

	printf("CASE contexts\n");
	for (int i = 0; i < 10; i++) {
		fake_ctx_use(i % 2);
		cuMemcpyDtoH_v2(host, m, MIB);
		check(host, managed, MIB);
	}
	fake_ctx_use(0);

	/* Each context with a new handle, more than nvshare has pools */
	printf("CASE churn\n");
	for (int i = 2; i < 8; i++) {
		fake_ctx_use(i);
		cuMemcpyDtoH_v2(host, m, MIB);
		check(host, managed, MIB);
		cuCtxDestroy_v2((void *)(0x1000L * (i + 1)));
	}
	fake_ctx_use(0);

	/* Another user of the primary context lets go of it mid-copy */
	printf("CASE release-during-copy\n");
	{
		void *ctx;

		cuDevicePrimaryCtxRetain(&ctx, 0);
		fake_copy_pause();
		pthread_create(&t[0], NULL, copy_fn, NULL);
		usleep(100000);
		cuDevicePrimaryCtxRelease_v2(0);
		pthread_join(t[0], NULL);
	}
	cuMemcpyDtoH_v2(host, m, MIB);
	check(host, managed, MIB);

	/* The last reference goes, ending the context; then a new one */
	printf("CASE final-release\n");
	{
		void *ctx;

		cuDevicePrimaryCtxRelease_v2(0);
		cuDevicePrimaryCtxRetain(&ctx, 0);
	}
	cuMemcpyDtoH_v2(host, m, MIB);
	check(host, managed, MIB);

	printf("CASE primary-reset\n");
	cuDevicePrimaryCtxReset_v2(0);
	cuMemcpyDtoH_v2(host, m, MIB);
	check(host, managed, MIB);

	printf("CASE reset\n");
	fake_ctx_reset();
	cuMemcpyDtoH_v2(host, m, MIB);
	check(host, managed, MIB);

	printf("CASE threads\n");
	for (long i = 0; i < 2; i++)
		pthread_create(&t[i], NULL, thread_fn, (void *)i);
	for (int i = 0; i < 2; i++)
		pthread_join(t[i], NULL);
	printf("CASE end\n");
	return 0;
}
