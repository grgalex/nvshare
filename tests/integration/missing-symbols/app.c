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
 * usage: app dlsym SYMBOL... | app procaddress SYMBOL [LOOKUP]
 *
 * dlsym: looks up each SYMBOL in libcuda before any CUDA call, like the CUDA
 * runtime does, and prints which library the result is in, and for NULL
 * whether dlerror() reports it. Calls
 * cuLaunchKernel if it's among them.
 * procaddress: gets SYMBOL with cuGetProcAddress(); if it's a cuGetProcAddress,
 * looks up LOOKUP with it.
 */

#define _GNU_SOURCE
#include <dlfcn.h>
#include <stdio.h>
#include <string.h>

typedef int (*get_proc_v1)(const char *, void **, int, unsigned long long);
typedef int (*any_func)(long, long, long, long, long, long, long, long, long,
			long, long);

int cuInit(unsigned int flags);
int cuGetProcAddress(const char *symbol, void **pfn, int version,
		     unsigned long long flags);
const char *fake_last_call(void);

static const char *where(void *fn)
{
	Dl_info info;

	if (fn == NULL)
		return "NULL";
	if (dladdr(fn, &info) == 0 || info.dli_fname == NULL)
		return "unknown";
	return strstr(info.dli_fname, "libnvshare") ? "libnvshare" : "libcuda";
}

int main(int argc, char *argv[])
{
	void *untouched = (void *)1, *fn = untouched, *launch = NULL;
	void *cuda = dlopen("libcuda.so.1", RTLD_LAZY);
	int ret;

	if (argc < 3 || cuda == NULL)
		return 1;
	if (strcmp(argv[1], "dlsym") == 0) {
		for (int i = 2; i < argc; i++) {
			dlerror();
			fn = dlsym(cuda, argv[i]);
			printf("%s %s%s\n", argv[i], where(fn),
			       fn == NULL && dlerror() != NULL ? " dlerror" : "");
			if (strcmp(argv[i], "cuLaunchKernel") == 0)
				launch = fn;
		}
		if (launch != NULL) {
			if (cuInit(0) != 0)
				return 2;
			((any_func)launch)(0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0);
			printf("called %s\n", fake_last_call());
		}
		return 0;
	}

	if (cuInit(0) != 0)
		return 2;
	ret = cuGetProcAddress(argv[2], &fn, 12080, 0);
	printf("returned %d function %s\n", ret,
	       fn == untouched ? "untouched" : where(fn));
	if (ret == 0 && argc > 3) {
		void *getter = fn;

		fn = untouched;
		ret = ((get_proc_v1)getter)(argv[3], &fn, 12080, 0);
		printf("%s: returned %d function %s\n", argv[3], ret,
		       fn == untouched ? "untouched" : where(fn));
	}
	return 0;
}
