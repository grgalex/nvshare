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
 * Fake libcuda for tests that need no GPU: every symbol libnvshare resolves,
 * as weak no-ops. A test overrides a symbol by defining it in its own file.
 * With FAKE_CUDA_OLD_DRIVER defined, it lacks the functions of newer drivers.
 */

#define _GNU_SOURCE
#include <dlfcn.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define WEAK __attribute__((weak))

/* The last launch or copy variant called, for tests to check which one. */
static const char *last_call = "none";

WEAK const char *fake_last_call(void) { return last_call; }

#define COUNTED(name) WEAK int name(void) { last_call = #name; return 0; }

WEAK int cuInit(unsigned int flags) { (void)flags; return 0; }

WEAK int cuGetErrorString(int error, const char **str)
{
	(void)error;
	*str = "fake-libcuda error";
	return 0;
}

WEAK int cuGetErrorName(int error, const char **str)
{
	(void)error;
	*str = "FAKE_LIBCUDA_ERROR";
	return 0;
}

WEAK int cuMemGetInfo_v2(size_t *free_bytes, size_t *total_bytes)
{
	*free_bytes = (size_t)8 << 30;
	*total_bytes = (size_t)8 << 30;
	return 0;
}

WEAK int cuMemAllocManaged(void) { return 0; }
WEAK int cuMemFree_v2(void) { return 0; }
WEAK int cuCtxSetCurrent(void) { return 0; }
WEAK int cuCtxGetCurrent(void) { return 0; }
WEAK int cuMemAlloc_v2(void) { return 0; }
#ifndef FAKE_CUDA_OLD_DRIVER
WEAK int cuLaunchKernelEx(void) { return 0; }
#endif
WEAK int cuLaunchCooperativeKernel(void) { return 0; }
COUNTED(cuLaunchKernel)
COUNTED(cuLaunchKernel_ptsz)
COUNTED(cuMemcpy)
COUNTED(cuMemcpy_ptds)
COUNTED(cuMemcpyAsync)
COUNTED(cuMemcpyAsync_ptsz)
COUNTED(cuMemcpyDtoH_v2)
COUNTED(cuMemcpyDtoH_v2_ptds)
COUNTED(cuMemcpyDtoHAsync_v2)
COUNTED(cuMemcpyDtoHAsync_v2_ptsz)
COUNTED(cuMemcpyHtoD_v2)
COUNTED(cuMemcpyHtoD_v2_ptds)
COUNTED(cuMemcpyHtoDAsync_v2)
COUNTED(cuMemcpyHtoDAsync_v2_ptsz)
COUNTED(cuMemcpyDtoD_v2)
COUNTED(cuMemcpyDtoD_v2_ptds)
COUNTED(cuMemcpyDtoDAsync_v2)
COUNTED(cuMemcpyDtoDAsync_v2_ptsz)
COUNTED(cuMemsetD8_v2)
COUNTED(cuMemsetD8_v2_ptds)
COUNTED(cuMemsetD16_v2)
COUNTED(cuMemsetD16_v2_ptds)
COUNTED(cuMemsetD32_v2)
COUNTED(cuMemsetD32_v2_ptds)
COUNTED(cuMemsetD2D8_v2)
COUNTED(cuMemsetD2D8_v2_ptds)
COUNTED(cuMemsetD2D16_v2)
COUNTED(cuMemsetD2D16_v2_ptds)
COUNTED(cuMemsetD2D32_v2)
COUNTED(cuMemsetD2D32_v2_ptds)
COUNTED(cuMemsetD8Async)
COUNTED(cuMemsetD8Async_ptsz)
COUNTED(cuMemsetD16Async)
COUNTED(cuMemsetD16Async_ptsz)
COUNTED(cuMemsetD32Async)
COUNTED(cuMemsetD32Async_ptsz)
COUNTED(cuMemsetD2D8Async)
COUNTED(cuMemsetD2D8Async_ptsz)
COUNTED(cuMemsetD2D16Async)
COUNTED(cuMemsetD2D16Async_ptsz)
COUNTED(cuMemsetD2D32Async)
COUNTED(cuMemsetD2D32Async_ptsz)
COUNTED(cuMemcpy2D_v2)
COUNTED(cuMemcpy2D_v2_ptds)
COUNTED(cuMemcpy2DUnaligned_v2)
COUNTED(cuMemcpy2DUnaligned_v2_ptds)
COUNTED(cuMemcpy2DAsync_v2)
COUNTED(cuMemcpy2DAsync_v2_ptsz)
COUNTED(cuMemcpy3D_v2)
COUNTED(cuMemcpy3D_v2_ptds)
COUNTED(cuMemcpy3DAsync_v2)
COUNTED(cuMemcpy3DAsync_v2_ptsz)
COUNTED(cuMemcpy3DPeer)
COUNTED(cuMemcpy3DPeer_ptds)
COUNTED(cuMemcpy3DPeerAsync)
COUNTED(cuMemcpy3DPeerAsync_ptsz)
COUNTED(cuMemcpyPeer)
COUNTED(cuMemcpyPeer_ptds)
COUNTED(cuMemcpyPeerAsync)
COUNTED(cuMemcpyPeerAsync_ptsz)
COUNTED(cuMemcpyAtoH_v2)
COUNTED(cuMemcpyAtoH_v2_ptds)
COUNTED(cuMemcpyAtoHAsync_v2)
COUNTED(cuMemcpyAtoHAsync_v2_ptsz)
COUNTED(cuMemcpyHtoA_v2)
COUNTED(cuMemcpyHtoA_v2_ptds)
COUNTED(cuMemcpyHtoAAsync_v2)
COUNTED(cuMemcpyHtoAAsync_v2_ptsz)
COUNTED(cuMemcpyAtoD_v2)
COUNTED(cuMemcpyAtoD_v2_ptds)
COUNTED(cuMemcpyDtoA_v2)
COUNTED(cuMemcpyDtoA_v2_ptds)
COUNTED(cuMemcpyAtoA_v2)
COUNTED(cuMemcpyAtoA_v2_ptds)
COUNTED(cuMemPrefetchAsync)
COUNTED(cuMemPrefetchAsync_ptsz)
COUNTED(cuMemPrefetchAsync_v2)
COUNTED(cuMemPrefetchAsync_v2_ptsz)
COUNTED(cuMemcpyBatchAsync)
COUNTED(cuMemcpyBatchAsync_ptsz)
COUNTED(cuMemcpy3DBatchAsync)
COUNTED(cuMemcpy3DBatchAsync_ptsz)
COUNTED(cuMemcpyBatchAsync_v2)
COUNTED(cuMemcpyBatchAsync_v2_ptsz)
COUNTED(cuMemcpy3DBatchAsync_v2)
COUNTED(cuMemcpy3DBatchAsync_v2_ptsz)
COUNTED(cuMemPrefetchBatchAsync)
COUNTED(cuMemPrefetchBatchAsync_ptsz)
COUNTED(cuMemDiscardBatchAsync)
COUNTED(cuMemDiscardBatchAsync_ptsz)
COUNTED(cuMemDiscardAndPrefetchBatchAsync)
COUNTED(cuMemDiscardAndPrefetchBatchAsync_ptsz)
COUNTED(cuMemBatchDecompressAsync)
COUNTED(cuMemBatchDecompressAsync_ptsz)
#ifndef FAKE_CUDA_OLD_DRIVER
COUNTED(cuGraphLaunch)
COUNTED(cuGraphLaunch_ptsz)
#endif

