#include <re.h>
#include <rem.h>
#include <baresip.h>
#include <slua.h>
#include <slstats.h>
#include <string.h>
#include "webapp.h"
#include <stdlib.h>
#include <math.h>

static struct tmr tmr_stream;
static struct tmr tmr_buffer_report;
static bool streaming = false;
struct list* sl_sessions(void);

/*
 * The audio module picks the session of an audio source/player by this device
 * name (track number or "stream"), the audio starts later (answer/progress)
 */
static void session_set_device(const struct session *sess, struct call *call)
{
	char dev[16];

	if (sess->stream)
		str_ncpy(dev, "stream", sizeof(dev));
	else
		re_snprintf(dev, sizeof(dev), "%u", sess->track);

	if (audio_set_devicename(call_audio(call), dev, dev))
		warning("webapp: could not set track device %s\n", dev);
}


static void stream_check(void *arg)
{
	struct session *sess = arg;


	/* reconnect stream if active */
	if (sess->stream && streaming) {
		info("webapp/stream_check: reconnect\n");
		int err = sl_ua_connect(webapp_get_main_ua(), &sess->call,
					"stream@studio.link");
		if (err)
			webapp_call_error("stream@studio.link", err);
		else
			session_set_device(sess, sess->call);
	}
}


/**
 * Report a failed outgoing call to the webui (shown as notification)
 *
 * @param dial Dial string or SIP URI
 * @param err  Error code
 */
void webapp_call_error(const char *dial, int err)
{
	struct odict *o = NULL;
	char msg[256];

	if (odict_alloc(&o, 4))
		return;

	re_snprintf(msg, sizeof(msg), "%s: %m", dial, err);

	odict_entry_add(o, "callback", ODICT_STRING, "CLOSED");
	odict_entry_add(o, "message", ODICT_STRING, msg);
	ws_send_json(WS_CALLS, o);

	mem_deref(o);
}


/*
 * Can the session take a new call? With the plugin only sessions owned by a
 * plugin instance (ch > -1, see effect_session_start()) have audio, a call
 * on any other session would be silent and shown without a track.
 */
static bool session_usable(const struct session *sess)
{
	if (sess->local || sess->stream || sess->call)
		return false;

#ifdef SLPLUGIN
	if (sess->ch < 0)
		return false;
#endif

	return true;
}


/**
 * Can a new call be taken?
 *
 * @param track Track number of the session (0 for any session)
 *
 * @return true if the session (or any session) is usable
 */
bool webapp_session_available_track(unsigned track)
{
	struct list *tsession;
	struct le *le;

	tsession = sl_sessions();

	for (le = tsession->head; le; le = le->next) {
		const struct session *sess = le->data;

		if (track && sess->track != track)
			continue;

		if (session_usable(sess))
			return true;
	}

	return false;
}


bool webapp_session_available(void)
{
	return webapp_session_available_track(0);
}


static bool local_hangup = false;


static void session_hangup(struct ua *ua, struct call *call)
{
	local_hangup = true;
	ua_hangup(ua, call, 0, NULL);
	local_hangup = false;
}


/**
 * Is the current BEVENT_CALL_CLOSED caused by a local hangup?
 *
 * @return true if closed by the local user
 */
bool webapp_session_local_hangup(void)
{
	return local_hangup;
}


int webapp_session_stop_stream(void)
{
	struct list *tsession;
	struct session *sess;
	struct le *le;
	int err = 0;

	tsession = sl_sessions();

	for (le = tsession->head; le; le = le->next) {
		sess = le->data;

		if (sess->stream) {
			streaming = false;
			tmr_cancel(&tmr_stream);

			/* no call while reconnecting, ua_hangup() would hang
			 * up the current call (a guest) instead */
			if (sess->call)
				session_hangup(call_get_ua(sess->call),
					       sess->call);
			sess->call = NULL;

			return err;
		}
	}

	return err;
}


struct call* webapp_session_get_call(char * const sess_id)
{
	char id[64] = {0};
	struct list *tsession;
	struct session *sess;
	struct le *le;

	tsession = sl_sessions();

	for (le = tsession->head; le; le = le->next) {
		sess = le->data;

		if (sess->local)
			continue;

		re_snprintf(id, sizeof(id), "%u", sess->track);

		if (!str_cmp(id, sess_id)) {
			return sess->call;
		}
	}

	return NULL;
}


