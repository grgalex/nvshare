/*
 * Copyright (c) 2023 Georgios Alexopoulos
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
 * Hook CUDA function calls.
 */

/*
 * Defining _GNU_SOURCE allows us to call dlvsym().
 *
 * More on _GNU_SOURCE: https://stackoverflow.com/a/5583764
 */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif /* _GNU_SOURCE */

#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <pthread.h>
#include <inttypes.h>

#include "comm.h"
#include "common.h"
#include "cuda_defs.h"
#include "client.h"
#include "utlist.h"

#define ENV_NVSHARE_ENABLE_SINGLE_OVERSUB  "NVSHARE_ENABLE_SINGLE_OVERSUB"
#define ENV_NVSHARE_DISABLE_BOUNCE_COPIES  "NVSHARE_DISABLE_BOUNCE_COPIES"

#define MEMINFO_RESERVE_MIB 1536           /* MiB */
#define KERN_SYNC_DURATION_BIG 10          /* seconds */
#define KERN_SYNC_WINDOW_STEPDOWN_THRESH 1 /* seconds */
#define KERN_SYNC_WINDOW_MAX 2048          /* Pending Kernels */

static void *real_dlsym_225(void *handle, const char *symbol);
static void *get_variant_hook(const char *symbol);
static void *hook_for_real(const char *symbol, void *fn);
static void *hook_proc(const char *symbol, void *fn, CUresult *result);

cuCtxSynchronize_func real_cuCtxSynchronize = NULL;
cuLaunchKernel_func real_cuLaunchKernel = NULL;
cuMemcpy_func real_cuMemcpy = NULL;
cuMemcpyAsync_func real_cuMemcpyAsync = NULL;
cuMemcpyDtoH_func real_cuMemcpyDtoH = NULL;
cuMemcpyDtoHAsync_func real_cuMemcpyDtoHAsync = NULL;
cuMemcpyHtoD_func real_cuMemcpyHtoD = NULL;
cuMemcpyHtoDAsync_func real_cuMemcpyHtoDAsync = NULL;
cuMemcpyDtoD_func real_cuMemcpyDtoD = NULL;
cuMemcpyDtoDAsync_func real_cuMemcpyDtoDAsync = NULL;
cuGetProcAddress_func real_cuGetProcAddress = NULL;
cuGetProcAddress_v2_func real_cuGetProcAddress_v2 = NULL;
cuMemAllocManaged_func real_cuMemAllocManaged = NULL;
cuMemFree_func real_cuMemFree = NULL;
cuMemGetInfo_func real_cuMemGetInfo = NULL;
cuGetErrorString_func real_cuGetErrorString = NULL;
cuGetErrorName_func real_cuGetErrorName = NULL;
cuCtxSetCurrent_func real_cuCtxSetCurrent = NULL;
cuCtxGetCurrent_func real_cuCtxGetCurrent = NULL;
cuInit_func real_cuInit = NULL;
cuLaunchKernel_func real_cuLaunchKernel_ptsz = NULL;
cuMemcpy_func real_cuMemcpy_ptds = NULL;
cuMemcpyAsync_func real_cuMemcpyAsync_ptsz = NULL;
cuMemcpyDtoH_func real_cuMemcpyDtoH_v2_ptds = NULL;
cuMemcpyDtoHAsync_func real_cuMemcpyDtoHAsync_v2_ptsz = NULL;
cuMemcpyHtoD_func real_cuMemcpyHtoD_v2_ptds = NULL;
cuMemcpyHtoDAsync_func real_cuMemcpyHtoDAsync_v2_ptsz = NULL;
cuMemcpyDtoD_func real_cuMemcpyDtoD_v2_ptds = NULL;
cuMemcpyDtoDAsync_func real_cuMemcpyDtoDAsync_v2_ptsz = NULL;
cuLaunchKernelEx_func real_cuLaunchKernelEx = NULL;
cuLaunchKernelEx_func real_cuLaunchKernelEx_ptsz = NULL;
cuLaunchCooperativeKernel_func real_cuLaunchCooperativeKernel = NULL;
cuLaunchCooperativeKernel_func real_cuLaunchCooperativeKernel_ptsz = NULL;
cuGraphLaunch_func real_cuGraphLaunch = NULL;
cuGraphLaunch_func real_cuGraphLaunch_ptsz = NULL;
cuStreamBeginCapture_func real_cuStreamBeginCapture = NULL;
cuStreamBeginCapture_func real_cuStreamBeginCapture_ptsz = NULL;
cuStreamBeginCapture_v2_func real_cuStreamBeginCapture_v2 = NULL;
cuStreamBeginCapture_v2_func real_cuStreamBeginCapture_v2_ptsz = NULL;
cuStreamBeginCaptureToGraph_func real_cuStreamBeginCaptureToGraph = NULL;
cuStreamBeginCaptureToGraph_func real_cuStreamBeginCaptureToGraph_ptsz = NULL;
cuStreamEndCapture_func real_cuStreamEndCapture = NULL;
cuStreamEndCapture_func real_cuStreamEndCapture_ptsz = NULL;
cuStreamIsCapturing_func real_cuStreamIsCapturing = NULL;
static cuMemAlloc_func real_cuMemAlloc;
static cuPointerGetAttributes_func real_cuPointerGetAttributes;
static cuEventCreate_func real_cuEventCreate;
static cuEventRecord_func real_cuEventRecord;
static cuEventQuery_func real_cuEventQuery;
static cuCtxGetId_func real_cuCtxGetId;
static cuLaunchHostFunc_func real_cuLaunchHostFunc;
static cuLaunchHostFunc_func real_cuLaunchHostFunc_ptsz;
static cuStreamGetId_func real_cuStreamGetId;
static cuEventDestroy_func real_cuEventDestroy;
static cuCtxPushCurrent_func real_cuCtxPushCurrent;
static cuCtxPopCurrent_func real_cuCtxPopCurrent;
static cuDevicePrimaryCtxGetState_func real_cuDevicePrimaryCtxGetState;
static cuDevicePrimaryCtxRetain_func real_cuDevicePrimaryCtxRetain;
cuCtxDestroy_func real_cuCtxDestroy_v2 = NULL;
cuDevicePrimaryCtx_func real_cuDevicePrimaryCtxRelease_v2 = NULL;
cuDevicePrimaryCtx_func real_cuDevicePrimaryCtxReset_v2 = NULL;

/*
 * Functions that only need to wait for the GPU lock, as (name, suffix of
 * its per-thread default stream variant, parameters, arguments).
 */
#define LOCKED_FUNCTIONS(X) \
	X(cuMemsetD8_v2, _ptds, (CUdeviceptr dstDevice, unsigned char uc, size_t N), (dstDevice, uc, N)) \
	X(cuMemsetD16_v2, _ptds, (CUdeviceptr dstDevice, unsigned short us, size_t N), (dstDevice, us, N)) \
	X(cuMemsetD32_v2, _ptds, (CUdeviceptr dstDevice, unsigned int ui, size_t N), (dstDevice, ui, N)) \
	X(cuMemsetD2D8_v2, _ptds, (CUdeviceptr dstDevice, size_t dstPitch, unsigned char uc, size_t Width, size_t Height), (dstDevice, dstPitch, uc, Width, Height)) \
	X(cuMemsetD2D16_v2, _ptds, (CUdeviceptr dstDevice, size_t dstPitch, unsigned short us, size_t Width, size_t Height), (dstDevice, dstPitch, us, Width, Height)) \
	X(cuMemsetD2D32_v2, _ptds, (CUdeviceptr dstDevice, size_t dstPitch, unsigned int ui, size_t Width, size_t Height), (dstDevice, dstPitch, ui, Width, Height)) \
	X(cuMemsetD8Async, _ptsz, (CUdeviceptr dstDevice, unsigned char uc, size_t N, CUstream hStream), (dstDevice, uc, N, hStream)) \
	X(cuMemsetD16Async, _ptsz, (CUdeviceptr dstDevice, unsigned short us, size_t N, CUstream hStream), (dstDevice, us, N, hStream)) \
	X(cuMemsetD32Async, _ptsz, (CUdeviceptr dstDevice, unsigned int ui, size_t N, CUstream hStream), (dstDevice, ui, N, hStream)) \
	X(cuMemsetD2D8Async, _ptsz, (CUdeviceptr dstDevice, size_t dstPitch, unsigned char uc, size_t Width, size_t Height, CUstream hStream), (dstDevice, dstPitch, uc, Width, Height, hStream)) \
	X(cuMemsetD2D16Async, _ptsz, (CUdeviceptr dstDevice, size_t dstPitch, unsigned short us, size_t Width, size_t Height, CUstream hStream), (dstDevice, dstPitch, us, Width, Height, hStream)) \
	X(cuMemsetD2D32Async, _ptsz, (CUdeviceptr dstDevice, size_t dstPitch, unsigned int ui, size_t Width, size_t Height, CUstream hStream), (dstDevice, dstPitch, ui, Width, Height, hStream)) \
	X(cuMemcpy2D_v2, _ptds, (const CUDA_MEMCPY2D *pCopy), (pCopy)) \
	X(cuMemcpy2DUnaligned_v2, _ptds, (const CUDA_MEMCPY2D *pCopy), (pCopy)) \
	X(cuMemcpy2DAsync_v2, _ptsz, (const CUDA_MEMCPY2D *pCopy, CUstream hStream), (pCopy, hStream)) \
	X(cuMemcpy3D_v2, _ptds, (const CUDA_MEMCPY3D *pCopy), (pCopy)) \
	X(cuMemcpy3DAsync_v2, _ptsz, (const CUDA_MEMCPY3D *pCopy, CUstream hStream), (pCopy, hStream)) \
	X(cuMemcpy3DPeer, _ptds, (const CUDA_MEMCPY3D_PEER *pCopy), (pCopy)) \
	X(cuMemcpy3DPeerAsync, _ptsz, (const CUDA_MEMCPY3D_PEER *pCopy, CUstream hStream), (pCopy, hStream)) \
	X(cuMemcpyPeer, _ptds, (CUdeviceptr dstDevice, CUcontext dstContext, CUdeviceptr srcDevice, CUcontext srcContext, size_t ByteCount), (dstDevice, dstContext, srcDevice, srcContext, ByteCount)) \
	X(cuMemcpyPeerAsync, _ptsz, (CUdeviceptr dstDevice, CUcontext dstContext, CUdeviceptr srcDevice, CUcontext srcContext, size_t ByteCount, CUstream hStream), (dstDevice, dstContext, srcDevice, srcContext, ByteCount, hStream)) \
	X(cuMemcpyAtoH_v2, _ptds, (void *dstHost, CUarray srcArray, size_t srcOffset, size_t ByteCount), (dstHost, srcArray, srcOffset, ByteCount)) \
	X(cuMemcpyAtoHAsync_v2, _ptsz, (void *dstHost, CUarray srcArray, size_t srcOffset, size_t ByteCount, CUstream hStream), (dstHost, srcArray, srcOffset, ByteCount, hStream)) \
	X(cuMemcpyHtoA_v2, _ptds, (CUarray dstArray, size_t dstOffset, const void *srcHost, size_t ByteCount), (dstArray, dstOffset, srcHost, ByteCount)) \
	X(cuMemcpyHtoAAsync_v2, _ptsz, (CUarray dstArray, size_t dstOffset, const void *srcHost, size_t ByteCount, CUstream hStream), (dstArray, dstOffset, srcHost, ByteCount, hStream)) \
	X(cuMemcpyAtoD_v2, _ptds, (CUdeviceptr dstDevice, CUarray srcArray, size_t srcOffset, size_t ByteCount), (dstDevice, srcArray, srcOffset, ByteCount)) \
	X(cuMemcpyDtoA_v2, _ptds, (CUarray dstArray, size_t dstOffset, CUdeviceptr srcDevice, size_t ByteCount), (dstArray, dstOffset, srcDevice, ByteCount)) \
	X(cuMemcpyAtoA_v2, _ptds, (CUarray dstArray, size_t dstOffset, CUarray srcArray, size_t srcOffset, size_t ByteCount), (dstArray, dstOffset, srcArray, srcOffset, ByteCount)) \
	X(cuMemPrefetchAsync, _ptsz, (CUdeviceptr devPtr, size_t count, CUdevice dstDevice, CUstream hStream), (devPtr, count, dstDevice, hStream)) \
	X(cuMemPrefetchAsync_v2, _ptsz, (CUdeviceptr devPtr, size_t count, CUmemLocation location, unsigned int flags, CUstream hStream), (devPtr, count, location, flags, hStream)) \
	X(cuMemcpyBatchAsync, _ptsz, (CUdeviceptr *dsts, CUdeviceptr *srcs, size_t *sizes, size_t count, CUmemcpyAttributes *attrs, size_t *attrsIdxs, size_t numAttrs, size_t *failIdx, CUstream hStream), (dsts, srcs, sizes, count, attrs, attrsIdxs, numAttrs, failIdx, hStream)) \
	X(cuMemcpy3DBatchAsync, _ptsz, (size_t numOps, CUDA_MEMCPY3D_BATCH_OP *opList, size_t *failIdx, unsigned long long flags, CUstream hStream), (numOps, opList, failIdx, flags, hStream)) \
	X(cuMemcpyBatchAsync_v2, _ptsz, (CUdeviceptr *dsts, CUdeviceptr *srcs, size_t *sizes, size_t count, CUmemcpyAttributes *attrs, size_t *attrsIdxs, size_t numAttrs, CUstream hStream), (dsts, srcs, sizes, count, attrs, attrsIdxs, numAttrs, hStream)) \
	X(cuMemcpy3DBatchAsync_v2, _ptsz, (size_t numOps, CUDA_MEMCPY3D_BATCH_OP *opList, unsigned long long flags, CUstream hStream), (numOps, opList, flags, hStream)) \
	X(cuMemPrefetchBatchAsync, _ptsz, (CUdeviceptr *dptrs, size_t *sizes, size_t count, CUmemLocation *prefetchLocs, size_t *prefetchLocIdxs, size_t numPrefetchLocs, unsigned long long flags, CUstream hStream), (dptrs, sizes, count, prefetchLocs, prefetchLocIdxs, numPrefetchLocs, flags, hStream)) \
	X(cuMemDiscardBatchAsync, _ptsz, (CUdeviceptr *dptrs, size_t *sizes, size_t count, unsigned long long flags, CUstream hStream), (dptrs, sizes, count, flags, hStream)) \
	X(cuMemDiscardAndPrefetchBatchAsync, _ptsz, (CUdeviceptr *dptrs, size_t *sizes, size_t count, CUmemLocation *prefetchLocs, size_t *prefetchLocIdxs, size_t numPrefetchLocs, unsigned long long flags, CUstream hStream), (dptrs, sizes, count, prefetchLocs, prefetchLocIdxs, numPrefetchLocs, flags, hStream)) \
	X(cuMemBatchDecompressAsync, _ptsz, (CUmemDecompressParams *paramsArray, size_t count, unsigned int flags, size_t *errorIndex, CUstream stream), (paramsArray, count, flags, errorIndex, stream))

