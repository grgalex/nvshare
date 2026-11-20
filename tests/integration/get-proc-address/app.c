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
 * usage: app v1|v2 VERSION SYMBOL
 *
 * Gets cuGetProcAddress for VERSION through cuGetProcAddress() or
 * cuGetProcAddress_v2(), like the CUDA runtime does, and looks up SYMBOL with
 * it: with 5 arguments from CUDA 12.0 on, 4 before. Prints what the lookup
 * returned, and calls what it found.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef int (*get_proc_v1)(const char *, void **, int, unsigned long long);
typedef int (*get_proc_v2)(const char *, void **, int, unsigned long long, int *);
typedef int (*any_func)(long, long, long, long, long, long, long, long, long,
			long, long);

int cuInit(unsigned int flags);
int cuGetProcAddress(const char *symbol, void **pfn, int version,
		     unsigned long long flags);
int cuGetProcAddress_v2(const char *symbol, void **pfn, int version,
			unsigned long long flags, int *status);
const char *fake_last_call(void);

int main(int argc, char *argv[])
{
	void *getter = NULL, *untouched = (void *)1, *fn = untouched;
	int version, status = 77, ret;

	if (argc != 4 || cuInit(0) != 0)
		return 1;
	version = atoi(argv[2]);
	if (strcmp(argv[1], "v1") == 0)
		ret = cuGetProcAddress("cuGetProcAddress", &getter, version, 0);
	else
		ret = cuGetProcAddress_v2("cuGetProcAddress", &getter, version, 0, NULL);
	if (ret != 0 || getter == NULL)
		return 2;

	if (version >= 12000)
		ret = ((get_proc_v2)getter)(argv[3], &fn, version, 0, &status);
	else
		ret = ((get_proc_v1)getter)(argv[3], &fn, version, 0);
	printf("returned %d status %d function %s\n", ret, status,
	       fn == untouched ? "untouched" : fn == NULL ? "NULL" : "found");
	if (fn != untouched && fn != NULL) {
		((any_func)fn)(0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0);
		printf("called %s\n", fake_last_call());
	}
	return 0;
}
