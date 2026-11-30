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
 * A CUDA graph with one memcpy node, from GPU memory to pinned host memory,
 * launched and synced 20 times. Prints how many launches had copied only part
 * of the data when the sync returned. With "managed", the source is managed
 * memory, which hits an NVIDIA driver bug; nvshare makes any GPU memory
 * managed.
 */

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cstdint>
#include <ctime>
#include <cuda_runtime.h>

#define CK(x) do { cudaError_t e = (x); if (e != cudaSuccess) { \
	printf("CUDA error %s at %s:%d\n", cudaGetErrorString(e), __FILE__, __LINE__); exit(2); } } while (0)

static const size_t N = 1 << 20;
static const int LAUNCHES = 20;
static const uint8_t POISON = 0xEE;

__host__ __device__ static uint8_t pat(size_t i)
{
	return (uint8_t)(i % 251) | 1;	// never 0xEE
}

__global__ void fill(uint8_t *p, size_t n)
{
	for (size_t i = blockIdx.x * (size_t)blockDim.x + threadIdx.x; i < n; i += (size_t)gridDim.x * blockDim.x)
		p[i] = pat(i);
}

static size_t count_wrong(const volatile uint8_t *dst)
{
	size_t wrong = 0;
	for (size_t i = 0; i < N; i++)
		wrong += dst[i] != pat(i);
	return wrong;
}

static double now_us(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec * 1e6 + t.tv_nsec / 1e3;
}

int main(int argc, char **argv)
{
	bool managed = argc > 1 && !strcmp(argv[1], "managed");
	uint8_t *src, *dst;
	cudaStream_t s;
	cudaGraph_t g;
	cudaGraphNode_t node;
	cudaGraphExec_t ge;

	if (managed)
		CK(cudaMallocManaged(&src, N));
	else
		CK(cudaMalloc(&src, N));
	CK(cudaMallocHost(&dst, N));
	CK(cudaStreamCreateWithFlags(&s, cudaStreamNonBlocking));

	fill<<<108, 256, 0, s>>>(src, N);
	CK(cudaGetLastError());
	CK(cudaStreamSynchronize(s));

	CK(cudaGraphCreate(&g, 0));
	CK(cudaGraphAddMemcpyNode1D(&node, g, NULL, 0, dst, src, N, cudaMemcpyDeviceToHost));
#if CUDART_VERSION < 12000
	CK(cudaGraphInstantiate(&ge, g, NULL, NULL, 0));
#else
	CK(cudaGraphInstantiate(&ge, g, 0));
#endif

	int bad = 0;
	for (int l = 0; l < LAUNCHES; l++) {
		memset(dst, POISON, N);
		CK(cudaGraphLaunch(ge, s));
		CK(cudaStreamSynchronize(s));
		double t0 = now_us();
		size_t wrong = count_wrong(dst);
		if (!wrong)
			continue;
		bad++;
		size_t left = wrong;
		while (left && now_us() - t0 < 1e6)
			left = count_wrong(dst);
		printf("launch %2d: %zu of %zu bytes not yet written after cudaStreamSynchronize; ",
		       l, wrong, N);
		if (left)
			printf("%zu still wrong after 1 s\n", left);
		else
			printf("all written %.0f us later\n", now_us() - t0);
	}
	printf("incomplete %d of %d\n", bad, LAUNCHES);

	CK(cudaGraphExecDestroy(ge));
	CK(cudaGraphDestroy(g));
	CK(cudaStreamDestroy(s));
	CK(cudaFreeHost(dst));
	CK(cudaFree(src));
	return bad != 0;
}
