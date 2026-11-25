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
 * The nvshare client. It implements the nvshare-related logic/threads
 * that we inject into a CUDA application and which manages the interactions
 * with the nvshare scheduler on behalf of the application.
 */


#include <stdio.h>
#include <unistd.h>
#include <stdlib.h>
#include <signal.h>
#include <pthread.h>
#include <inttypes.h>
#include <sys/stat.h>
#include <semaphore.h>
#include <errno.h>

#include "comm.h"
#include "common.h"
#include "client.h"
#include "version.h"
#include "cuda_defs.h"

void *client_fn(void *arg __attribute__((unused)));
void *release_early_fn(void *arg __attribute__((unused)));

pthread_t client_tid;
pthread_t release_early_thread_tid;
pthread_mutex_t global_mutex;
pthread_cond_t own_lock_cv;
static pthread_cond_t release_early_cv;
sem_t got_initial_sched_status;
struct message req_lock_msg = {0};
CUcontext cuda_ctx;
int rsock;
int scheduler_on;
int own_lock;
int need_lock;
uint64_t nvshare_client_id;
char nvscheduler_socket_path[NVSHARE_SOCK_PATH_MAX];

/*
 * Early release: give the lock back once we've submitted nothing for
 * idle_ns and our work on the GPU has finished.
 */
#define ENV_NVSHARE_EARLY_RELEASE_SECONDS "NVSHARE_EARLY_RELEASE_SECONDS"
#define BUSY_SYNC_NS 10000000ULL /* A sync this long waited for our work */
static uint64_t idle_ns = 5000000000ULL;
static int inflight;		/* Submissions past the lock, not done yet */
static uint64_t submit_gen;	/* Submissions past the lock, ever */
static uint64_t last_submit_ns;

static uint64_t now_ns(void)
{
	struct timespec ts;

	true_or_exit(clock_gettime(CLOCK_MONOTONIC, &ts) == 0);
	return (uint64_t)ts.tv_sec * 1000000000ULL + (uint64_t)ts.tv_nsec;
}


static void cuda_sync_context(void) {
	CUresult cu_err = CUDA_SUCCESS;

	pending_kernel_window = 1;
	cu_err = real_cuCtxSetCurrent(cuda_ctx);
	cuda_driver_check_error(cu_err, CUDA_SYMBOL_STRING(cuCtxSetCurrent));
	cu_err = real_cuCtxSynchronize();
	cuda_driver_check_error(cu_err, CUDA_SYMBOL_STRING(cuCtxSynchronize));
}


/*
 * Only returns if the client has the GPU lock or if the scheduler is off.
 */
void continue_with_lock(void)
{
	CUresult cu_err = CUDA_SUCCESS;
	static int cuda_ctx_ok = 0;

	true_or_exit(pthread_mutex_lock(&global_mutex) == 0);
	if (cuda_ctx_ok == 0) {
		cu_err = real_cuCtxGetCurrent(&cuda_ctx);
		cuda_driver_check_error(cu_err,
				        CUDA_SYMBOL_STRING(cuCtxGetCurrent));
		if (cu_err != CUDA_SUCCESS) {
			log_fatal("Can't get app's CUDA context!");
		}
		cuda_ctx_ok = 1;
	}
	while (own_lock == 0) {
		/*
		 * The application may comprise multiple threads. We must
		 * request the lock only once on behalf of the whole app.
		 */
		if (need_lock == 0) {
			need_lock = 1;
			true_or_exit(write_whole(rsock, &req_lock_msg, sizeof(req_lock_msg)) == sizeof(req_lock_msg));
		}

		true_or_exit(pthread_cond_wait(&own_lock_cv, &global_mutex) == 0);
	}

	__atomic_add_fetch(&inflight, 1, __ATOMIC_SEQ_CST);
	submit_gen++;

	true_or_exit(pthread_mutex_unlock(&global_mutex) == 0);
}

/* Called once the work that continue_with_lock() let through is submitted. */
void submit_done(void)
{
	__atomic_store_n(&last_submit_ns, now_ns(), __ATOMIC_SEQ_CST);
	__atomic_sub_fetch(&inflight, 1, __ATOMIC_SEQ_CST);
}


/* We use the HOSTNAME environment variable to read the Kubernetes pod name,
 * when we are running on Kubernetes.
 *
 * Only called if we've detected that we're actually running on Kubernetes.
 */
static void read_pod_name(char *pod_name, size_t size)
{
	char *env_hostname = "HOSTNAME";
	char *value;


	value = getenv(env_hostname);
	if (value != NULL) {
		if (strlcpy(pod_name, value, size) >= size)
			log_warn("Pod name is longer than %zu"
				 " characters. Truncating it.", size);
	} else {
		log_debug("Environment variable %s is not set, defaulting to"
			  " \"none\"", env_hostname);
		strlcpy(pod_name, "none", size);
	}
}