int webapp_session_delete(char * const sess_id, struct call *call)
{
	char id[64] = {0};
	int err = 0;
	struct list *tsession;
	struct session *sess;
	struct le *le;

	if (!sess_id && !call)
		return EINVAL;

	tsession = sl_sessions();

	for (le = tsession->head; le; le = le->next) {
		sess = le->data;

		if (sess->local)
			continue;

		/* reconnect stream if active */
		if (sess->stream && streaming) {
			tmr_start(&tmr_stream, 2000, stream_check,
					(void *)sess);
		}

		re_snprintf(id, sizeof(id), "%u", sess->track);

		if (sess_id) {
			if (!str_cmp(id, sess_id)) {
				session_hangup(call_get_ua(sess->call),
					       sess->call);
				sess->call = NULL;
				odict_entry_del(webapp_calls, id);
				return err;
			}
		}
		if (call) {
			if (sess->call == call) {
				sess->call = NULL;
				odict_entry_del(webapp_calls, id);
				return err;
			}
		}
	}

	return err;
}


/**
 * Drop the calls of a User-Agent that is destroyed on quit. ua_destroy()
 * frees them without a closed event, but the main loop (and the reports) can
 * still run until the SIP stack is closed.
 *
 * @param ua User-Agent
 */
void webapp_sessions_shutdown(struct ua *ua)
{
	struct le *le;

	streaming = false;
	tmr_cancel(&tmr_stream);

	LIST_FOREACH(sl_sessions(), le) {
		struct session *sess = le->data;

		if (call_get_ua(sess->call) == ua)
			sess->call = NULL;
	}
}


static void session_to_webapp_calls(struct session *sess)
{
	char id[64] = {0};
	struct odict *o;
	int err;

	err = odict_alloc(&o, DICT_BSIZE);
	if (err)
		return;

	re_snprintf(id, sizeof(id), "%u", sess->track);

	odict_entry_del(webapp_calls, id);
	odict_entry_add(o, "peer", ODICT_STRING, call_peeruri(sess->call));
	odict_entry_add(o, "state", ODICT_STRING, sess->state);
#ifdef SLPLUGIN
	odict_entry_add(o, "ch", ODICT_INT, (int64_t)sess->ch+1);
#else
	odict_entry_add(o, "ch", ODICT_INT, (int64_t)sess->ch);
#endif
	if (sess->chmix == CH_STEREO)
		odict_entry_add(o, "chmix", ODICT_STRING, "Stereo");
	if (sess->chmix == CH_MONO_L)
		odict_entry_add(o, "chmix", ODICT_STRING, "Mono L");
	if (sess->chmix == CH_MONO_R)
		odict_entry_add(o, "chmix", ODICT_STRING, "Mono R");

	odict_entry_add(o, "volume", ODICT_DOUBLE, sess->volume);
	odict_entry_add(o, "track", ODICT_INT, (int64_t)sess->track);
	odict_entry_add(webapp_calls, id, ODICT_OBJECT, o);
	mem_deref(o);
}


/**
 * Update the call state, a new call is assigned to a free session
 *
 * @param call  Call object
 * @param state Call state shown by the web app
 * @param want  Track number of the session for a new call (0 for any)
 *
 * @return Track number of the session, 0 if no session
 */
unsigned webapp_call_update_track(struct call *call, char *state,
				  unsigned want)
{
	struct list *tsession;
	struct session *sess;
	struct le *le;
	unsigned track = 0;
	bool new = true;

	tsession = sl_sessions();

#ifndef SLPLUGIN
	if (!str_cmp(call_peeruri(call),
			"sip:stream@studio.link;transport=tls")) {
		for (le = tsession->head; le; le = le->next) {
			sess = le->data;

			if (sess->stream) {
				sess->call = call;
				streaming = true;
				session_set_device(sess, call);
				return sess->track;
			}
		}
	}
#endif

	for (le = tsession->head; le; le = le->next) {
		sess = le->data;

		if (sess->local || sess->stream)
			continue;

		if (sess->call == call) {
			new = false;
			debug("webapp: session update: %d\n", (int)sess->ch);
		}
	}

	for (le = tsession->head; le; le = le->next) {
		sess = le->data;

		if (sess->local || sess->stream)
			continue;

		if (new && (!want || sess->track == want) &&
		    session_usable(sess)) {
			sess->call = call;
			sess->chmix = CH_STEREO;
			session_set_device(sess, call);
		}

		if (sess->call != call)
			continue;

		track = sess->track;
		sess->state = state;
		session_to_webapp_calls(sess);
		goto out;
	}

out:
	ws_send_json(WS_CALLS, webapp_calls);
	return track;
}


