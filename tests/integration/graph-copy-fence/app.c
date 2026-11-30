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
 * Test app: graph launches in the cases graph-copy-fence checks. Prints
 * "case NAME" before each.
 */

#include <stdio.h>

int cuInit(unsigned int flags);
int cuGraphLaunch(void *exec, void *stream);
int cuGraphLaunch_ptsz(void *exec, void *stream);
int cuStreamBeginCapture_v2(void *stream, int mode);
int cuStreamEndCapture(void *stream, void **graph);
void fake_set_ctx(unsigned long c);

static void launch(const char *name, int ptsz, void *exec, void *stream)
{
	printf("case %s\n", name);
	fflush(stdout);
	if (ptsz)
		cuGraphLaunch_ptsz(exec, stream);
	else
		cuGraphLaunch(exec, stream);
	fflush(stdout);
}

int main(void)
{
	void *g;

	setvbuf(stdout, NULL, _IOLBF, 0);
	if (cuInit(0) != 0)
		return 1;
	launch("first", 0, (void *)0x1, (void *)0x100);
	launch("again", 0, (void *)0x1, (void *)0x200);
	fake_set_ctx(2);
	launch("other-ctx", 0, (void *)0x1, (void *)0x300);
	fake_set_ctx(1);
	launch("ptsz", 1, (void *)0x1, NULL);
	launch("failed", 0, (void *)0xbad, (void *)0x100);
	cuStreamBeginCapture_v2((void *)0x400, 0);
	launch("capturing", 0, (void *)0x1, (void *)0x400);
	cuStreamEndCapture((void *)0x400, &g);
	launch("after-capture", 0, (void *)0x1, (void *)0x400);
	/* Another stream's capture is open: no allocation, it would break it */
	cuStreamBeginCapture_v2((void *)0x500, 0);
	fake_set_ctx(3);
	launch("new-ctx-during-capture", 0, (void *)0x1, (void *)0x600);
	cuStreamEndCapture((void *)0x500, &g);
	launch("new-ctx-after-capture", 0, (void *)0x1, (void *)0x600);
	printf("case end\n");
	return 0;
}
