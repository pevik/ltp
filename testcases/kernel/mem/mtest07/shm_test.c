// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * Copyright (c) International Business Machines Corp., 2001
 * Author: Manoj Iyer <manjo@austin.ibm.com>
 * Copyright (c) 2026 Linux Test Project
 */

/*\
 * Stress test for the shared memory (SysV IPC) subsystem.
 *
 * Creates shared memory segments of random page-aligned size and spawns
 * pairs of reader and writer threads. For each segment, the threads attach,
 * touch, and detach the memory, with the writer removing the segment.
 *
 * [Algorithm]
 *
 * - Writer fills memory with 'Y'; reader waits (Barrier 1).
 * - Reader verifies data integrity; writer waits (Barrier 2).
 * - Writer removes segment with IPC_RMID and both detach.
 */

#include <pthread.h>
#include <sched.h>
#include <stdlib.h>
#include <sys/ipc.h>
#include <sys/shm.h>
#include <time.h>
#include <unistd.h>

#include "tst_test.h"
#include "tst_safe_pthread.h"
#include "tst_safe_sysv_ipc.h"

#define MAXT 1000

struct pair_sync {
	pthread_barrier_t barrier;
	int shm_id;
};

struct child_args {
	pthread_t threadid;
	size_t map_size;
	int is_writer;
	struct pair_sync *sync;
};

static char *str_thrds;
static int num_thrd = 30;
static volatile int fail_flag;
static size_t page_size;

static struct pair_sync sync_pairs[MAXT / 2] = {
	[0 ... (MAXT / 2 - 1)] = {.shm_id = -1}
};

static struct child_args chld_args[MAXT];

static void *shmat_rd_wr(void *vargs)
{
	struct child_args *args = vargs;
	char *shmat_addr;
	size_t j;

	shmat_addr = SAFE_SHMAT(args->sync->shm_id, NULL, 0);

	if (args->is_writer) {
		for (j = 0; j < args->map_size; j += page_size) {
			shmat_addr[j] = 'Y';
			sched_yield();
		}
	}

	SAFE_PTHREAD_BARRIER_WAIT(&args->sync->barrier);

	if (!args->is_writer) {
		for (j = 0; j < args->map_size; j += page_size) {
			if (shmat_addr[j] != 'Y') {
				tst_res(TFAIL,
					"Data mismatch at offset %zu: expected 'Y', got '%c'",
					j, shmat_addr[j]);
				fail_flag = 1;
				break;
			}
		}
	}

	SAFE_PTHREAD_BARRIER_WAIT(&args->sync->barrier);

	if (args->is_writer)
		SAFE_SHMCTL(args->sync->shm_id, IPC_RMID, NULL);

	SAFE_SHMDT(shmat_addr);

	return NULL;
}

static void setup(void)
{
	page_size = getpagesize();

	if (str_thrds) {
		if (tst_parse_int(str_thrds, &num_thrd, 2, MAXT))
			tst_brk(TBROK, "Invalid thread count '%s' (2..%d)", str_thrds, MAXT);
		if (num_thrd % 2 != 0)
			tst_brk(TBROK, "Thread count '%s' must be even", str_thrds);
	}

	srand(time(NULL));
}

static void cleanup(void)
{
	int i;

	for (i = 0; i < MAXT / 2; i++) {
		if (sync_pairs[i].shm_id != -1) {
			shmctl(sync_pairs[i].shm_id, IPC_RMID, NULL);
			sync_pairs[i].shm_id = -1;
		}
	}
}

static void run(void)
{
	int pairs = num_thrd / 2;
	pthread_attr_t attr;
	int i;

	fail_flag = 0;

	pthread_attr_init(&attr);
	pthread_attr_setstacksize(&attr, 256 * 1024);

	for (i = 0; i < pairs; i++) {
		size_t map_size = (size_t)(1 + rand() % 1000) * page_size;
		int idx = i * 2;

		sync_pairs[i].shm_id = SAFE_SHMGET(IPC_PRIVATE, map_size, IPC_CREAT | 0666);
		SAFE_PTHREAD_BARRIER_INIT(&sync_pairs[i].barrier, NULL, 2);

		chld_args[idx].map_size = map_size;
		chld_args[idx].is_writer = 0;
		chld_args[idx].sync = &sync_pairs[i];

		chld_args[idx + 1].map_size = map_size;
		chld_args[idx + 1].is_writer = 1;
		chld_args[idx + 1].sync = &sync_pairs[i];

		SAFE_PTHREAD_CREATE(&chld_args[idx].threadid, &attr,
				    shmat_rd_wr, &chld_args[idx]);
		SAFE_PTHREAD_CREATE(&chld_args[idx + 1].threadid, &attr,
				    shmat_rd_wr, &chld_args[idx + 1]);
	}

	pthread_attr_destroy(&attr);

	for (i = 0; i < pairs * 2; i++)
		SAFE_PTHREAD_JOIN(chld_args[i].threadid, NULL);

	for (i = 0; i < pairs; i++)
		SAFE_PTHREAD_BARRIER_DESTROY(&sync_pairs[i].barrier);

	if (!fail_flag)
		tst_res(TPASS, "shm_test passed with %d threads", pairs * 2);
}

static struct tst_option options[] = {
	{"t:", &str_thrds, "Number of threads to generate (default: 30)"},
	{}
};

static struct tst_test test = {
	.options = options,
	.setup = setup,
	.cleanup = cleanup,
	.test_all = run,
};