unsigned webapp_call_update(struct call *call, char *state)
{
	return webapp_call_update_track(call, state, 0);
}


static void stereo_mono_ch_select(int16_t *buf, size_t sampc,
				  enum sess_chmix chmix)
{
	while (sampc > 1) {
		if (chmix == CH_MONO_L)
			buf[1] = buf[0];
		else if (chmix == CH_MONO_R)
			buf[0] = buf[1];

		buf += 2;
		sampc -= 2;
	}
}


/*
 * Read decoded remote audio (S16LE, 48kHz, stereo) from baresip, which
 * handles jitter buffering, and apply the per-call volume and channel mix.
 */
void webapp_session_play_read(struct session *sess, int16_t *sampv,
		auplay_write_h *wh, size_t sampc, void *arg)
{
	struct auframe af;

	auframe_init(&af, AUFMT_S16LE, sampv, sampc, 48000, 2);
	wh(&af, arg);

	if (sess->volume != 1.0) {
		for (size_t i = 0; i < sampc; i++) {
			double v = sampv[i] * sess->volume;
			if (v > 32767)
				v = 32767;
			if (v < -32767)
				v = -32767;
			sampv[i] = (int16_t)v;
		}
	}

	if (sess->chmix != CH_STEREO)
		stereo_mono_ch_select(sampv, sampc, sess->chmix);
}


/* Add the network/buffer statistics of one call as object to the array */
static void buffer_report_track(struct odict *arr, const struct session *sess)
{
	const struct sl_stats *st;
	struct odict *o;
	char key[8];

	if (odict_alloc(&o, 16))
		return;

	st = sess->call ? sl_stats_get(sess->call) : NULL;

	odict_entry_add(o, "track", ODICT_INT, (int64_t)sess->track);
	odict_entry_add(o, "active", ODICT_BOOL, st != NULL);
	odict_entry_add(o, "call", ODICT_BOOL, sess->call != NULL);
#ifdef SLPLUGIN
	/* session owned by a plugin instance (DAW track), see
	 * effect_session_start(), the web app shows it as track slot */
	odict_entry_add(o, "instance", ODICT_BOOL, sess->ch > -1);
	odict_entry_add(o, "ch", ODICT_INT, (int64_t)sess->ch + 1);
#endif

	if (!st)
		goto out;

	/* receive audio buffer (aubuf) latency */
	odict_entry_add(o, "buffer", ODICT_INT,
			(int64_t)st->buffer);

	/* RTP bitrate [bit/s] and packet counters */
	odict_entry_add(o, "rx_bitrate", ODICT_INT,
			(int64_t)st->rx_bitrate);
	odict_entry_add(o, "tx_bitrate", ODICT_INT,
			(int64_t)st->tx_bitrate);
	odict_entry_add(o, "rx_packets", ODICT_INT,
			(int64_t)st->rx_packets);
	odict_entry_add(o, "tx_packets", ODICT_INT,
			(int64_t)st->tx_packets);

	/* RTCP: jitter [us], lost packets (cumulative), round-trip [us] */
	odict_entry_add(o, "rx_lost", ODICT_INT, (int64_t)st->rtcp.rx.lost);
	odict_entry_add(o, "rx_jitter", ODICT_INT, (int64_t)st->rtcp.rx.jit);
	odict_entry_add(o, "tx_lost", ODICT_INT, (int64_t)st->rtcp.tx.lost);
	odict_entry_add(o, "tx_jitter", ODICT_INT, (int64_t)st->rtcp.tx.jit);
	odict_entry_add(o, "rtt", ODICT_INT, (int64_t)st->rtcp.rtt);

	/* recent loss [%] and rating */
	if (st->loss >= 0)
		odict_entry_add(o, "loss", ODICT_DOUBLE, st->loss);
	odict_entry_add(o, "quality", ODICT_STRING,
			sl_quality_name(st->quality));

	/* RTP jitter buffer */
	if (st->jbuf_valid) {
		const struct jbuf_stat *jb = &st->jbuf;
		struct odict *oj;

		if (odict_alloc(&oj, 16))
			goto out;

		odict_entry_add(oj, "delay", ODICT_INT, (int64_t)jb->c_delay);
		odict_entry_add(oj, "jitter", ODICT_INT,
				(int64_t)jb->c_jitter);
		odict_entry_add(oj, "skew", ODICT_INT, (int64_t)jb->c_skew);
		odict_entry_add(oj, "packets", ODICT_INT,
				(int64_t)jb->c_packets);
		odict_entry_add(oj, "put", ODICT_INT, (int64_t)jb->n_put);
		odict_entry_add(oj, "lost", ODICT_INT, (int64_t)jb->n_lost);
		odict_entry_add(oj, "late", ODICT_INT, (int64_t)jb->n_late);
		odict_entry_add(oj, "late_lost", ODICT_INT,
				(int64_t)jb->n_late_lost);
		odict_entry_add(oj, "oos", ODICT_INT, (int64_t)jb->n_oos);
		odict_entry_add(oj, "dups", ODICT_INT, (int64_t)jb->n_dups);
		odict_entry_add(oj, "overflow", ODICT_INT,
				(int64_t)jb->n_overflow);
		odict_entry_add(oj, "flush", ODICT_INT, (int64_t)jb->n_flush);

		odict_entry_add(o, "jbuf", ODICT_OBJECT, oj);
		mem_deref(oj);
	}

out:
	re_snprintf(key, sizeof(key), "%u", (unsigned)odict_count(arr, false));
	odict_entry_add(arr, key, ODICT_OBJECT, o);
	mem_deref(o);
}