/*
 * The namespace of a Pod is accessible by default on Kubernetes through a
 * certain mounted volume:
 *
 * https://stackoverflow.com/a/42449618
 *
 * It's our best shot, so why not take it?
 */
static void read_pod_namespace(char *pod_namespace, size_t size)
{
	char *k8s_pod_ns_file = "/var/run/secrets/kubernetes.io/serviceaccount/namespace";
	FILE *fp;


	fp = fopen(k8s_pod_ns_file, "r");
	if (!fp) {
		log_warn("Couldn't open file %s to read Pod namespace",
			 k8s_pod_ns_file);
		goto out_ns_none;
	} else {
		if (!fgets(pod_namespace, size, fp)) {
			log_warn("Couldn't read the Pod namespace from %s",
				 k8s_pod_ns_file);
			true_or_exit(fclose(fp) == 0);
			goto out_ns_none;
		}
	}

	true_or_exit(fclose(fp) == 0);
	return;

out_ns_none:
	strlcpy(pod_namespace, "none", size);
}


/*
 * Spawn all nvshare-related threads, bootstrap the client.
 *
 * In more detail:
 * 1. Initialize all locking primitives
 * 2. Create the client thread.
 * 3. Create the early releaser thread.
 * 4. Fill in the globally visible req_lock_msg, that the
 *    app threads will send to the nvshare-scheduler to request
 *    the GPU lock.
 */
void initialize_client(void)
{
	pthread_condattr_t attr;
	char *value, *end;
	long secs;

	scheduler_on = 0;
	cuda_ctx = NULL;
	own_lock = 0;
	need_lock = 0;

	value = getenv(ENV_NVSHARE_EARLY_RELEASE_SECONDS);
	if (value != NULL) {
		secs = strtol(value, &end, 10);
		if (*value == '\0' || *end != '\0' || secs < 1 || secs > 86400)
			log_warn("Ignoring invalid %s=%s",
				 ENV_NVSHARE_EARLY_RELEASE_SECONDS, value);
		else
			idle_ns = (uint64_t)secs * 1000000000ULL;
	}

	true_or_exit(pthread_cond_init(&own_lock_cv, NULL) == 0);
	true_or_exit(pthread_condattr_init(&attr) == 0);
	true_or_exit(pthread_condattr_setclock(&attr, CLOCK_MONOTONIC) == 0);
	true_or_exit(pthread_cond_init(&release_early_cv, &attr) == 0);
	true_or_exit(pthread_mutex_init(&global_mutex, NULL) == 0);
	true_or_exit(sem_init(&got_initial_sched_status, 0, 0) == 0);

	/* Client thread. */
	true_or_exit(pthread_create(&client_tid, NULL, client_fn, NULL) == 0);

	/* Ensure the client thread has received the initial scheduler status */
	true_or_exit(RETRY_INTR(sem_wait(&got_initial_sched_status)) == 0);

	true_or_exit(pthread_create(&release_early_thread_tid, NULL,
		     release_early_fn, NULL) == 0);

	memset(&req_lock_msg, 0, sizeof(req_lock_msg));
	req_lock_msg.type = REQ_LOCK;
	req_lock_msg.id = nvshare_client_id;
}


/* The nvshare client main thread.
 *
 * Does the following:
 * 1. Registers client to the nvshare-scheduler
 * 2. Listens for messages from the nvshare-scheduler on a persistent connection
 */