/* One capture at a time. Like the real driver, a sync during it fails (900)
 * and invalidates it. The stream right after the origin stream has joined
 * the capture: it is capturing, but can't end it.
 */
static void *capture_stream;
static int capture_invalidated;

WEAK int cuStreamBeginCapture_v2(void *stream, int mode)
{
	(void)mode;
	capture_stream = stream;
	capture_invalidated = 0;
	return 0;
}

WEAK int cuStreamEndCapture(void *stream, void **graph)
{
	if (capture_stream != NULL && stream == (char *)capture_stream + 1)
		return 903; /* CUDA_ERROR_STREAM_CAPTURE_UNMATCHED */
	if (stream == NULL || stream != capture_stream)
		return 401; /* CUDA_ERROR_ILLEGAL_STATE */
	capture_stream = NULL;
	*graph = (void *)0x1;
	return capture_invalidated ? 901 : 0; /* CUDA_ERROR_STREAM_CAPTURE_INVALIDATED */
}

WEAK int cuStreamIsCapturing(void *stream, int *status)
{
	*status = (capture_stream != NULL && (stream == capture_stream ||
		   stream == (char *)capture_stream + 1)) ?
		  (capture_invalidated ? 2 : 1) : 0;
	return 0;
}

WEAK int cuCtxSynchronize(void)
{
	if (capture_stream != NULL) {
		capture_invalidated = 1;
		return 900; /* CUDA_ERROR_STREAM_CAPTURE_UNSUPPORTED */
	}
	return 0;
}