/* Report the network and buffer statistics per track (measured by baresip) */
static void buffer_report(void *arg)
{
	struct list *tsession;
	struct session *sess;
	struct odict *o = NULL, *arr = NULL;
	struct le *le;
	(void)arg;

	tsession = sl_sessions();

	if (odict_alloc(&o, 4) || odict_alloc(&arr, 16))
		goto out;

	for (le = tsession->head; le; le = le->next) {
		sess = le->data;

		if (sess->local || sess->stream)
			continue;

		buffer_report_track(arr, sess);

		if (sess->changed) {
			session_to_webapp_calls(sess);
			sess->changed = false;
			ws_send_json(WS_CALLS, webapp_calls);
		}
	}

	odict_entry_add(o, "callback", ODICT_STRING, "STATS");
	odict_entry_add(o, "tracks", ODICT_ARRAY, arr);

	ws_send_json(WS_CALLS, o);

out:
	mem_deref(arr);
	mem_deref(o);
	tmr_start(&tmr_buffer_report, 250, buffer_report, NULL);
}


void webapp_session_chmix(char *const sess_id)
{
	char id[64] = {0};
	struct list *tsession;
	struct session *sess;
	struct le *le;

	tsession = sl_sessions();

	for (le = tsession->head; le; le = le->next) {
		sess = le->data;

		if (sess->local)
			continue;

		re_snprintf(id, sizeof(id), "%u", sess->track);

		if (!str_cmp(id, sess_id)) {
			if (sess->chmix == CH_MONO_R) {
				sess->chmix = CH_STEREO;
			}
			else {
				sess->chmix++;
			}
			session_to_webapp_calls(sess);
			ws_send_json(WS_CALLS, webapp_calls);
			return;
		}
	}
}


void webapp_session_volume(char *const sess_id, char *const volume)
{
	char id[64] = {0};
	struct list *tsession;
	struct session *sess;
	struct le *le;
	double vol;

	if (!volume)
		return;

	/* NaN/inf would make the int16_t conversion undefined */
	vol = atof(volume);
	if (!isfinite(vol))
		return;

	tsession = sl_sessions();

	for (le = tsession->head; le; le = le->next) {
		sess = le->data;

		if (sess->local)
			continue;

		re_snprintf(id, sizeof(id), "%u", sess->track);

		if (!str_cmp(id, sess_id)) {
			sess->volume = vol;
			session_to_webapp_calls(sess);
			ws_send_json(WS_CALLS, webapp_calls);

			return;
		}
	}
}


void webapp_sessions_init(void)
{
	sl_stats_init();
	tmr_init(&tmr_stream);
	tmr_init(&tmr_buffer_report);
	tmr_start(&tmr_buffer_report, 2000, buffer_report, NULL);
}


void webapp_sessions_close(void)
{
	tmr_cancel(&tmr_stream);
	tmr_cancel(&tmr_buffer_report);
	sl_stats_close();
}
