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
 * Test app: initializes CUDA and prints "initialized", then "done".
 *
 * With "locked-exit", it holds a lock while initializing and has an exit
 * handler that takes it, like Python's GIL and libtorch's: an exit() from
 * another thread during initialization would hang.
 */

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

int cuInit(unsigned int flags);

static pthread_mutex_t gil = PTHREAD_MUTEX_INITIALIZER;

static void take_gil(void)
{
	pthread_mutex_lock(&gil);
	printf("exit handler ran\n");
}

int main(int argc, char *argv[])
{
	int locked = argc > 1 && strcmp(argv[1], "locked-exit") == 0;

	setvbuf(stdout, NULL, _IOLBF, 0);
	if (locked) {
		atexit(take_gil);
		pthread_mutex_lock(&gil);
	}
	if (cuInit(0) != 0)
		return 1;
	printf("initialized\n");
	if (locked)
		pthread_mutex_unlock(&gil);
	sleep(1);
	printf("done\n");
	return 0;
}