#define LOCKED_REAL(name, params) static CUresult (*real_##name) params = NULL;
#define LOCKED_REALS(name, suffix, params, args) \
	LOCKED_REAL(name, params) LOCKED_REAL(name##suffix, params)
LOCKED_FUNCTIONS(LOCKED_REALS)

/* Number of open stream captures. Syncing while one is open breaks it (#28). */
pthread_mutex_t capture_mutex = PTHREAD_MUTEX_INITIALIZER;
pthread_cond_t capture_cv = PTHREAD_COND_INITIALIZER;
int active_captures = 0;


size_t nvshare_size_mem_allocatable = 0;
size_t sum_allocated = 0;

int kern_since_sync = 0;
int pending_kernel_window = 1;
pthread_mutex_t kcount_mutex;

int enable_single_oversub = 0;
static int bounce_copies = 1;

static void *libcuda_handle = NULL;
static void *libcuda_base = NULL;

/* Representation of a CUDA memory allocation */
struct cuda_mem_allocation {
	CUdeviceptr ptr;
	size_t size;
	struct cuda_mem_allocation *next;
};

/* Linked list that holds all memory allocations of current application. */
struct cuda_mem_allocation *cuda_allocation_list = NULL;

/* Initializaters will be executed only once per client application */
static pthread_once_t init_libnvshare_done = PTHREAD_ONCE_INIT;
static pthread_once_t init_done = PTHREAD_ONCE_INIT;

static void *optional_sym(void *handle, const char *symbol)
{
	void *sym;
	char *error;

	dlerror();
	sym = real_dlsym_225(handle, symbol);
	error = dlerror();
	if (error != NULL) {
		log_debug("%s", error);
		return NULL;
	}
	return sym;
}

/* Load real CUDA Driver API functions and bootstrap auxiliary stuff. */
static void bootstrap_cuda(void)
{
	char *error;
	void *cuda_handle;


	true_or_exit(pthread_mutex_init(&kcount_mutex, NULL) == 0);


	cuda_handle = dlopen("libcuda.so", RTLD_LAZY);
	if (!cuda_handle) {
		error = dlerror();
		log_fatal("%s", error);
	}
	/*
	 * For dlsym(), a return value of NULL does not necessarily indicate
	 * an error. Therefore, we must:
	 *  1. clear the previous error state by calling dlerror()
	 *  2. call dlsym()
	 *  3. call dlerror()
	 * If the value which dlerror() returns is not NULL, an error occured.
	 */
	dlerror();
	real_cuMemAllocManaged = (cuMemAllocManaged_func)
		real_dlsym_225(cuda_handle,CUDA_SYMBOL_STRING(cuMemAllocManaged));
	error = dlerror();
	if (error != NULL)
		log_fatal("%s", error);
	real_cuMemFree = (cuMemFree_func)
		real_dlsym_225(cuda_handle,CUDA_SYMBOL_STRING(cuMemFree));
	error = dlerror();
	if (error != NULL)
		log_fatal("%s", error);
	real_cuGetProcAddress = (cuGetProcAddress_func)
		real_dlsym_225(cuda_handle,CUDA_SYMBOL_STRING(cuGetProcAddress));
	error = dlerror();
	if (error != NULL)
		/*
		 * Print a debug message instead of failing immediately, since
		 * this symbol may not be used. This may be the case for CUDA
		 * Runtime <11.3.
		 */
		log_debug("%s", error);
	real_cuGetProcAddress_v2 = (cuGetProcAddress_v2_func)
		real_dlsym_225(cuda_handle, CUDA_SYMBOL_STRING(cuGetProcAddress_v2));
	error = dlerror();
	if (error != NULL)
		/*
		 * Print a debug message instead of failing immediately, since
		 * this symbol may not be used. This may be the case for CUDA
		 * Runtime <12.0.
		 */
		log_debug("%s", error);
	real_cuMemGetInfo = (cuMemGetInfo_func)
		real_dlsym_225(cuda_handle,CUDA_SYMBOL_STRING(cuMemGetInfo));
	error = dlerror();
	if (error != NULL)
		log_fatal("%s", error);
	real_cuGetErrorString = (cuGetErrorString_func)
		real_dlsym_225(cuda_handle,CUDA_SYMBOL_STRING(cuGetErrorString));
	error = dlerror();
	if (error != NULL)
		log_fatal("%s", error);
	real_cuGetErrorName = (cuGetErrorString_func)
		real_dlsym_225(cuda_handle,CUDA_SYMBOL_STRING(cuGetErrorName));
	error = dlerror();
	if (error != NULL)
		log_fatal("%s", error);
	real_cuCtxSetCurrent = (cuCtxSetCurrent_func)
		real_dlsym_225(cuda_handle,CUDA_SYMBOL_STRING(cuCtxSetCurrent));
	error = dlerror();
	if (error != NULL)
		log_fatal("%s", error);
	real_cuCtxGetCurrent = (cuCtxGetCurrent_func)
		real_dlsym_225(cuda_handle,CUDA_SYMBOL_STRING(cuCtxGetCurrent));
	error = dlerror();
	if (error != NULL)
		log_fatal("%s", error);
	real_cuInit = (cuInit_func)
		real_dlsym_225(cuda_handle,CUDA_SYMBOL_STRING(cuInit));
	error = dlerror();
	if (error != NULL)
		log_fatal("%s", error);
	real_cuCtxSynchronize = (cuCtxSynchronize_func)
		real_dlsym_225(cuda_handle,CUDA_SYMBOL_STRING(cuCtxSynchronize));
	error = dlerror();
	if (error != NULL)
		log_fatal("%s", error);
	real_cuLaunchKernel = (cuLaunchKernel_func)
		real_dlsym_225(cuda_handle,CUDA_SYMBOL_STRING(cuLaunchKernel));
	error = dlerror();
	if (error != NULL)
		log_fatal("%s", error);
	real_cuMemcpy = (cuMemcpy_func)
		real_dlsym_225(cuda_handle,CUDA_SYMBOL_STRING(cuMemcpy));
	error = dlerror();
	if (error != NULL)
		log_fatal("%s", error);
	real_cuMemcpyAsync = (cuMemcpyAsync_func)
		real_dlsym_225(cuda_handle,CUDA_SYMBOL_STRING(cuMemcpyAsync));
	error = dlerror();
	if (error != NULL)
		log_fatal("%s", error);
	real_cuMemcpyDtoH = (cuMemcpyDtoH_func)
		real_dlsym_225(cuda_handle,CUDA_SYMBOL_STRING(cuMemcpyDtoH));
	error = dlerror();
	if (error != NULL)
		log_fatal("%s", error);
	real_cuMemcpyDtoHAsync = (cuMemcpyDtoHAsync_func)
		real_dlsym_225(cuda_handle,CUDA_SYMBOL_STRING(cuMemcpyDtoHAsync));
	error = dlerror();
	if (error != NULL)
		log_fatal("%s", error);
	real_cuMemcpyHtoD = (cuMemcpyHtoD_func)
		real_dlsym_225(cuda_handle,CUDA_SYMBOL_STRING(cuMemcpyHtoD));
	error = dlerror();
	if (error != NULL)
		log_fatal("%s", error);
	real_cuMemcpyHtoDAsync = (cuMemcpyHtoDAsync_func)
		real_dlsym_225(cuda_handle,CUDA_SYMBOL_STRING(cuMemcpyHtoDAsync));
	error = dlerror();
	if (error != NULL)
		log_fatal("%s", error);
	real_cuMemcpyDtoD = (cuMemcpyDtoD_func)
		real_dlsym_225(cuda_handle,CUDA_SYMBOL_STRING(cuMemcpyDtoD));
	error = dlerror();
	if (error != NULL)
		log_fatal("%s", error);
	real_cuMemcpyDtoDAsync = (cuMemcpyDtoDAsync_func)
		real_dlsym_225(cuda_handle,CUDA_SYMBOL_STRING(cuMemcpyDtoDAsync));
	error = dlerror();
	if (error != NULL)
		log_fatal("%s", error);

	/* Optional: older drivers lack some of these. */
#define LOAD_LOCKED(name) \
	real_##name = (__typeof__(real_##name))optional_sym(cuda_handle, #name);
#define LOAD_LOCKED_PAIR(name, suffix, params, args) \
	LOAD_LOCKED(name) LOAD_LOCKED(name##suffix)
	LOCKED_FUNCTIONS(LOAD_LOCKED_PAIR)
	real_cuLaunchKernel_ptsz = (cuLaunchKernel_func)optional_sym(cuda_handle, "cuLaunchKernel_ptsz");
	real_cuMemcpy_ptds = (cuMemcpy_func)optional_sym(cuda_handle, "cuMemcpy_ptds");
	real_cuMemcpyAsync_ptsz = (cuMemcpyAsync_func)optional_sym(cuda_handle, "cuMemcpyAsync_ptsz");
	real_cuMemcpyDtoH_v2_ptds = (cuMemcpyDtoH_func)optional_sym(cuda_handle, "cuMemcpyDtoH_v2_ptds");
	real_cuMemcpyDtoHAsync_v2_ptsz = (cuMemcpyDtoHAsync_func)optional_sym(cuda_handle, "cuMemcpyDtoHAsync_v2_ptsz");
	real_cuMemcpyHtoD_v2_ptds = (cuMemcpyHtoD_func)optional_sym(cuda_handle, "cuMemcpyHtoD_v2_ptds");
	real_cuMemcpyHtoDAsync_v2_ptsz = (cuMemcpyHtoDAsync_func)optional_sym(cuda_handle, "cuMemcpyHtoDAsync_v2_ptsz");
	real_cuMemcpyDtoD_v2_ptds = (cuMemcpyDtoD_func)optional_sym(cuda_handle, "cuMemcpyDtoD_v2_ptds");
	real_cuMemcpyDtoDAsync_v2_ptsz = (cuMemcpyDtoDAsync_func)optional_sym(cuda_handle, "cuMemcpyDtoDAsync_v2_ptsz");
	real_cuLaunchKernelEx = (cuLaunchKernelEx_func)optional_sym(cuda_handle, "cuLaunchKernelEx");
	real_cuLaunchKernelEx_ptsz = (cuLaunchKernelEx_func)optional_sym(cuda_handle, "cuLaunchKernelEx_ptsz");
	real_cuLaunchCooperativeKernel = (cuLaunchCooperativeKernel_func)optional_sym(cuda_handle, "cuLaunchCooperativeKernel");
	real_cuLaunchCooperativeKernel_ptsz = (cuLaunchCooperativeKernel_func)optional_sym(cuda_handle, "cuLaunchCooperativeKernel_ptsz");
	real_cuGraphLaunch = (cuGraphLaunch_func)optional_sym(cuda_handle, "cuGraphLaunch");
	real_cuGraphLaunch_ptsz = (cuGraphLaunch_func)optional_sym(cuda_handle, "cuGraphLaunch_ptsz");
	real_cuStreamBeginCapture = (cuStreamBeginCapture_func)optional_sym(cuda_handle, "cuStreamBeginCapture");
	real_cuStreamBeginCapture_ptsz = (cuStreamBeginCapture_func)optional_sym(cuda_handle, "cuStreamBeginCapture_ptsz");
	real_cuStreamBeginCapture_v2 = (cuStreamBeginCapture_v2_func)optional_sym(cuda_handle, "cuStreamBeginCapture_v2");
	real_cuStreamBeginCapture_v2_ptsz = (cuStreamBeginCapture_v2_func)optional_sym(cuda_handle, "cuStreamBeginCapture_v2_ptsz");
	real_cuStreamBeginCaptureToGraph = (cuStreamBeginCaptureToGraph_func)optional_sym(cuda_handle, "cuStreamBeginCaptureToGraph");
	real_cuStreamBeginCaptureToGraph_ptsz = (cuStreamBeginCaptureToGraph_func)optional_sym(cuda_handle, "cuStreamBeginCaptureToGraph_ptsz");
	real_cuStreamEndCapture = (cuStreamEndCapture_func)optional_sym(cuda_handle, "cuStreamEndCapture");
	real_cuStreamEndCapture_ptsz = (cuStreamEndCapture_func)optional_sym(cuda_handle, "cuStreamEndCapture_ptsz");
	real_cuStreamIsCapturing = (cuStreamIsCapturing_func)optional_sym(cuda_handle, "cuStreamIsCapturing");
	real_cuMemAlloc = (cuMemAlloc_func)optional_sym(cuda_handle, "cuMemAlloc_v2");
	real_cuPointerGetAttributes = (cuPointerGetAttributes_func)optional_sym(cuda_handle, "cuPointerGetAttributes");
	real_cuEventCreate = (cuEventCreate_func)optional_sym(cuda_handle, "cuEventCreate");
	real_cuEventRecord = (cuEventRecord_func)optional_sym(cuda_handle, "cuEventRecord");
	real_cuEventQuery = (cuEventQuery_func)optional_sym(cuda_handle, "cuEventQuery");
	real_cuCtxGetId = (cuCtxGetId_func)optional_sym(cuda_handle, "cuCtxGetId");
	real_cuLaunchHostFunc = (cuLaunchHostFunc_func)optional_sym(cuda_handle, "cuLaunchHostFunc");
	real_cuLaunchHostFunc_ptsz = (cuLaunchHostFunc_func)optional_sym(cuda_handle, "cuLaunchHostFunc_ptsz");
	real_cuStreamGetId = (cuStreamGetId_func)optional_sym(cuda_handle, "cuStreamGetId");
	real_cuEventDestroy = (cuEventDestroy_func)optional_sym(cuda_handle, "cuEventDestroy_v2");
	real_cuCtxPushCurrent = (cuCtxPushCurrent_func)optional_sym(cuda_handle, "cuCtxPushCurrent_v2");
	real_cuCtxPopCurrent = (cuCtxPopCurrent_func)optional_sym(cuda_handle, "cuCtxPopCurrent_v2");
	real_cuDevicePrimaryCtxGetState = (cuDevicePrimaryCtxGetState_func)optional_sym(cuda_handle, "cuDevicePrimaryCtxGetState");
	real_cuDevicePrimaryCtxRetain = (cuDevicePrimaryCtxRetain_func)optional_sym(cuda_handle, "cuDevicePrimaryCtxRetain");
	real_cuCtxDestroy_v2 = (cuCtxDestroy_func)optional_sym(cuda_handle, "cuCtxDestroy_v2");
	real_cuDevicePrimaryCtxRelease_v2 = (cuDevicePrimaryCtx_func)optional_sym(cuda_handle, "cuDevicePrimaryCtxRelease_v2");
	real_cuDevicePrimaryCtxReset_v2 = (cuDevicePrimaryCtx_func)optional_sym(cuda_handle, "cuDevicePrimaryCtxReset_v2");
	if (real_cuMemAlloc == NULL || real_cuPointerGetAttributes == NULL ||
	    real_cuEventCreate == NULL || real_cuEventRecord == NULL ||
	    real_cuEventQuery == NULL || real_cuCtxGetId == NULL ||
	    real_cuStreamGetId == NULL || real_cuEventDestroy == NULL ||
	    real_cuCtxPushCurrent == NULL || real_cuCtxPopCurrent == NULL ||
	    real_cuDevicePrimaryCtxGetState == NULL ||
	    real_cuDevicePrimaryCtxRetain == NULL ||
	    real_cuDevicePrimaryCtxRelease_v2 == NULL)
		bounce_copies = 0;

	Dl_info cuda_info;
	if (dladdr((void *)real_cuInit, &cuda_info) == 0)
		log_fatal("dladdr() failed for the real cuInit");
	libcuda_handle = cuda_handle;
	libcuda_base = cuda_info.dli_fbase;
}


/*
 * The app's allocations and their sum, which the app's threads update at the
 * same time.
 */
static pthread_mutex_t alloc_mutex = PTHREAD_MUTEX_INITIALIZER;

/* Append a new CUDA memory allocation at the end of the list. Called with
 * alloc_mutex, its size already in sum_allocated.
 */
static void insert_cuda_allocation(CUdeviceptr dptr, size_t bytesize)
{
	struct cuda_mem_allocation *allocation;


	log_debug("Total allocated memory on GPU is %.2f MiB",
		  toMiB(sum_allocated));

	true_or_exit(allocation = malloc(sizeof(*allocation)));

	allocation->ptr = dptr;
	allocation->size = bytesize;
	allocation->next = NULL;
	LL_APPEND(cuda_allocation_list, allocation);
}

/*
 * Remove a CUDA memory allocation given the pointer it starts at. Only the
 * oldest: once freed, the address may already be another thread's new one.
 */
static void remove_cuda_allocation(CUdeviceptr rm_ptr)
{
	struct cuda_mem_allocation *a;


	true_or_exit(pthread_mutex_lock(&alloc_mutex) == 0);
	LL_FOREACH(cuda_allocation_list, a) {
		if (a->ptr == rm_ptr) {
			sum_allocated -= a->size;
			log_debug("Total allocated memory on GPU is %.2f MiB",
				  toMiB(sum_allocated));
			LL_DELETE(cuda_allocation_list, a);
			free(a);
			break;
		}
	}
	true_or_exit(pthread_mutex_unlock(&alloc_mutex) == 0);
}


/* Toggle debug mode and single process oversubscription based on envvars */
static void initialize_libnvshare(void)
{
	char *value;
	value = getenv(ENV_NVSHARE_DEBUG);
	if (value != NULL)
		__debug = 1;
	value = getenv(ENV_NVSHARE_ENABLE_SINGLE_OVERSUB);
	if (value != NULL) {
		enable_single_oversub = 1;
		log_warn("Enabling GPU memory oversubscription for this"
		         " application");
	}

	if (getenv(ENV_NVSHARE_DISABLE_BOUNCE_COPIES) != NULL)
		bounce_copies = 0;

	bootstrap_cuda();
}


/*
 * Check the return value of a CUDA Driver API function call for errors.
 *
 * Interpret using the Driver API functions:
 * - cuGetErrorString
 * - cuGetErrorName
 */
void cuda_driver_check_error(CUresult err, const char *func_name)
{
	if (err != CUDA_SUCCESS) {
		const char *err_string = "unknown";
		const char *err_name = "unknown";
		/* These fail and leave the strings unset during CUDA teardown */
		if (real_cuGetErrorString(err, &err_string) != CUDA_SUCCESS)
			err_string = "unknown";
		if (real_cuGetErrorName(err, &err_name) != CUDA_SUCCESS)
			err_name = "unknown";
		log_warn("%s returned %s: %s",
	                 func_name, err_name, err_string);
	}
}


/*
 * Since we're interposing dlsym() in libnvshare, we use dlvsym() to obtain the
 * address of the real dlsym function.
 *
 * Depending on glibc version, we look for the appropriate symbol.
 *
 * Some context on the implementation:
 *
 * glibc 2.34 remove the internal __libc_dlsym() symbol that NVIDIA uses in
 * their cuHook example:
 * https://github.com/phrb/intro-cuda/blob/d38323b81cd799dc09179e2ef27aa8f81b6dac40/src/cuda-samples/7_CUDALibraries/cuHook/libcuhook.cpp#L43
 *
 * One solution, discussed in apitrace's repo is to use dlvsym(), which also
 * takes a version string as a 3rd argument, in order to obtain the real
 * dlsym().
 *
 * This is what user 'manisandro' suggested 8 years ago, when warning about
 * using the private __libc_dlsym():
 * https://github.com/apitrace/apitrace/issues/258
 *
 * The maintainer of the repo didn't heed the warning back then, it came back
 * 8 years later and bit them.
 *
 * This is also what user "derhass" suggests:
 * https://stackoverflow.com/a/18825060
 * (See section "UPDATE FOR 2021/glibc-2.34").
 *
 * Given all the above, we obtain the real `dlsym()` as such:
 * real_dlsym=dlvsym(RTLD_NEXT, "dlsym", "GLIBC_2.2.5");
 *
 * Since we have to explicitly use a version argument in dlvsym(), we also have
 * to define and export two versions of dlsym (hence the linker script.), one
 * for each distinct glibc symbol version.
 *
 */
static void *real_dlsym_225(void *handle, const char *symbol)
{
	typedef void *(dlsym_t)(void *, const char *);
	static dlsym_t *r_dlsym;
	char *err;


	if (!r_dlsym) {
		dlerror();
		r_dlsym = (dlsym_t*)dlvsym(RTLD_NEXT, "dlsym", "GLIBC_2.2.5");
		err = dlerror();
		if (err != NULL)
			log_fatal("%s", err);
	}

	return (*r_dlsym)(handle, symbol);
}

static void *real_dlsym_234(void *handle, const char *symbol)
{
	typedef void *(dlsym_t)(void *, const char *);
	static dlsym_t *r_dlsym;
	char *err;


	if (!r_dlsym) {
		dlerror();
		r_dlsym = (dlsym_t*)dlvsym(RTLD_NEXT, "dlsym", "GLIBC_2.34");
		err = dlerror();
		if (err != NULL)
			log_fatal("%s", err);
	}

	return (*r_dlsym)(handle, symbol);
}


/*
 * CUDA Runtime API uses dlopen()/dlsym() to obtain addresses of the Driver API
 * functions.
 *
 * [spoiler: from CUDA 11.3 onwards, it only uses dlsym() to get the address
 *  of cuGetProcAddress() and then uses the latter to obtain the addresses
 *  of all other Driver API functions/symbols.]
 *
 * When the user program calls dlsym() requesting a Driver API symbol, return
 * our interposed version.
 *
 * In all other cases, call the real dlsym() from glibc and pass on the
 * requested symbol string.
 */
static void *get_hook(const char *symbol)
{
	if (strncmp(symbol, "cu", 2) != 0) {
		return NULL;
	} else if (strcmp(symbol, CUDA_SYMBOL_STRING(cuMemAlloc)) == 0) {
		return (void *)(&cuMemAlloc);
	} else if (strcmp(symbol, CUDA_SYMBOL_STRING(cuMemFree)) == 0) {
		return (void *)(&cuMemFree);
	} else if (strcmp(symbol, CUDA_SYMBOL_STRING(cuMemGetInfo)) == 0) {
		return (void *)(&cuMemGetInfo);
	} else if (strcmp(symbol, CUDA_SYMBOL_STRING(cuGetProcAddress)) == 0) {
		return (void *)(&cuGetProcAddress);
	} else if (strcmp(symbol, CUDA_SYMBOL_STRING(cuGetProcAddress_v2)) == 0) {
		return (void *)(&cuGetProcAddress_v2);
	} else if (strcmp(symbol, CUDA_SYMBOL_STRING(cuInit)) == 0) {
		return (void *)(&cuInit);
	} else if (strcmp(symbol, CUDA_SYMBOL_STRING(cuLaunchKernel)) == 0) {
		return (void *)(&cuLaunchKernel);
	} else if (strcmp(symbol, CUDA_SYMBOL_STRING(cuMemcpy)) == 0) {
		return (void *)(&cuMemcpy);
	} else if (strcmp(symbol, CUDA_SYMBOL_STRING(cuMemcpyAsync)) == 0) {
		return (void *)(&cuMemcpyAsync);
	} else if (strcmp(symbol, CUDA_SYMBOL_STRING(cuMemcpyDtoH)) == 0) {
		return (void *)(&cuMemcpyDtoH);
	} else if (strcmp(symbol, CUDA_SYMBOL_STRING(cuMemcpyDtoHAsync)) == 0) {
		return (void *)(&cuMemcpyDtoHAsync);
	} else if (strcmp(symbol, CUDA_SYMBOL_STRING(cuMemcpyHtoD)) == 0) {
		return (void *)(&cuMemcpyHtoD);
	} else if (strcmp(symbol, CUDA_SYMBOL_STRING(cuMemcpyHtoDAsync)) == 0) {
		return (void *)(&cuMemcpyHtoDAsync);
	} else if (strcmp(symbol, CUDA_SYMBOL_STRING(cuMemcpyDtoD)) == 0) {
		return (void *)(&cuMemcpyDtoD);
	} else if (strcmp(symbol, CUDA_SYMBOL_STRING(cuMemcpyDtoDAsync)) == 0) {
		return (void *)(&cuMemcpyDtoDAsync);
	}

	return get_variant_hook(symbol);
}

/* Some drivers dlsym() their own functions inside cuInit() (#27). */
static int called_from_libcuda(const void *caller)
{
	Dl_info info;

	if (libcuda_base == NULL)
		return 0;
	if (dladdr(caller, &info) == 0)
		return 0;
	return info.dli_fbase == libcuda_base;
}

/*
 * Our hook for symbol, or NULL, with dlerror() set, if the driver lacks it
 * (#18). Before initialization, look at libcuda if it's loaded.
 */
static void *hook_if_driver_has(const char *symbol, void *hook)
{
	static void *loaded_libcuda;
	void *handle = libcuda_handle;

	if (handle == NULL) {
		if (loaded_libcuda == NULL)
			loaded_libcuda = dlopen("libcuda.so.1", RTLD_LAZY | RTLD_NOLOAD);
		handle = loaded_libcuda;
	}
	if (handle == NULL)
		return hook;
	return real_dlsym_225(handle, symbol) != NULL ? hook : NULL;
}

/* Use our libcuda handle: RTLD_DEFAULT would find our preloaded wrapper. */
void *dlsym_225(void *handle, const char *symbol)
{
	void *hook = get_hook(symbol);

	if (hook == NULL)
		return real_dlsym_225(handle, symbol);
	if (called_from_libcuda(__builtin_return_address(0)))
		return real_dlsym_225(libcuda_handle, symbol);
	return hook_if_driver_has(symbol, hook);
}

void *dlsym_234(void *handle, const char *symbol)
{
	void *hook = get_hook(symbol);

	if (hook == NULL)
		return real_dlsym_234(handle, symbol);
	if (called_from_libcuda(__builtin_return_address(0)))
		return real_dlsym_234(libcuda_handle, symbol);
	return hook_if_driver_has(symbol, hook);
}


/*
 * Older CUDA Runtime API (version <=11.2) does the following during internal
 * initialization (when the user program calls it for the first time):
 * 1. Calls dlopen("libcuda.so.1")
 * 2. Calls dlsym() for each function in the Driver API
 *
 * Newer CUDA Runtime API (version >=11.3) works like this:
 * 1. Calls dlopen("libcuda.so.1") and then dlsym("cuGetProcAddress")
 * 2. Calls cuGetProcAddress("cuGetProcAddress")
 *     1. If the pointer to "cuGetProcAddress" is NULL, it falls back to using
 *        dlsym() to get the Driver API function pointers
 *     2. If the pointer to "cuGetProcAddress" is not NULL, it uses
 *        cuGetProcAddress to get the Driver API function pointers.
 *
 * Interpose both, to cover all cases.
 *
 * The logic is the same as when interposing dlsym().
 */
/*
 * Our cuGetProcAddress, in the version the driver gives for cudaVersion: from
 * CUDA 12.0 that's cuGetProcAddress_v2, which also reports a status.
 */
static void *get_proc_address_hook(int cudaVersion, cuuint64_t flags)
{
	void *fn = NULL;

	if (real_cuGetProcAddress_v2 != NULL)
		real_cuGetProcAddress_v2("cuGetProcAddress", &fn, cudaVersion,
					 flags, NULL);
	if (fn != NULL && fn == (void *)real_cuGetProcAddress_v2)
		return (void *)(&cuGetProcAddress_v2);
	return (void *)(&cuGetProcAddress);
}

CUresult cuGetProcAddress(const char *symbol, void **pfn, int cudaVersion,
	cuuint64_t flags)
{
	/*
	* cuGetProcAddress() will be called before cuInit() in CUDA
	* Runtime API (version >=11.3), so cuGetProcAddress() should also
	* serve as an entrypoint.
	* Otherwise, real_cuGetProcAddress may be a NULL pointer
	* when it is called.
	*/
	true_or_exit(pthread_once(&init_libnvshare_done, initialize_libnvshare) == 0);
	true_or_exit(pthread_once(&init_done, initialize_client) == 0);
	CUresult result = CUDA_SUCCESS;

	if (real_cuGetProcAddress == NULL) return CUDA_ERROR_NOT_INITIALIZED;

	if (strcmp(symbol, "cuMemAlloc") == 0) {
		*pfn = (void *)(&cuMemAlloc);
	} else if (strcmp(symbol, "cuMemFree") == 0) {
		*pfn = (void *)(&cuMemFree);
	} else if (strcmp(symbol, "cuMemGetInfo") == 0) {
		*pfn = (void *)(&cuMemGetInfo);
	} else if (strcmp(symbol, "cuGetProcAddress") == 0) {
		*pfn = get_proc_address_hook(cudaVersion, flags);
	} else if (strcmp(symbol, "cuGetProcAddress_v2") == 0 &&
		   real_cuGetProcAddress_v2 != NULL) {
		*pfn = (void *)(&cuGetProcAddress_v2);
	} else if (strcmp(symbol, "cuInit") == 0) {
		*pfn = (void *)(&cuInit);
	} else {
		result = real_cuGetProcAddress(symbol, pfn, cudaVersion, flags);
		*pfn = hook_proc(symbol, *pfn, &result);
	}

	return result;
}


CUresult cuGetProcAddress_v2(const char *symbol, void **pfn, int cudaVersion,
	cuuint64_t flags, CUdriverProcAddressQueryResult *symbolStatus)
{
	/*
	* cuGetProcAddress_v2() will be called before cuInit() in CUDA
	* Runtime API (version >=12.0), so cuGetProcAddress_v2()
	* should also serve as an entrypoint.
	*
	* Otherwise, real_cuGetProcAddress_v2 may be a
	* NULL pointer when it is called.
	*/
	true_or_exit(pthread_once(&init_libnvshare_done, initialize_libnvshare) == 0);
	true_or_exit(pthread_once(&init_done, initialize_client) == 0);
	CUresult result = CUDA_SUCCESS;

	if (real_cuGetProcAddress_v2 == NULL) return CUDA_ERROR_NOT_INITIALIZED;

	/* This covers our custom "if" conditions.
	 * If we end up calling the real cuGetProcAddress_v2,
	 * it will overwrite this value.
	 */
	if (symbolStatus != NULL)
		*symbolStatus = CU_GET_PROC_ADDRESS_SUCCESS;

	if (strcmp(symbol, "cuMemAlloc") == 0) {
		*pfn = (void *)(&cuMemAlloc);
	} else if (strcmp(symbol, "cuMemFree") == 0) {
		*pfn = (void *)(&cuMemFree);
	} else if (strcmp(symbol, "cuMemGetInfo") == 0) {
		*pfn = (void *)(&cuMemGetInfo);
	} else if (strcmp(symbol, "cuGetProcAddress") == 0) {
		*pfn = get_proc_address_hook(cudaVersion, flags);
	} else if (strcmp(symbol, "cuGetProcAddress_v2") == 0 &&
		   real_cuGetProcAddress_v2 != NULL) {
		*pfn = (void *)(&cuGetProcAddress_v2);
	} else if (strcmp(symbol, "cuInit") == 0) {
		*pfn = (void *)(&cuInit);
	} else {
		result = real_cuGetProcAddress_v2(symbol, pfn, cudaVersion,
				                  flags, symbolStatus);
		*pfn = hook_proc(symbol, *pfn, &result);
		if (result == CUDA_SUCCESS && *pfn != NULL && symbolStatus != NULL)
			*symbolStatus = CU_GET_PROC_ADDRESS_SUCCESS;
	}

	return result;
}


/* GPU memory an app may allocate: all of it but MEMINFO_RESERVE_MIB */
static size_t mem_allocatable(size_t total)
{
	size_t reserve = (size_t) MEMINFO_RESERVE_MIB MiB;

	return total > reserve ? total - reserve : 0;
}

CUresult cuMemAlloc(CUdeviceptr *dptr, size_t bytesize)
{
	static int got_max_mem_size = 0;
	size_t junk, total;
	CUresult result = CUDA_SUCCESS;
	int over;


	/* Return immediately if not initialized */
	if (real_cuMemAllocManaged == NULL) return CUDA_ERROR_NOT_INITIALIZED;

	true_or_exit(pthread_mutex_lock(&alloc_mutex) == 0);
	if (got_max_mem_size == 0) {
		result = real_cuMemGetInfo(&junk, &total);
		cuda_driver_check_error(result, CUDA_SYMBOL_STRING(cuMemGetInfo));
		nvshare_size_mem_allocatable = mem_allocatable(total);
		got_max_mem_size = 1;
	}
	over = sum_allocated + bytesize > nvshare_size_mem_allocatable;
	if (over && enable_single_oversub == 0) {
		true_or_exit(pthread_mutex_unlock(&alloc_mutex) == 0);
		return CUDA_ERROR_OUT_OF_MEMORY;
	}
	/* Reserve it, so that other threads' allocations count it */
	sum_allocated += bytesize;
	true_or_exit(pthread_mutex_unlock(&alloc_mutex) == 0);
	if (over)
		log_warn("Memory allocations exceeded physical GPU"
			 " memory capacity. This can cause extreme"
			 " performance degradation!");

	log_debug("cuMemAlloc requested %zu bytes", bytesize);
	result = real_cuMemAllocManaged(dptr, bytesize, CU_MEM_ATTACH_GLOBAL);
	cuda_driver_check_error(result, CUDA_SYMBOL_STRING(cuMemAllocManaged));

	true_or_exit(pthread_mutex_lock(&alloc_mutex) == 0);
	if (result == CUDA_SUCCESS) {
		log_debug("cuMemAllocManaged allocated %zu bytes at 0x%llx",
			bytesize, *dptr);
		insert_cuda_allocation(*dptr, bytesize);
	} else {
		sum_allocated -= bytesize;
	}
	true_or_exit(pthread_mutex_unlock(&alloc_mutex) == 0);

	return result;
}


CUresult cuMemFree(CUdeviceptr dptr)
{
	CUresult result = CUDA_SUCCESS;


	if (real_cuMemFree == NULL) return CUDA_ERROR_NOT_INITIALIZED;
	result = real_cuMemFree(dptr);
	if (result == CUDA_SUCCESS) remove_cuda_allocation(dptr);

	return result;
}


CUresult cuMemGetInfo(size_t *free, size_t *total)
{
	CUresult result = CUDA_SUCCESS;
	size_t allocated;


	/* Return immediately if not initialized */
	if (real_cuMemGetInfo == NULL) return CUDA_ERROR_NOT_INITIALIZED;

	result = real_cuMemGetInfo(free, total);
	cuda_driver_check_error(result, CUDA_SYMBOL_STRING(cuMemGetInfo));

	log_debug("real_cuMemGetInfo returned free=%.2f MiB, total=%.2f MiB",
		 toMiB(*free), toMiB(*total));

        /*
	 * Hide a static amount of GPU memory from the applications. CUDA uses
	 * this memory to store context information and it is not pageable.
	 *
	 * In practice, this amount of memory is not static and depends on
	 * the number of colocated applications. Each one has its own context,
	 * which eats away some physical, non-pageable GPU memory.
	 *
	 * The first application that runs theoretically has (TOTAL_GPU_MEM -
	 * CONTEXT_SIZE) memory available.
	 *
	 * CONTEXT_SIZE typically uses a few hundred MB and depends on the GPU
	 * model.
	 *
	 * cuBLAS and other CUDA libraries also eat away at this memory.
	 *
	 * When another app runs, this "working memory size" shrinks further
	 * and can lead to thrashing within the first application, even when
	 * it runs alone.
	 *
	 * We cannot shrink the memory allocations of a running app, and the
	 * app thinks all of its memory is physically backed, since it's
	 * programmed with cuMemAlloc semantics in mind.
	 *
	 * To avoid internal thrashing, we empirically choose a sane value for
	 * MEMINFO_RESERVE_MIB.
	 */
	/*
	 * What this app may still allocate: other apps' memory is swapped out.
	 * With single-process oversubscription there's no limit, so apps that
	 * size their memory by this keep growing past the GPU's.
	 */
	*free = mem_allocatable(*total);
	if (!enable_single_oversub) {
		true_or_exit(pthread_mutex_lock(&alloc_mutex) == 0);
		allocated = sum_allocated;
		true_or_exit(pthread_mutex_unlock(&alloc_mutex) == 0);
		*free = *free > allocated ? *free - allocated : 0;
	}

	log_debug("nvshare's cuMemGetInfo returning free=%.2f MiB,"
		  " total=%.2f MiB", toMiB(*free), toMiB(*total));
	return result;
}

/*
 * A call to cuInit is an indicator that the present application is a CUDA
 * application and that we should bootstrap nvshare.
 */
CUresult cuInit(unsigned int flags)
{
	CUresult result = CUDA_SUCCESS;

	true_or_exit(pthread_once(&init_libnvshare_done, initialize_libnvshare) == 0);
	true_or_exit(pthread_once(&init_done, initialize_client) == 0);

	result = real_cuInit(flags);
	cuda_driver_check_error(result, CUDA_SYMBOL_STRING(cuInit));

	return result;
}


/* Return 1 if work launched on hStream is being captured into a graph. */
static int stream_is_capturing(CUstream hStream)
{
	CUstreamCaptureStatus status;

	if (__atomic_load_n(&active_captures, __ATOMIC_ACQUIRE) == 0 ||
	    real_cuStreamIsCapturing == NULL)
		return 0;
	if (real_cuStreamIsCapturing(hStream, &status) != CUDA_SUCCESS)
		return 0;
	return status != CU_STREAM_CAPTURE_STATUS_NONE;
}

/*
 * Copies from managed memory to the host run as a kernel instead of on the copy
 * engine, at a fraction of the bandwidth, and much less on a remote NUMA node.
 * Bounce them through device buffers, which the copy engine handles.
 *
 * A copy reuses the buffer of an earlier copy on its stream, which stream order
 * keeps safe, or takes one whose last copy has finished. Otherwise it copies
 * directly: waiting for other streams could deadlock. Handles of destroyed
 * streams and contexts get reused, so tell them apart by id.
 */
#define BOUNCE_MIN (16 * 1024)
#define BOUNCE_POOLS 4		/* Contexts */
#define BOUNCE_SLOTS 4
#define BOUNCE_SLOT_MAX (16 * 1024 * 1024)

typedef CUresult (*copy_out_func)(void *dst, CUdeviceptr src, size_t n,
	CUstream stream);

struct bounce_slot {
	CUdeviceptr buf;
	size_t size;
	CUevent done;		/* Recorded after its last copy */
	unsigned long long stream_id; /* Of its last copy */
	int used;
	int recorded;		/* done marks its last copy */
	int busy;		/* A copy through it is being queued */
};

struct bounce_pool {
	CUcontext ctx;
	unsigned long long ctx_id;
	unsigned int gen;	/* Bumped when the pool is forgotten */
	struct bounce_slot slots[BOUNCE_SLOTS];
};

static pthread_mutex_t bounce_mutex = PTHREAD_MUTEX_INITIALIZER;
static struct bounce_pool bounce_pools[BOUNCE_POOLS];

static unsigned int pointer_attr(CUdeviceptr ptr, int attr)
{
	unsigned int value = 0;
	void *data = &value;

	if (real_cuPointerGetAttributes(1, &attr, &data, ptr) != CUDA_SUCCESS)
		return 0;
	return value;
}

static int is_managed(CUdeviceptr ptr)
{
	return pointer_attr(ptr, CU_POINTER_ATTRIBUTE_IS_MANAGED) != 0;
}

static int is_host(CUdeviceptr ptr)
{
	unsigned int type = pointer_attr(ptr, CU_POINTER_ATTRIBUTE_MEMORY_TYPE);

	return type != CU_MEMORYTYPE_DEVICE && type != CU_MEMORYTYPE_ARRAY &&
	       !is_managed(ptr);
}

/* Forget a pool, for a context that is gone. Called with bounce_mutex. */
static void bounce_pool_forget(struct bounce_pool *pool)
{
	unsigned int gen = pool->gen + 1;

	memset(pool, 0, sizeof(*pool));
	pool->gen = gen;
}

/* The pool of the current context, or NULL. Called with bounce_mutex. */
static struct bounce_pool *bounce_pool_get(void)
{
	unsigned long long id;
	CUcontext ctx = NULL;
	int i;

	if (real_cuCtxGetCurrent(&ctx) != CUDA_SUCCESS || ctx == NULL ||
	    real_cuCtxGetId(ctx, &id) != CUDA_SUCCESS)
		return NULL;
	for (i = 0; i < BOUNCE_POOLS; i++)
		if (bounce_pools[i].ctx_id == id)
			return &bounce_pools[i];
	for (i = 0; i < BOUNCE_POOLS; i++) {
		/* A new context with an old handle: the old one is gone, and its
		 * memory and events with it */
		if (bounce_pools[i].ctx_id == 0 || bounce_pools[i].ctx == ctx) {
			bounce_pool_forget(&bounce_pools[i]);
			bounce_pools[i].ctx = ctx;
			bounce_pools[i].ctx_id = id;
			return &bounce_pools[i];
		}
	}
	return NULL;
}

static int idle(struct bounce_slot *slot)
{
	return !slot->used ||
	       (slot->recorded && real_cuEventQuery(slot->done) == CUDA_SUCCESS);
}

/*
 * A free slot for a copy on queue, holding up to want bytes if it can, or
 * NULL. Called with bounce_mutex and capture_mutex, with no capture active:
 * querying events and allocating memory would break one.
 */
static struct bounce_slot *bounce_slot_get(CUstream queue, size_t want,
	unsigned long long *stream_id, struct bounce_pool **pool_out)
{
	struct bounce_pool *pool = bounce_pool_get();
	struct bounce_slot *slot = NULL, *slots;
	int i;

	if (pool == NULL || real_cuStreamGetId(queue, stream_id) != CUDA_SUCCESS)
		return NULL;
	*pool_out = pool;
	slots = pool->slots;
	for (i = 0; i < BOUNCE_SLOTS && slot == NULL; i++)
		if (!slots[i].busy && slots[i].used && slots[i].stream_id == *stream_id)
			slot = &slots[i];
	for (i = 0; i < BOUNCE_SLOTS && slot == NULL; i++)
		if (!slots[i].busy && slots[i].buf != 0 && idle(&slots[i]))
			slot = &slots[i];
	for (i = 0; i < BOUNCE_SLOTS && slot == NULL; i++)
		if (slots[i].buf == 0)
			slot = &slots[i];
	if (slot == NULL)
		return NULL;
	if (slot->done == NULL &&
	    real_cuEventCreate(&slot->done, CU_EVENT_DISABLE_TIMING) != CUDA_SUCCESS) {
		slot->done = NULL;
		return NULL;
	}
	/* Grow only an idle buffer; a busy one bounces in smaller chunks */
	if (slot->size < want && idle(slot)) {
		if (slot->buf != 0)
			real_cuMemFree(slot->buf);
		slot->size = 0;
		if (real_cuMemAlloc(&slot->buf, want) != CUDA_SUCCESS)
			slot->buf = 0;
		else
			slot->size = want;
	}
	return slot->buf != 0 ? slot : NULL;
}

/*
 * Copy n bytes from src to dst, a host pointer, through a device buffer if src
 * is managed: on stream (the default stream of the API family if NULL), then
 * with copy_out, which keeps the caller's stream and sync semantics. Return 0
 * if the caller should copy as usual.
 */
static int bounce_to_host(void *dst, CUdeviceptr src, size_t n, CUstream stream,
	int per_thread, copy_out_func copy_out, CUresult *result)
{
	CUstream queue = stream ? stream : (per_thread ? CU_STREAM_PER_THREAD : NULL);
	struct bounce_slot *slot = NULL;
	struct bounce_pool *pool = NULL;
	unsigned long long stream_id;
	CUdeviceptr buf = 0;
	size_t size = 0, off, chunk;
	CUevent done = NULL;
	unsigned int gen = 0;
	CUresult recorded;

	if (!bounce_copies || n < BOUNCE_MIN || !is_managed(src))
		return 0;
	true_or_exit(pthread_mutex_lock(&bounce_mutex) == 0);
	if (pthread_mutex_trylock(&capture_mutex) == 0) {
		if (active_captures == 0)
			slot = bounce_slot_get(queue, n < BOUNCE_SLOT_MAX ? n : BOUNCE_SLOT_MAX,
					       &stream_id, &pool);
		true_or_exit(pthread_mutex_unlock(&capture_mutex) == 0);
	}
	if (slot != NULL) {
		slot->busy = 1;
		slot->used = 1;
		slot->stream_id = stream_id;
		buf = slot->buf;
		size = slot->size;
		done = slot->done;
		gen = pool->gen;
	}
	true_or_exit(pthread_mutex_unlock(&bounce_mutex) == 0);
	if (slot == NULL)
		return 0;

	/* Not under bounce_mutex: a synchronous copy may wait for the GPU */
	*result = CUDA_SUCCESS;
	for (off = 0; off < n && *result == CUDA_SUCCESS; off += chunk) {
		chunk = n - off < size ? n - off : size;
		*result = real_cuMemcpyDtoDAsync(buf, src + off, chunk, queue);
		if (*result == CUDA_SUCCESS)
			*result = copy_out((char *)dst + off, buf, chunk, stream);
	}
	recorded = real_cuEventRecord(done, queue);

	true_or_exit(pthread_mutex_lock(&bounce_mutex) == 0);
	/* Unless its context went away meanwhile */
	if (pool->gen == gen) {
		slot->busy = 0;
		/* Without done, only its stream can reuse it safely */
		slot->recorded = recorded == CUDA_SUCCESS;
	}
	true_or_exit(pthread_mutex_unlock(&bounce_mutex) == 0);
	return 1;
}

/*
 * Forget the bounce buffers of ctx, which is going away, or gone. Free the
 * idle ones first if it still exists.
 */
static void bounce_ctx_gone(CUcontext ctx, int still_exists)
{
	struct bounce_pool *pool;
	CUcontext popped;
	int i, j;

	if (!bounce_copies || ctx == NULL)
		return;
	true_or_exit(pthread_mutex_lock(&bounce_mutex) == 0);
	for (i = 0; i < BOUNCE_POOLS; i++) {
		pool = &bounce_pools[i];
		if (pool->ctx_id == 0 || pool->ctx != ctx)
			continue;
		if (still_exists && real_cuCtxPushCurrent(ctx) == CUDA_SUCCESS) {
			for (j = 0; j < BOUNCE_SLOTS; j++) {
				if (pool->slots[j].busy)
					continue;
				if (pool->slots[j].buf != 0)
					real_cuMemFree(pool->slots[j].buf);
				if (pool->slots[j].done != NULL)
					real_cuEventDestroy(pool->slots[j].done);
			}
			real_cuCtxPopCurrent(&popped);
		}
		bounce_pool_forget(pool);
	}
	true_or_exit(pthread_mutex_unlock(&bounce_mutex) == 0);
}

/* The primary context of dev, if active, or NULL. */
static CUcontext primary_ctx(CUdevice dev)
{
	unsigned int flags;
	int active = 0;
	CUcontext ctx;

	if (!bounce_copies ||
	    real_cuDevicePrimaryCtxGetState(dev, &flags, &active) != CUDA_SUCCESS ||
	    !active || real_cuDevicePrimaryCtxRetain(&ctx, dev) != CUDA_SUCCESS)
		return NULL;
	real_cuDevicePrimaryCtxRelease_v2(dev);
	return ctx;
}

CUresult cuCtxDestroy_v2(CUcontext ctx)
{
	if (real_cuCtxDestroy_v2 == NULL) return CUDA_ERROR_NOT_INITIALIZED;
	bounce_ctx_gone(ctx, 1);
	return real_cuCtxDestroy_v2(ctx);
}

/* Other users may keep the primary context: only its last release ends it */
CUresult cuDevicePrimaryCtxRelease_v2(CUdevice dev)
{
	CUcontext ctx;
	CUresult result;

	if (real_cuDevicePrimaryCtxRelease_v2 == NULL) return CUDA_ERROR_NOT_INITIALIZED;
	ctx = primary_ctx(dev);
	result = real_cuDevicePrimaryCtxRelease_v2(dev);
	if (ctx != NULL && primary_ctx(dev) == NULL)
		bounce_ctx_gone(ctx, 0);
	return result;
}

CUresult cuDevicePrimaryCtxReset_v2(CUdevice dev)
{
	if (real_cuDevicePrimaryCtxReset_v2 == NULL) return CUDA_ERROR_NOT_INITIALIZED;
	bounce_ctx_gone(primary_ctx(dev), 1);
	return real_cuDevicePrimaryCtxReset_v2(dev);
}

static CUresult out_dtoh(void *dst, CUdeviceptr src, size_t n, CUstream stream)
{
	(void)stream;
	return real_cuMemcpyDtoH(dst, src, n);
}

static CUresult out_dtoh_ptds(void *dst, CUdeviceptr src, size_t n, CUstream stream)
{
	(void)stream;
	return real_cuMemcpyDtoH_v2_ptds(dst, src, n);
}

static CUresult out_dtoh_async(void *dst, CUdeviceptr src, size_t n, CUstream stream)
{
	return real_cuMemcpyDtoHAsync(dst, src, n, stream);
}

static CUresult out_dtoh_async_ptsz(void *dst, CUdeviceptr src, size_t n, CUstream stream)
{
	return real_cuMemcpyDtoHAsync_v2_ptsz(dst, src, n, stream);
}

static CUresult out_memcpy(void *dst, CUdeviceptr src, size_t n, CUstream stream)
{
	(void)stream;
	return real_cuMemcpy((CUdeviceptr)dst, src, n);
}

static CUresult out_memcpy_ptds(void *dst, CUdeviceptr src, size_t n, CUstream stream)
{
	(void)stream;
	return real_cuMemcpy_ptds((CUdeviceptr)dst, src, n);
}

static CUresult out_memcpy_async(void *dst, CUdeviceptr src, size_t n, CUstream stream)
{
	return real_cuMemcpyAsync((CUdeviceptr)dst, src, n, stream);
}

static CUresult out_memcpy_async_ptsz(void *dst, CUdeviceptr src, size_t n, CUstream stream)
{
	return real_cuMemcpyAsync_ptsz((CUdeviceptr)dst, src, n, stream);
}

/* Count a launch toward the pending kernel window. */
static void count_launch(void)
{
	true_or_exit(pthread_mutex_lock(&kcount_mutex) == 0);
	/*
	 * Dynamic kernel submissing rate control.
	 *
	 * Some applications like to submit a huge amount of kernels in a short
	 * period of time.
	 *
	 * For nvshare, this means that they would still have pending kernels
	 * on the GPU when asked to relinquish the GPU lock.
	 *
	 * Since we sync the CUDA context before releasing the lock, this
	 * would mean we would hold the lock for much longer than TQ seconds,
	 * as that sync could possible take a very long time.
	 *
	 * To alleviate this source of unfairness, try to keep the completion
	 * time of submitted kernels to within 5 seconds, while simultaneously
	 * trying to maintain a good throughput rate for smaller kernels.
	 */
	kern_since_sync++;
	/* Skip while the early release check waits for the GPU; it syncs itself */
	if (pthread_mutex_trylock(&capture_mutex) != 0) {
		true_or_exit(pthread_mutex_unlock(&kcount_mutex) == 0);
		return;
	}
	/* Don't sync during a capture; catch up after it ends */
	if (kern_since_sync >= pending_kernel_window && active_captures == 0) {
		struct timespec cuda_cuda_sync_start_time = {0, 0};
		struct timespec cuda_sync_complete_time = {0, 0};
		struct timespec cuda_sync_duration = {0, 0};
		true_or_exit(clock_gettime(CLOCK_MONOTONIC, &cuda_cuda_sync_start_time) == 0);
		CUresult result = real_cuCtxSynchronize();
		cuda_driver_check_error(result, CUDA_SYMBOL_STRING(cuCtxSynchronize));
		true_or_exit(clock_gettime(CLOCK_MONOTONIC, &cuda_sync_complete_time) == 0);
		timespecsub(&cuda_sync_complete_time, &cuda_cuda_sync_start_time, &cuda_sync_duration);

		/*
		 * Possibly a series of huge kernels. We cannot risk to
		 * simply fall back to previous window. Fall back to
		 * the initial window of 1.
		 */
		if (cuda_sync_duration.tv_sec >= KERN_SYNC_DURATION_BIG)
			pending_kernel_window = 1;

		/*
		 * Intermediate situation, don't be too harsh. Rein the
		 * rate in.
		 */
		else if (cuda_sync_duration.tv_sec >= KERN_SYNC_WINDOW_STEPDOWN_THRESH)
			pending_kernel_window = max(pending_kernel_window/2, 1);

		/*
		 * Max window size is simply a heuristic.
		 */
		else pending_kernel_window = min(pending_kernel_window*2,
				                 KERN_SYNC_WINDOW_MAX);

		log_debug("Pending Kernel Window is %d.", pending_kernel_window);
		kern_since_sync = 0;
	}
	true_or_exit(pthread_mutex_unlock(&capture_mutex) == 0);
	true_or_exit(pthread_mutex_unlock(&kcount_mutex) == 0);
}

static CUresult launch_kernel(cuLaunchKernel_func real, CUfunction f,
	unsigned int gridDimX,
	unsigned int gridDimY, unsigned int gridDimZ, unsigned int blockDimX,
	unsigned int blockDimY, unsigned int blockDimZ,
	unsigned int sharedMemBytes, CUstream hStream, void **kernelParams,
	void **extra, CUstream query_stream)
{
	CUresult result = CUDA_SUCCESS;

	/* Return immediately if not initialized */
	if (real == NULL) return CUDA_ERROR_NOT_INITIALIZED;

	/* Captured, not run: no lock needed */
	if (stream_is_capturing(query_stream))
		return real(f, gridDimX, gridDimY, gridDimZ,
			blockDimX, blockDimY, blockDimZ, sharedMemBytes, hStream,
			kernelParams, extra);

	continue_with_lock();
	result = real(f, gridDimX, gridDimY, gridDimZ, blockDimX,
		blockDimY, blockDimZ, sharedMemBytes, hStream, kernelParams, extra);
	cuda_driver_check_error(result, CUDA_SYMBOL_STRING(cuLaunchKernel));
	submit_done();

	count_launch();
	return result;
}

CUresult cuLaunchKernel(CUfunction f, unsigned int gridDimX,
	unsigned int gridDimY, unsigned int gridDimZ, unsigned int blockDimX,
	unsigned int blockDimY, unsigned int blockDimZ,
	unsigned int sharedMemBytes, CUstream hStream, void **kernelParams,
	void **extra)
{
	return launch_kernel(real_cuLaunchKernel, f, gridDimX, gridDimY,
		gridDimZ, blockDimX, blockDimY, blockDimZ, sharedMemBytes, hStream,
		kernelParams, extra, hStream);
}

/* Per-thread default stream variant: there, stream 0 is the thread's stream */
CUresult cuLaunchKernel_ptsz(CUfunction f, unsigned int gridDimX,
	unsigned int gridDimY, unsigned int gridDimZ, unsigned int blockDimX,
	unsigned int blockDimY, unsigned int blockDimZ,
	unsigned int sharedMemBytes, CUstream hStream, void **kernelParams,
	void **extra)
{
	return launch_kernel(real_cuLaunchKernel_ptsz, f, gridDimX, gridDimY,
		gridDimZ, blockDimX, blockDimY, blockDimZ, sharedMemBytes, hStream,
		kernelParams, extra, hStream ? hStream : CU_STREAM_PER_THREAD);
}


/*
 * Memory copy functions can affect the resident pages on GPU, so we must
 * block them as well when the client doesn't have the GPU lock.
 */
CUresult cuMemcpy(CUdeviceptr dst, CUdeviceptr src, size_t ByteCount)
{
	CUresult result = CUDA_SUCCESS;


	if (real_cuMemcpy == NULL) return CUDA_ERROR_NOT_INITIALIZED;

	continue_with_lock();

	if (!(bounce_copies && ByteCount >= BOUNCE_MIN && is_host(dst) &&
	      bounce_to_host((void *)dst, src, ByteCount, NULL, 0, out_memcpy, &result)))
		result = real_cuMemcpy(dst, src, ByteCount);
	cuda_driver_check_error(result, CUDA_SYMBOL_STRING(cuMemcpy));
	submit_done();

	return result;
}

CUresult cuMemcpyAsync(CUdeviceptr dst, CUdeviceptr src, size_t ByteCount,
	CUstream hStream)
{
	CUresult result = CUDA_SUCCESS;


	if (real_cuMemcpyAsync == NULL) return CUDA_ERROR_NOT_INITIALIZED;

	continue_with_lock();

	if (!(bounce_copies && ByteCount >= BOUNCE_MIN && is_host(dst) &&
	      bounce_to_host((void *)dst, src, ByteCount, hStream, 0, out_memcpy_async, &result)))
		result = real_cuMemcpyAsync(dst, src, ByteCount, hStream);
	cuda_driver_check_error(result, CUDA_SYMBOL_STRING(cuMemcpyAsync));
	submit_done();

	return result;
}

CUresult cuMemcpyDtoH(void *dstHost, CUdeviceptr srcDevice, size_t ByteCount)
{
	CUresult result = CUDA_SUCCESS;


	/* Return immediately if not initialized */
	if (real_cuMemcpyDtoH == NULL) return CUDA_ERROR_NOT_INITIALIZED;

	continue_with_lock();
	if (!bounce_to_host(dstHost, srcDevice, ByteCount, NULL, 0, out_dtoh, &result))
		result = real_cuMemcpyDtoH(dstHost, srcDevice, ByteCount);
	cuda_driver_check_error(result, CUDA_SYMBOL_STRING(cuMemcpyDtoH));
	submit_done();

	return result;
}

CUresult cuMemcpyDtoHAsync(void* dstHost, CUdeviceptr srcDevice,
	size_t ByteCount, CUstream hStream)
{
	CUresult result = CUDA_SUCCESS;


	/* Return immediately if not initialized */
	if (real_cuMemcpyDtoHAsync == NULL) return CUDA_ERROR_NOT_INITIALIZED;

	continue_with_lock();
	if (!bounce_to_host(dstHost, srcDevice, ByteCount, hStream, 0, out_dtoh_async, &result))
		result = real_cuMemcpyDtoHAsync(dstHost, srcDevice, ByteCount, hStream);
	cuda_driver_check_error(result, CUDA_SYMBOL_STRING(cuMemcpyDtoHAsync));
	submit_done();

	return result;
}

CUresult cuMemcpyHtoD(CUdeviceptr dstDevice, const void* srcHost,
	size_t ByteCount)
{
	CUresult result = CUDA_SUCCESS;


	/* Return immediately if not initialized */
	if (real_cuMemcpyHtoD == NULL) return CUDA_ERROR_NOT_INITIALIZED;

	continue_with_lock();
	result = real_cuMemcpyHtoD(dstDevice, srcHost, ByteCount);
	cuda_driver_check_error(result, CUDA_SYMBOL_STRING(cuMemcpyHtoD));
	submit_done();

	return result;
}

CUresult cuMemcpyHtoDAsync(CUdeviceptr dstDevice, const void* srcHost,
	size_t ByteCount, CUstream hStream)
{
	CUresult result = CUDA_SUCCESS;


	/* Return immediately if not initialized */
	if (real_cuMemcpyHtoDAsync == NULL) return CUDA_ERROR_NOT_INITIALIZED;

	continue_with_lock();
	result = real_cuMemcpyHtoDAsync(dstDevice, srcHost, ByteCount, hStream);
	cuda_driver_check_error(result, CUDA_SYMBOL_STRING(cuMemcpyHtoDAsync));
	submit_done();

	return result;
}

CUresult cuMemcpyDtoD(CUdeviceptr dstDevice, CUdeviceptr srcDevice,
	size_t ByteCount)
{
	CUresult result = CUDA_SUCCESS;


	/* Return immediately if not initialized */
	if (real_cuMemcpyDtoD == NULL) return CUDA_ERROR_NOT_INITIALIZED;

	continue_with_lock();
	result = real_cuMemcpyDtoD(dstDevice, srcDevice, ByteCount);
	cuda_driver_check_error(result, CUDA_SYMBOL_STRING(cuMemcpyDtoD));
	submit_done();

	return result;
}

CUresult cuMemcpyDtoDAsync(CUdeviceptr dstDevice, CUdeviceptr srcDevice,
	size_t ByteCount, CUstream hStream)
{
	CUresult result = CUDA_SUCCESS;


	/* Return immediately if not initialized */
	if (real_cuMemcpyDtoDAsync == NULL) return CUDA_ERROR_NOT_INITIALIZED;

	continue_with_lock();
	result = real_cuMemcpyDtoDAsync(dstDevice, srcDevice, ByteCount, hStream);
	cuda_driver_check_error(result, CUDA_SYMBOL_STRING(cuMemcpyDtoDAsync));
	submit_done();

	return result;
}

/* Per-thread default stream variants of the copies above */

CUresult cuMemcpy_ptds(CUdeviceptr dst, CUdeviceptr src, size_t ByteCount)
{
	CUresult result = CUDA_SUCCESS;

	if (real_cuMemcpy_ptds == NULL) return CUDA_ERROR_NOT_INITIALIZED;

	continue_with_lock();
	if (!(bounce_copies && ByteCount >= BOUNCE_MIN && is_host(dst) &&
	      bounce_to_host((void *)dst, src, ByteCount, NULL, 1, out_memcpy_ptds, &result)))
		result = real_cuMemcpy_ptds(dst, src, ByteCount);
	cuda_driver_check_error(result, "cuMemcpy_ptds");
	submit_done();

	return result;
}

CUresult cuMemcpyAsync_ptsz(CUdeviceptr dst, CUdeviceptr src, size_t ByteCount,
	CUstream hStream)
{
	CUresult result = CUDA_SUCCESS;

	if (real_cuMemcpyAsync_ptsz == NULL) return CUDA_ERROR_NOT_INITIALIZED;

	continue_with_lock();
	if (!(bounce_copies && ByteCount >= BOUNCE_MIN && is_host(dst) &&
	      bounce_to_host((void *)dst, src, ByteCount, hStream, 1, out_memcpy_async_ptsz, &result)))
		result = real_cuMemcpyAsync_ptsz(dst, src, ByteCount, hStream);
	cuda_driver_check_error(result, "cuMemcpyAsync_ptsz");
	submit_done();

	return result;
}

CUresult cuMemcpyDtoH_v2_ptds(void *dstHost, CUdeviceptr srcDevice, size_t ByteCount)
{
	CUresult result = CUDA_SUCCESS;

	if (real_cuMemcpyDtoH_v2_ptds == NULL) return CUDA_ERROR_NOT_INITIALIZED;

	continue_with_lock();
	if (!bounce_to_host(dstHost, srcDevice, ByteCount, NULL, 1, out_dtoh_ptds, &result))
		result = real_cuMemcpyDtoH_v2_ptds(dstHost, srcDevice, ByteCount);
	cuda_driver_check_error(result, "cuMemcpyDtoH_v2_ptds");
	submit_done();

	return result;
}

CUresult cuMemcpyDtoHAsync_v2_ptsz(void *dstHost, CUdeviceptr srcDevice,
	size_t ByteCount, CUstream hStream)
{
	CUresult result = CUDA_SUCCESS;

	if (real_cuMemcpyDtoHAsync_v2_ptsz == NULL) return CUDA_ERROR_NOT_INITIALIZED;

	continue_with_lock();
	if (!bounce_to_host(dstHost, srcDevice, ByteCount, hStream, 1, out_dtoh_async_ptsz, &result))
		result = real_cuMemcpyDtoHAsync_v2_ptsz(dstHost, srcDevice, ByteCount, hStream);
	cuda_driver_check_error(result, "cuMemcpyDtoHAsync_v2_ptsz");
	submit_done();

	return result;
}

CUresult cuMemcpyHtoD_v2_ptds(CUdeviceptr dstDevice, const void *srcHost,
	size_t ByteCount)
{
	CUresult result = CUDA_SUCCESS;

	if (real_cuMemcpyHtoD_v2_ptds == NULL) return CUDA_ERROR_NOT_INITIALIZED;

	continue_with_lock();
	result = real_cuMemcpyHtoD_v2_ptds(dstDevice, srcHost, ByteCount);
	cuda_driver_check_error(result, "cuMemcpyHtoD_v2_ptds");
	submit_done();

	return result;
}

CUresult cuMemcpyHtoDAsync_v2_ptsz(CUdeviceptr dstDevice, const void *srcHost,
	size_t ByteCount, CUstream hStream)
{
	CUresult result = CUDA_SUCCESS;

	if (real_cuMemcpyHtoDAsync_v2_ptsz == NULL) return CUDA_ERROR_NOT_INITIALIZED;

	continue_with_lock();
	result = real_cuMemcpyHtoDAsync_v2_ptsz(dstDevice, srcHost, ByteCount, hStream);
	cuda_driver_check_error(result, "cuMemcpyHtoDAsync_v2_ptsz");
	submit_done();

	return result;
}

CUresult cuMemcpyDtoD_v2_ptds(CUdeviceptr dstDevice, CUdeviceptr srcDevice,
	size_t ByteCount)
{
	CUresult result = CUDA_SUCCESS;

	if (real_cuMemcpyDtoD_v2_ptds == NULL) return CUDA_ERROR_NOT_INITIALIZED;

	continue_with_lock();
	result = real_cuMemcpyDtoD_v2_ptds(dstDevice, srcDevice, ByteCount);
	cuda_driver_check_error(result, "cuMemcpyDtoD_v2_ptds");
	submit_done();

	return result;
}

CUresult cuMemcpyDtoDAsync_v2_ptsz(CUdeviceptr dstDevice, CUdeviceptr srcDevice,
	size_t ByteCount, CUstream hStream)
{
	CUresult result = CUDA_SUCCESS;

	if (real_cuMemcpyDtoDAsync_v2_ptsz == NULL) return CUDA_ERROR_NOT_INITIALIZED;

	continue_with_lock();
	result = real_cuMemcpyDtoDAsync_v2_ptsz(dstDevice, srcDevice, ByteCount, hStream);
	cuda_driver_check_error(result, "cuMemcpyDtoDAsync_v2_ptsz");
	submit_done();

	return result;
}

#define LOCKED_WRAPPER(name, params, args) \
CUresult name params \
{ \
	CUresult result; \
\
	if (real_##name == NULL) return CUDA_ERROR_NOT_INITIALIZED; \
	continue_with_lock(); \
	result = real_##name args; \
	cuda_driver_check_error(result, #name); \
	submit_done(); \
	return result; \
}
#define LOCKED_WRAPPERS(name, suffix, params, args) \
	LOCKED_WRAPPER(name, params, args) LOCKED_WRAPPER(name##suffix, params, args)
LOCKED_FUNCTIONS(LOCKED_WRAPPERS)

static CUresult launch_ex(cuLaunchKernelEx_func real, const CUlaunchConfig *config,
	CUfunction f, void **kernelParams, void **extra, CUstream query_stream)
{
	CUresult result;

	if (real == NULL) return CUDA_ERROR_NOT_INITIALIZED;

	if (stream_is_capturing(query_stream))
		return real(config, f, kernelParams, extra);

	continue_with_lock();
	result = real(config, f, kernelParams, extra);
	cuda_driver_check_error(result, "cuLaunchKernelEx");
	submit_done();
	count_launch();
	return result;
}

CUresult cuLaunchKernelEx(const CUlaunchConfig *config, CUfunction f,
	void **kernelParams, void **extra)
{
	return launch_ex(real_cuLaunchKernelEx, config, f, kernelParams, extra,
		config ? config->hStream : NULL);
}

CUresult cuLaunchKernelEx_ptsz(const CUlaunchConfig *config, CUfunction f,
	void **kernelParams, void **extra)
{
	CUstream stream = config ? config->hStream : NULL;

	return launch_ex(real_cuLaunchKernelEx_ptsz, config, f, kernelParams,
		extra, stream ? stream : CU_STREAM_PER_THREAD);
}

static CUresult launch_cooperative(cuLaunchCooperativeKernel_func real,
	CUfunction f, unsigned int gridDimX, unsigned int gridDimY,
	unsigned int gridDimZ, unsigned int blockDimX, unsigned int blockDimY,
	unsigned int blockDimZ, unsigned int sharedMemBytes, CUstream hStream,
	void **kernelParams, CUstream query_stream)
{
	CUresult result;

	if (real == NULL) return CUDA_ERROR_NOT_INITIALIZED;

	if (stream_is_capturing(query_stream))
		return real(f, gridDimX, gridDimY, gridDimZ, blockDimX,
			blockDimY, blockDimZ, sharedMemBytes, hStream,
			kernelParams);

	continue_with_lock();
	result = real(f, gridDimX, gridDimY, gridDimZ, blockDimX, blockDimY,
		blockDimZ, sharedMemBytes, hStream, kernelParams);
	cuda_driver_check_error(result, "cuLaunchCooperativeKernel");
	submit_done();
	count_launch();
	return result;
}

CUresult cuLaunchCooperativeKernel(CUfunction f, unsigned int gridDimX,
	unsigned int gridDimY, unsigned int gridDimZ, unsigned int blockDimX,
	unsigned int blockDimY, unsigned int blockDimZ,
	unsigned int sharedMemBytes, CUstream hStream, void **kernelParams)
{
	return launch_cooperative(real_cuLaunchCooperativeKernel, f, gridDimX,
		gridDimY, gridDimZ, blockDimX, blockDimY, blockDimZ,
		sharedMemBytes, hStream, kernelParams, hStream);
}

CUresult cuLaunchCooperativeKernel_ptsz(CUfunction f, unsigned int gridDimX,
	unsigned int gridDimY, unsigned int gridDimZ, unsigned int blockDimX,
	unsigned int blockDimY, unsigned int blockDimZ,
	unsigned int sharedMemBytes, CUstream hStream, void **kernelParams)
{
	return launch_cooperative(real_cuLaunchCooperativeKernel_ptsz, f,
		gridDimX, gridDimY, gridDimZ, blockDimX, blockDimY, blockDimZ,
		sharedMemBytes, hStream, kernelParams,
		hStream ? hStream : CU_STREAM_PER_THREAD);
}

/*
 * A sync can return before a graph's copies from managed memory to the host
 * have landed (NVIDIA driver bug). Work queued after the graph on its stream
 * makes the sync wait for them: a 1-byte memset, or a host function if there
 * is no context id or memory for the memset.
 */
#define FENCE_CTXS 64

static pthread_mutex_t fence_mutex = PTHREAD_MUTEX_INITIALIZER;
static struct { unsigned long long ctx_id; CUdeviceptr buf; } fences[FENCE_CTXS];
static int fence_next;

static void fence_noop(void *data)
{
	(void)data;
}

/* A byte of device memory in the current context, or 0. */
static CUdeviceptr fence_buf(void)
{
	unsigned long long id;
	CUdeviceptr buf = 0;
	CUcontext ctx;
	int i;

	if (real_cuCtxGetId == NULL || real_cuMemAlloc == NULL ||
	    real_cuCtxGetCurrent(&ctx) != CUDA_SUCCESS || ctx == NULL ||
	    real_cuCtxGetId(ctx, &id) != CUDA_SUCCESS)
		return 0;
	true_or_exit(pthread_mutex_lock(&fence_mutex) == 0);
	for (i = 0; i < FENCE_CTXS && buf == 0; i++)
		if (fences[i].ctx_id == id)
			buf = fences[i].buf;
	/*
	 * Allocating during a capture breaks it. Ids aren't reused; an evicted
	 * context that still exists keeps its byte.
	 */
	if (buf == 0 && pthread_mutex_trylock(&capture_mutex) == 0) {
		if (active_captures == 0 && real_cuMemAlloc(&buf, 1) == CUDA_SUCCESS) {
			fences[fence_next].ctx_id = id;
			fences[fence_next].buf = buf;
			fence_next = (fence_next + 1) % FENCE_CTXS;
		}
		true_or_exit(pthread_mutex_unlock(&capture_mutex) == 0);
	}
	true_or_exit(pthread_mutex_unlock(&fence_mutex) == 0);
	return buf;
}

static void fence_graph(CUstream hStream, int ptsz)
{
	CUdeviceptr buf = fence_buf();
	cuLaunchHostFunc_func hostfunc = ptsz ? real_cuLaunchHostFunc_ptsz : real_cuLaunchHostFunc;
	CUresult result = CUDA_ERROR_NOT_INITIALIZED;

	if (buf != 0)
		result = ptsz ? real_cuMemsetD8Async_ptsz(buf, 0, 1, hStream) :
				real_cuMemsetD8Async(buf, 0, 1, hStream);
	if (result != CUDA_SUCCESS && hostfunc != NULL)
		result = hostfunc(hStream, fence_noop, NULL);
	if (result != CUDA_SUCCESS)
		log_debug("No fence after a graph launch: error %d", result);
}

static CUresult launch_graph(cuGraphLaunch_func real, CUgraphExec hGraphExec,
	CUstream hStream, CUstream query_stream, int ptsz)
{
	CUresult result;

	if (real == NULL) return CUDA_ERROR_NOT_INITIALIZED;

	if (stream_is_capturing(query_stream))
		return real(hGraphExec, hStream);

	continue_with_lock();
	result = real(hGraphExec, hStream);
	cuda_driver_check_error(result, "cuGraphLaunch");
	if (result == CUDA_SUCCESS)
		fence_graph(hStream, ptsz);
	submit_done();
	count_launch();
	return result;
}

CUresult cuGraphLaunch(CUgraphExec hGraphExec, CUstream hStream)
{
	return launch_graph(real_cuGraphLaunch, hGraphExec, hStream, hStream, 0);
}

CUresult cuGraphLaunch_ptsz(CUgraphExec hGraphExec, CUstream hStream)
{
	return launch_graph(real_cuGraphLaunch_ptsz, hGraphExec, hStream,
		hStream ? hStream : CU_STREAM_PER_THREAD, 1);
}

static void capture_begun(CUresult result)
{
	if (result == CUDA_SUCCESS)
		__atomic_add_fetch(&active_captures, 1, __ATOMIC_RELEASE);
	true_or_exit(pthread_mutex_unlock(&capture_mutex) == 0);
}

CUresult cuStreamBeginCapture(CUstream hStream)
{
	CUresult result;

	if (real_cuStreamBeginCapture == NULL) return CUDA_ERROR_NOT_INITIALIZED;
	true_or_exit(pthread_mutex_lock(&capture_mutex) == 0);
	result = real_cuStreamBeginCapture(hStream);
	capture_begun(result);
	return result;
}

CUresult cuStreamBeginCapture_ptsz(CUstream hStream)
{
	CUresult result;

	if (real_cuStreamBeginCapture_ptsz == NULL) return CUDA_ERROR_NOT_INITIALIZED;
	true_or_exit(pthread_mutex_lock(&capture_mutex) == 0);
	result = real_cuStreamBeginCapture_ptsz(hStream);
	capture_begun(result);
	return result;
}

CUresult cuStreamBeginCapture_v2(CUstream hStream, CUstreamCaptureMode mode)
{
	CUresult result;

	if (real_cuStreamBeginCapture_v2 == NULL) return CUDA_ERROR_NOT_INITIALIZED;
	true_or_exit(pthread_mutex_lock(&capture_mutex) == 0);
	result = real_cuStreamBeginCapture_v2(hStream, mode);
	capture_begun(result);
	return result;
}

CUresult cuStreamBeginCapture_v2_ptsz(CUstream hStream, CUstreamCaptureMode mode)
{
	CUresult result;

	if (real_cuStreamBeginCapture_v2_ptsz == NULL) return CUDA_ERROR_NOT_INITIALIZED;
	true_or_exit(pthread_mutex_lock(&capture_mutex) == 0);
	result = real_cuStreamBeginCapture_v2_ptsz(hStream, mode);
	capture_begun(result);
	return result;
}

CUresult cuStreamBeginCaptureToGraph(CUstream hStream, CUgraph hGraph,
	const CUgraphNode *dependencies, const CUgraphEdgeData *dependencyData,
	size_t numDependencies, CUstreamCaptureMode mode)
{
	CUresult result;

	if (real_cuStreamBeginCaptureToGraph == NULL) return CUDA_ERROR_NOT_INITIALIZED;
	true_or_exit(pthread_mutex_lock(&capture_mutex) == 0);
	result = real_cuStreamBeginCaptureToGraph(hStream, hGraph, dependencies,
		dependencyData, numDependencies, mode);
	capture_begun(result);
	return result;
}

CUresult cuStreamBeginCaptureToGraph_ptsz(CUstream hStream, CUgraph hGraph,
	const CUgraphNode *dependencies, const CUgraphEdgeData *dependencyData,
	size_t numDependencies, CUstreamCaptureMode mode)
{
	CUresult result;

	if (real_cuStreamBeginCaptureToGraph_ptsz == NULL) return CUDA_ERROR_NOT_INITIALIZED;
	true_or_exit(pthread_mutex_lock(&capture_mutex) == 0);
	result = real_cuStreamBeginCaptureToGraph_ptsz(hStream, hGraph,
		dependencies, dependencyData, numDependencies, mode);
	capture_begun(result);
	return result;
}

static CUresult end_capture(cuStreamEndCapture_func real, CUstream hStream,
	CUgraph *phGraph, CUstream query_stream)
{
	CUstreamCaptureStatus before, after;
	CUresult result;
	int ended;

	if (real == NULL) return CUDA_ERROR_NOT_INITIALIZED;
	true_or_exit(pthread_mutex_lock(&capture_mutex) == 0);
	if (real_cuStreamIsCapturing == NULL) {
		result = real(hStream, phGraph);
		ended = (result == CUDA_SUCCESS ||
			 result == CUDA_ERROR_STREAM_CAPTURE_INVALIDATED);
	} else {
		if (real_cuStreamIsCapturing(query_stream, &before) != CUDA_SUCCESS)
			before = CU_STREAM_CAPTURE_STATUS_NONE;
		result = real(hStream, phGraph);
		/* E.g. ending from a joined stream fails and leaves it open */
		if (real_cuStreamIsCapturing(query_stream, &after) != CUDA_SUCCESS)
			after = CU_STREAM_CAPTURE_STATUS_NONE;
		ended = before != CU_STREAM_CAPTURE_STATUS_NONE &&
			after == CU_STREAM_CAPTURE_STATUS_NONE;
	}
	if (ended && active_captures > 0) {
		__atomic_sub_fetch(&active_captures, 1, __ATOMIC_RELEASE);
		true_or_exit(pthread_cond_broadcast(&capture_cv) == 0);
	}
	true_or_exit(pthread_mutex_unlock(&capture_mutex) == 0);
	return result;
}

CUresult cuStreamEndCapture(CUstream hStream, CUgraph *phGraph)
{
	return end_capture(real_cuStreamEndCapture, hStream, phGraph, hStream);
}

CUresult cuStreamEndCapture_ptsz(CUstream hStream, CUgraph *phGraph)
{
	return end_capture(real_cuStreamEndCapture_ptsz, hStream, phGraph,
		hStream ? hStream : CU_STREAM_PER_THREAD);
}

/* Our version of a launch, graph or capture function, by exact name. */
static void *get_variant_hook(const char *symbol)
{
	static const struct { const char *name; void *hook; } hooks[] = {
		{"cuLaunchKernel_ptsz", (void *)cuLaunchKernel_ptsz},
		{"cuMemcpy_ptds", (void *)cuMemcpy_ptds},
		{"cuMemcpyAsync_ptsz", (void *)cuMemcpyAsync_ptsz},
		{"cuMemcpyDtoH_v2_ptds", (void *)cuMemcpyDtoH_v2_ptds},
		{"cuMemcpyDtoHAsync_v2_ptsz", (void *)cuMemcpyDtoHAsync_v2_ptsz},
		{"cuMemcpyHtoD_v2_ptds", (void *)cuMemcpyHtoD_v2_ptds},
		{"cuMemcpyHtoDAsync_v2_ptsz", (void *)cuMemcpyHtoDAsync_v2_ptsz},
		{"cuMemcpyDtoD_v2_ptds", (void *)cuMemcpyDtoD_v2_ptds},
		{"cuMemcpyDtoDAsync_v2_ptsz", (void *)cuMemcpyDtoDAsync_v2_ptsz},
#define LOCKED_NAME(name) {#name, (void *)name},
#define LOCKED_NAMES(name, suffix, params, args) LOCKED_NAME(name) LOCKED_NAME(name##suffix)
		LOCKED_FUNCTIONS(LOCKED_NAMES)
		{"cuCtxDestroy_v2", (void *)cuCtxDestroy_v2},
		{"cuDevicePrimaryCtxRelease_v2", (void *)cuDevicePrimaryCtxRelease_v2},
		{"cuDevicePrimaryCtxReset_v2", (void *)cuDevicePrimaryCtxReset_v2},
		{"cuLaunchKernelEx", (void *)cuLaunchKernelEx},
		{"cuLaunchKernelEx_ptsz", (void *)cuLaunchKernelEx_ptsz},
		{"cuLaunchCooperativeKernel", (void *)cuLaunchCooperativeKernel},
		{"cuLaunchCooperativeKernel_ptsz", (void *)cuLaunchCooperativeKernel_ptsz},
		{"cuGraphLaunch", (void *)cuGraphLaunch},
		{"cuGraphLaunch_ptsz", (void *)cuGraphLaunch_ptsz},
		{"cuStreamBeginCapture", (void *)cuStreamBeginCapture},
		{"cuStreamBeginCapture_ptsz", (void *)cuStreamBeginCapture_ptsz},
		{"cuStreamBeginCapture_v2", (void *)cuStreamBeginCapture_v2},
		{"cuStreamBeginCapture_v2_ptsz", (void *)cuStreamBeginCapture_v2_ptsz},
		{"cuStreamBeginCaptureToGraph", (void *)cuStreamBeginCaptureToGraph},
		{"cuStreamBeginCaptureToGraph_ptsz", (void *)cuStreamBeginCaptureToGraph_ptsz},
		{"cuStreamEndCapture", (void *)cuStreamEndCapture},
		{"cuStreamEndCapture_ptsz", (void *)cuStreamEndCapture_ptsz},
	};

	for (size_t i = 0; i < sizeof(hooks) / sizeof(hooks[0]); i++)
		if (strcmp(symbol, hooks[i].name) == 0)
			return hooks[i].hook;
	return NULL;
}

/*
 * Our legacy default stream version of a launch or copy function, by the name
 * cuGetProcAddress() is asked for. Used if the driver's choice is unknown.
 */
static void *get_legacy_hook(const char *symbol)
{
	static const struct { const char *name; void *hook; } hooks[] = {
		{"cuLaunchKernel", (void *)cuLaunchKernel},
		{"cuMemcpy", (void *)cuMemcpy},
		{"cuMemcpyAsync", (void *)cuMemcpyAsync},
		{"cuMemcpyDtoH", (void *)cuMemcpyDtoH},
		{"cuMemcpyDtoHAsync", (void *)cuMemcpyDtoHAsync},
		{"cuMemcpyHtoD", (void *)cuMemcpyHtoD},
		{"cuMemcpyHtoDAsync", (void *)cuMemcpyHtoDAsync},
		{"cuMemcpyDtoD", (void *)cuMemcpyDtoD},
		{"cuMemcpyDtoDAsync", (void *)cuMemcpyDtoDAsync},
	};

	for (size_t i = 0; i < sizeof(hooks) / sizeof(hooks[0]); i++)
		if (strcmp(symbol, hooks[i].name) == 0)
			return hooks[i].hook;
	return NULL;
}

/* Our version of what cuGetProcAddress() returned for symbol. */
static void *hook_proc(const char *symbol, void *fn, CUresult *result)
{
	void *legacy = get_legacy_hook(symbol);

	if (*result != CUDA_SUCCESS) {
		if (legacy == NULL)
			return fn;
		*result = CUDA_SUCCESS;
		return legacy;
	}
	return hook_for_real(symbol, fn);
}

/*
 * cuGetProcAddress() picks the variant (_v2, _ptsz) from the version and
 * flags. Map the real function it returned to our wrapper of that variant.
 */
static void *hook_for_real(const char *symbol, void *fn)
{
	const struct { void *real; void *hook; } hooks[] = {
		{(void *)real_cuLaunchKernel, (void *)cuLaunchKernel},
		{(void *)real_cuMemcpy, (void *)cuMemcpy},
		{(void *)real_cuMemcpyAsync, (void *)cuMemcpyAsync},
		{(void *)real_cuMemcpyDtoH, (void *)cuMemcpyDtoH},
		{(void *)real_cuMemcpyDtoHAsync, (void *)cuMemcpyDtoHAsync},
		{(void *)real_cuMemcpyHtoD, (void *)cuMemcpyHtoD},
		{(void *)real_cuMemcpyHtoDAsync, (void *)cuMemcpyHtoDAsync},
		{(void *)real_cuMemcpyDtoD, (void *)cuMemcpyDtoD},
		{(void *)real_cuMemcpyDtoDAsync, (void *)cuMemcpyDtoDAsync},
		{(void *)real_cuLaunchKernel_ptsz, (void *)cuLaunchKernel_ptsz},
		{(void *)real_cuMemcpy_ptds, (void *)cuMemcpy_ptds},
		{(void *)real_cuMemcpyAsync_ptsz, (void *)cuMemcpyAsync_ptsz},
		{(void *)real_cuMemcpyDtoH_v2_ptds, (void *)cuMemcpyDtoH_v2_ptds},
		{(void *)real_cuMemcpyDtoHAsync_v2_ptsz, (void *)cuMemcpyDtoHAsync_v2_ptsz},
		{(void *)real_cuMemcpyHtoD_v2_ptds, (void *)cuMemcpyHtoD_v2_ptds},
		{(void *)real_cuMemcpyHtoDAsync_v2_ptsz, (void *)cuMemcpyHtoDAsync_v2_ptsz},
		{(void *)real_cuMemcpyDtoD_v2_ptds, (void *)cuMemcpyDtoD_v2_ptds},
		{(void *)real_cuMemcpyDtoDAsync_v2_ptsz, (void *)cuMemcpyDtoDAsync_v2_ptsz},
#define LOCKED_PTR(name) {(void *)real_##name, (void *)name},
#define LOCKED_PTRS(name, suffix, params, args) LOCKED_PTR(name) LOCKED_PTR(name##suffix)
		LOCKED_FUNCTIONS(LOCKED_PTRS)
		{(void *)real_cuCtxDestroy_v2, (void *)cuCtxDestroy_v2},
		{(void *)real_cuDevicePrimaryCtxRelease_v2, (void *)cuDevicePrimaryCtxRelease_v2},
		{(void *)real_cuDevicePrimaryCtxReset_v2, (void *)cuDevicePrimaryCtxReset_v2},
		{(void *)real_cuLaunchKernelEx, (void *)cuLaunchKernelEx},
		{(void *)real_cuLaunchKernelEx_ptsz, (void *)cuLaunchKernelEx_ptsz},
		{(void *)real_cuLaunchCooperativeKernel, (void *)cuLaunchCooperativeKernel},
		{(void *)real_cuLaunchCooperativeKernel_ptsz, (void *)cuLaunchCooperativeKernel_ptsz},
		{(void *)real_cuGraphLaunch, (void *)cuGraphLaunch},
		{(void *)real_cuGraphLaunch_ptsz, (void *)cuGraphLaunch_ptsz},
		{(void *)real_cuStreamBeginCapture, (void *)cuStreamBeginCapture},
		{(void *)real_cuStreamBeginCapture_ptsz, (void *)cuStreamBeginCapture_ptsz},
		{(void *)real_cuStreamBeginCapture_v2, (void *)cuStreamBeginCapture_v2},
		{(void *)real_cuStreamBeginCapture_v2_ptsz, (void *)cuStreamBeginCapture_v2_ptsz},
		{(void *)real_cuStreamBeginCaptureToGraph, (void *)cuStreamBeginCaptureToGraph},
		{(void *)real_cuStreamBeginCaptureToGraph_ptsz, (void *)cuStreamBeginCaptureToGraph_ptsz},
		{(void *)real_cuStreamEndCapture, (void *)cuStreamEndCapture},
		{(void *)real_cuStreamEndCapture_ptsz, (void *)cuStreamEndCapture_ptsz},
	};

	for (size_t i = 0; i < sizeof(hooks) / sizeof(hooks[0]); i++)
		if (fn != NULL && fn == hooks[i].real)
			return hooks[i].hook;
	if (get_legacy_hook(symbol) != NULL) {
		log_debug("Unknown %s, using the legacy default stream", symbol);
		return get_legacy_hook(symbol);
	}
	if (fn != NULL && get_variant_hook(symbol) != NULL)
		log_warn("Can't hook %s, its work may break or bypass nvshare",
			 symbol);
	return fn;
}


__asm__(".symver dlsym_225, dlsym@@GLIBC_2.2.5");
__asm__(".symver dlsym_234, dlsym@GLIBC_2.34");

