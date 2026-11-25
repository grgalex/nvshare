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
 */

#ifndef _NVSHARE_CLIENT_H
#define _NVSHARE_CLIENT_H

#include <pthread.h>

extern void continue_with_lock(void);
extern void submit_done(void);
extern pthread_mutex_t capture_mutex;
extern pthread_cond_t capture_cv;
extern int active_captures;
extern void initialize_client(void);

#endif /* _NVSHARE_CLIENT_H */