static int unknown_function(void) { return 0; }

/*
 * Like the real driver: pick the newest variant, and the per-thread default
 * stream one when asked to (cuGetProcAddress_v2 only from CUDA 12.0). An
 * unknown symbol is not an error: NULL, with
 * status CU_GET_PROC_ADDRESS_SYMBOL_NOT_FOUND. With FAKE_CUDA_UNKNOWN_PROCS
 * set, return a function libnvshare doesn't know instead; with
 * FAKE_CUDA_FAIL_PROCS, fail.
 */
static int get_proc_address(const char *symbol, void **pfn, int version,
			    unsigned long long flags, int *status)
{
	static const char *suffixes[] = {"_v2_ptsz", "_v2_ptds", "_ptsz", "_ptds", "_v2", ""};
	const char **suffix = (flags & 2) ? suffixes : suffixes + 4;
	char name[128];
	void *self;

	*pfn = NULL;
	if (getenv("FAKE_CUDA_FAIL_PROCS") != NULL) {
		*pfn = NULL;
	} else if (getenv("FAKE_CUDA_UNKNOWN_PROCS") != NULL) {
		*pfn = (void *)unknown_function;
	} else {
		self = dlopen("libcuda.so.1", RTLD_LAZY | RTLD_NOLOAD);
		for (; *pfn == NULL && suffix < suffixes + 6; suffix++) {
			if (strcmp(symbol, "cuGetProcAddress") == 0 &&
			    strcmp(*suffix, "_v2") == 0 && version < 12000)
				continue;
			snprintf(name, sizeof(name), "%s%s", symbol, *suffix);
			*pfn = dlsym(self, name);
		}
	}
	if (status != NULL)
		*status = *pfn != NULL ? 0 : 1; /* CU_GET_PROC_ADDRESS_SYMBOL_NOT_FOUND */
	if (getenv("FAKE_CUDA_FAIL_PROCS") != NULL)
		return 500; /* CUDA_ERROR_NOT_FOUND */
	return 0;
}

#ifndef FAKE_CUDA_OLD_DRIVER
WEAK int cuGetProcAddress_v2(const char *symbol, void **pfn, int version,
			     unsigned long long flags, int *status)
{
	return get_proc_address(symbol, pfn, version, flags, status);
}
#endif

/* Like the real driver: an unknown symbol is an error, and *pfn is untouched */
WEAK int cuGetProcAddress(const char *symbol, void **pfn, int version,
			  unsigned long long flags)
{
	void *fn;
	int ret = get_proc_address(symbol, &fn, version, flags, NULL);

	if (ret == 0 && fn == NULL)
		ret = 500; /* CUDA_ERROR_NOT_FOUND */
	if (ret == 0)
		*pfn = fn;
	return ret;
}