void *client_fn(void *arg __attribute__((unused)))
{
	struct message in_msg;
	struct message out_msg;

	memset(&out_msg, 0, sizeof(out_msg));
	out_msg.id = 1234;

	/*
	 * Block every signal for this thread. We want the main thread of the
	 * application to catch all signals.
	 */
	sigset_t signal_set;
	true_or_exit(sigfillset(&signal_set) == 0);
	true_or_exit(pthread_sigmask(SIG_SETMASK, &signal_set, NULL) == 0);

	if (getenv("KUBERNETES_SERVICE_HOST")) {
		read_pod_namespace(out_msg.pod_namespace, sizeof(out_msg.pod_namespace));
		read_pod_name(out_msg.pod_name, sizeof(out_msg.pod_name));
	} else {
		strlcpy(out_msg.pod_namespace, "none", sizeof(out_msg.pod_namespace));
		strlcpy(out_msg.pod_name, "none", sizeof(out_msg.pod_name));
	}

	log_debug("NVSHARE_POD_NAME = %s", out_msg.pod_name);
	log_debug("NVSHARE_POD_NAMESPACE = %s", out_msg.pod_namespace);

	true_or_exit(nvshare_get_scheduler_path(nvscheduler_socket_path) == 0);

	out_msg.type = REGISTER;

	true_or_exit(nvshare_connect(&rsock, nvscheduler_socket_path) == 0);
	true_or_exit(write_whole(rsock, &out_msg, sizeof(out_msg)) == sizeof(out_msg));
	log_debug("Sent %s", message_type_string[out_msg.type]);

	/*
	 * Obtain the inital nvshare-scheduler status
	 */
	true_or_exit(nvshare_receive_block(rsock, &in_msg, sizeof(in_msg)) == sizeof(in_msg));
	switch (in_msg.type) {
	case SCHED_ON:
		log_debug("Received %s", message_type_string[in_msg.type]);

		true_or_exit(sscanf(in_msg.data, "%" SCNx64, &nvshare_client_id) == 1);
		log_info("Successfully initialized nvshare GPU (version %s)", NVSHARE_VERSION);
		log_info("Client ID = %016" PRIx64, nvshare_client_id);
		scheduler_on = 1;
		own_lock = 0;
		need_lock = 0;
		break;

	case SCHED_OFF:
		log_debug("Received %s", message_type_string[in_msg.type]);

		true_or_exit(sscanf(in_msg.data, "%" SCNx64, &nvshare_client_id) == 1);
		log_info("Successfully initialized nvshare GPU (version %s)", NVSHARE_VERSION);
		log_info("Client ID = %016" PRIx64, nvshare_client_id);
		scheduler_on = 0;
		own_lock = 1;
		need_lock = 0;

		break;
	default:
		log_fatal("Got message with type (%d) instead of initial"
			  " nvshare-scheduler status", (int)in_msg.type);
		break;
	}

	/* The ID will not change henceforth. Fill it in now. */
	memset(&out_msg, 0, sizeof(out_msg));
	out_msg.id = nvshare_client_id;

	true_or_exit(sem_post(&got_initial_sched_status) == 0);

	while (1) {
		true_or_exit(nvshare_receive_block(rsock, &in_msg, sizeof(in_msg)) == sizeof(in_msg));
		true_or_exit(pthread_mutex_lock(&global_mutex) == 0);

		switch (in_msg.type) {
		case LOCK_OK:
			log_debug("Received %s", message_type_string[in_msg.type]);

			need_lock = 0;
			own_lock = 1;
			/* We asked for it to submit work: count from now */
			__atomic_store_n(&last_submit_ns, now_ns(), __ATOMIC_SEQ_CST);
			true_or_exit(pthread_cond_broadcast(&own_lock_cv) == 0);
			true_or_exit(pthread_cond_broadcast(&release_early_cv) == 0);

			break;
		case DROP_LOCK:
			log_debug("Received %s", message_type_string[in_msg.type]);

			if (own_lock == 1) { /* Sanity check */
				/*
				 * We can't sync while a graph capture is open.
				 * Wait for it to end, and keep new ones from
				 * starting until we've released the lock.
				 */
				true_or_exit(pthread_mutex_unlock(&global_mutex) == 0);
				true_or_exit(pthread_mutex_lock(&capture_mutex) == 0);
				while (active_captures > 0 && own_lock == 1)
					true_or_exit(pthread_cond_wait(&capture_cv, &capture_mutex) == 0);
				true_or_exit(pthread_mutex_lock(&global_mutex) == 0);
				if (own_lock == 1) {
					own_lock = 0; /* Block work submission */
					/* Let submissions already past the lock finish */
					while (__atomic_load_n(&inflight, __ATOMIC_SEQ_CST) > 0)
						usleep(100);
					cuda_sync_context(); /* Ensure all submitted work done */
					out_msg.type = LOCK_RELEASED;
					true_or_exit(write_whole(rsock, &out_msg, sizeof(out_msg)) == sizeof(out_msg));
					log_debug("Sent %s", message_type_string[out_msg.type]);
				}
				true_or_exit(pthread_mutex_unlock(&capture_mutex) == 0);
			}

			break;
		case SCHED_ON:
			log_debug("Received %s", message_type_string[in_msg.type]);

			if (!scheduler_on) { /* WAS OFF, NOW ON */
				log_debug("Scheduler status changed to ON");
				scheduler_on = 1;
				need_lock = 0;
				own_lock = 0;
			} else log_debug("Scheduler status did not change, doing nothing");

			break;
		case SCHED_OFF:
			log_debug("Received %s", message_type_string[in_msg.type]);

			if (scheduler_on) { /* WAS ON, NOW OFF */
				log_debug("Scheduler status changed to OFF");
				scheduler_on = 0;
				own_lock = 1;
				need_lock = 0;
				true_or_exit(pthread_cond_broadcast(&own_lock_cv) == 0);
			}
			break;

		default:
			log_warn("Unknown message type (%d)",
				 (int)in_msg.type);
			break;
		}

		/* Done with this messsage */
		true_or_exit(pthread_mutex_unlock(&global_mutex) == 0);

	}
}


