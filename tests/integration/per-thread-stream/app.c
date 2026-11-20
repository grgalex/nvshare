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
 * usage: app procaddress NAME FLAGS | app dlsym NAME
 *
 * Gets NAME through cuGetProcAddress_v2() (with FLAGS) or dlsym(), calls it
 * once and prints which variant of the fake driver ran, or that there was no
 * function. Prints the status cuGetProcAddress_v2() reported.
 */

#define _GNU_SOURCE
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef int (*any_func)(long, long, long, long, long, long, long, long, long,
			long, long);

int cuInit(unsigned int flags);
int cuGetProcAddress_v2(const char *symbol, void **pfn, int version,
			unsigned long long flags, int *status);
const char *fake_last_call(void);

int main(int argc, char *argv[])
{
	void *fn = NULL;
	int status = -1;
	int ret;

	if (argc < 3 || cuInit(0) != 0)
		return 1;
	if (strcmp(argv[1], "procaddress") == 0) {
		ret = cuGetProcAddress_v2(argv[2], &fn, 12080,
					  argc > 3 ? strtoull(argv[3], NULL, 0) : 0,
					  &status);
		printf("status %d\n", status);
		if (ret != 0)
			return 2;
	} else {
		fn = dlsym(dlopen("libcuda.so.1", RTLD_LAZY | RTLD_NOLOAD), argv[2]);
	}
	if (fn == NULL) {
		printf("no function\n");
		return 0;
	}
	ret = ((any_func)fn)(0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0);
	printf("called %s\n", fake_last_call());
	return ret;
}
