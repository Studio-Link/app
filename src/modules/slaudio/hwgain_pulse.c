/**
 * @file hwgain_pulse.c System input volume, PulseAudio/PipeWire backend
 *
 * Copyright (C) 2026 studio-link.de
 */
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
#include <errno.h>
#include <stdbool.h>
#include <string.h>
#include <time.h>
#include <pulse/pulseaudio.h>
#include <portaudio.h>
#include "hwgain.h"

#ifndef ENOTSUP
#define ENOTSUP EOPNOTSUPP
#endif

#define TIMEOUT_MS 1000
#define DEFAULT_SOURCE "Default Source" /* PortAudio PulseAudio name */

struct pulse {
	pa_mainloop *ml;
	pa_context *ctx;
};

struct lookup {
	const char *pa_name;   /* PortAudio device name (description) */
	char name[256];        /* PulseAudio source name */
	pa_cvolume vol;
	bool found;
	bool done;
};

struct op_done {
	bool done;
	bool success;
};


static long long now_ms(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);

	return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}


/* iterate the mainloop until *done or ctx is ready/failed */
static int wait_for(struct pulse *p, const bool *done)
{
	long long end = now_ms() + TIMEOUT_MS;

	while (now_ms() < end) {
		pa_context_state_t st = pa_context_get_state(p->ctx);

		if (!PA_CONTEXT_IS_GOOD(st))
			return EIO;

		if (done ? *done : st == PA_CONTEXT_READY)
			return 0;

		/* non-blocking, so the timeout is kept */
		if (pa_mainloop_iterate(p->ml, 0, NULL) < 0)
			return EIO;

		nanosleep(&(struct timespec){0, 2 * 1000 * 1000}, NULL);
	}

	return ETIMEDOUT;
}


static void pulse_close(struct pulse *p)
{
	if (p->ctx) {
		pa_context_disconnect(p->ctx);
		pa_context_unref(p->ctx);
	}
	if (p->ml)
		pa_mainloop_free(p->ml);

	memset(p, 0, sizeof(*p));
}


static int pulse_open(struct pulse *p)
{
	memset(p, 0, sizeof(*p));

	p->ml = pa_mainloop_new();
	if (!p->ml)
		return ENOMEM;

	p->ctx = pa_context_new(pa_mainloop_get_api(p->ml), "Studio Link");
	if (!p->ctx)
		goto err;

	if (pa_context_connect(p->ctx, NULL, PA_CONTEXT_NOAUTOSPAWN, NULL) < 0)
		goto err;

	if (wait_for(p, NULL))
		goto err;

	return 0;

err:
	pulse_close(p);
	return ENOTSUP;
}


static void source_info_cb(pa_context *c, const pa_source_info *i, int eol,
			   void *arg)
{
	struct lookup *l = arg;
	const char *desc;
	(void)c;

	if (eol) {
		l->done = true;
		return;
	}

	if (!i || l->found)
		return;

	/* PortAudio names a source by its description (or name) */
	desc = i->description ? i->description : i->name;
	if (strcmp(l->pa_name, DEFAULT_SOURCE) && strcmp(l->pa_name, desc) &&
	    strcmp(l->pa_name, i->name))
		return;

	strncpy(l->name, i->name, sizeof(l->name) - 1);
	l->vol   = i->volume;
	l->found = true;
}


static void success_cb(pa_context *c, int success, void *arg)
{
	struct op_done *d = arg;
	(void)c;

	d->success = success != 0;
	d->done    = true;
}


static int source_lookup(struct pulse *p, struct lookup *l)
{
	pa_operation *op;
	int err;

	if (!strcmp(l->pa_name, DEFAULT_SOURCE))
		op = pa_context_get_source_info_by_name(p->ctx,
				"@DEFAULT_SOURCE@", source_info_cb, l);
	else
		op = pa_context_get_source_info_list(p->ctx, source_info_cb,
						     l);
	if (!op)
		return EIO;

	err = wait_for(p, &l->done);
	pa_operation_unref(op);
	if (err)
		return err;

	return l->found ? 0 : ENOTSUP;
}


int hwgain_pulse_get(const char *pa_name, float *vol)
{
	struct pulse p;
	struct lookup l;
	int err;

	if (!pa_name)
		return EINVAL;

	memset(&l, 0, sizeof(l));
	l.pa_name = pa_name;

	err = pulse_open(&p);
	if (err)
		return err;

	err = source_lookup(&p, &l);
	if (!err) {
		pa_volume_t avg = pa_cvolume_avg(&l.vol);

		*vol = (float)avg / (float)PA_VOLUME_NORM;
	}

	pulse_close(&p);

	return err;
}


int hwgain_pulse_set(const char *pa_name, float vol)
{
	struct pulse p;
	struct lookup l;
	struct op_done d = {false, false};
	pa_operation *op;
	pa_cvolume cv;
	int err;

	if (!pa_name)
		return EINVAL;

	memset(&l, 0, sizeof(l));
	l.pa_name = pa_name;

	err = pulse_open(&p);
	if (err)
		return err;

	err = source_lookup(&p, &l);
	if (err)
		goto out;

	if (!pa_cvolume_valid(&l.vol)) {
		err = ENOTSUP;
		goto out;
	}

	pa_cvolume_set(&cv, l.vol.channels,
		       (pa_volume_t)(vol * (float)PA_VOLUME_NORM + 0.5f));

	op = pa_context_set_source_volume_by_name(p.ctx, l.name, &cv,
						  success_cb, &d);
	if (!op) {
		err = EIO;
		goto out;
	}

	err = wait_for(&p, &d.done);
	pa_operation_unref(op);
	if (!err && !d.success)
		err = EIO;

out:
	pulse_close(&p);

	return err;
}
