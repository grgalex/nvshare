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
 * usage: app hold SECONDS | app wait | app loop SECONDS
 *
 * hold: get the GPU lock, print "holding", then do nothing for SECONDS.
 * wait: get the GPU lock and print "got lock".
 * loop: launch a kernel every 200 ms for SECONDS, then print "done".
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

int cuInit(unsigned int flags);
int cuLaunchKernel(void);

int main(int argc, char *argv[])
{
	int secs = argc > 2 ? atoi(argv[2]) : 0;
	time_t end;

	if (argc < 2 || cuInit(0) != 0)
		return 1;
	if (strcmp(argv[1], "loop") == 0) {
		end = time(NULL) + secs;
		while (time(NULL) < end) {
			cuLaunchKernel();
			usleep(200000);
		}
		printf("done\n");
		return 0;
	}
	cuLaunchKernel();
	if (strcmp(argv[1], "hold") == 0) {
		printf("holding\n");
		fflush(stdout);
		sleep(secs);
	} else {
		printf("got lock\n");
	}
	return 0;
}