/* Wait on release_early_cv, with global_mutex, until when (CLOCK_MONOTONIC). */
static void wait_until(uint64_t when)
{
	struct timespec ts;
	int ret;

	ts.tv_sec = when / 1000000000ULL;
	ts.tv_nsec = when % 1000000000ULL;
	ret = pthread_cond_timedwait(&release_early_cv, &global_mutex, &ts);
	if (ret != 0 && ret != ETIMEDOUT) {
		errno = ret;
		log_fatal_errno("pthread_cond_timedwait() failed");
	}
}

/* Keep graph captures from starting; syncing would break them (#28). */
static int lock_out_captures(void)
{
	if (pthread_mutex_trylock(&capture_mutex) != 0)
		return 0;
	if (active_captures > 0) {
		true_or_exit(pthread_mutex_unlock(&capture_mutex) == 0);
		return 0;
	}
	return 1;
}

/*
 * Give the lock back once we've submitted nothing for idle_ns and our work on
 * the GPU has finished. If our work was still running when we checked, the
 * app is probably waiting for it, so give it idle_ns from then to follow up.
 */
void *release_early_fn(void *arg __attribute__((unused)))
{
	struct message release_msg = {0};
	sigset_t signal_set;
	uint64_t now, last, gen, start, end, release_at;
	CUresult cu_err;

	release_msg.type = LOCK_RELEASED;
	release_msg.id = nvshare_client_id;

	/*
	 * Block every signal for this thread. We want the main thread of the
	 * application to catch all signals.
	 */
	true_or_exit(sigfillset(&signal_set) == 0);
	true_or_exit(pthread_sigmask(SIG_SETMASK, &signal_set, NULL) == 0);

	true_or_exit(pthread_mutex_lock(&global_mutex) == 0);
	while (1) {
		now = now_ns();
		if (!scheduler_on || !own_lock) {
			wait_until(now + 1000000000ULL);
			continue;
		}
		last = __atomic_load_n(&last_submit_ns, __ATOMIC_SEQ_CST);
		if (__atomic_load_n(&inflight, __ATOMIC_SEQ_CST) > 0) {
			wait_until(now + idle_ns / 2);
			continue;
		}
		if (now < last + idle_ns / 2) {
			wait_until(last + idle_ns / 2);
			continue;
		}
		gen = submit_gen;
		if (!lock_out_captures()) {
			wait_until(now + idle_ns / 2);
			continue;
		}

		/*
		 * Wait for our work without keeping the app from submitting more.
		 * A capture begun meanwhile waits for it too, as with DROP_LOCK.
		 */
		true_or_exit(pthread_mutex_unlock(&global_mutex) == 0);
		start = now_ns();
		cu_err = real_cuCtxSetCurrent(cuda_ctx);
		cuda_driver_check_error(cu_err, CUDA_SYMBOL_STRING(cuCtxSetCurrent));
		cu_err = real_cuCtxSynchronize();
		cuda_driver_check_error(cu_err, CUDA_SYMBOL_STRING(cuCtxSynchronize));
		end = now_ns();
		true_or_exit(pthread_mutex_lock(&global_mutex) == 0);
		true_or_exit(pthread_mutex_unlock(&capture_mutex) == 0);

		release_at = (end - start >= BUSY_SYNC_NS) ? end + idle_ns : last + idle_ns;
		while (gen == submit_gen && own_lock && scheduler_on &&
		       now_ns() < release_at)
			wait_until(release_at);
		/* Nothing submitted since the sync means nothing left on the GPU */
		if (gen != submit_gen || !own_lock || !scheduler_on)
			continue;
		if (!lock_out_captures())
			continue;
		log_debug("Releasing the lock early due to inactivity");
		true_or_exit(write_whole(rsock, &release_msg, sizeof(release_msg)) == sizeof(release_msg));
		own_lock = 0;
		/* A DROP_LOCK waiting for a capture to end has nothing left to do */
		true_or_exit(pthread_cond_broadcast(&capture_cv) == 0);
		true_or_exit(pthread_mutex_unlock(&capture_mutex) == 0);
		log_debug("Sent %s", message_type_string[release_msg.type]);
	}
}
