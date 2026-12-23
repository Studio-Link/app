/**
 * @file slstats.c Studio Link network statistics of the active calls
 *
 * Samples the counters of baresip for every call and rates the network
 * quality, shared by the web app and the log. Changes of the rating and gaps
 * in the received audio are logged when they happen.
 *
 * Copyright (C) 2026 studio-link.de
 */
#include <re.h>
#include <rem.h>
#include <baresip.h>
#include <slstats.h>

enum {
	SAMPLE_INTERVAL = 250, /* [ms] */
	LOSS_WINDOW	= 40,  /* samples (~10 s) for the recent loss */
	QUALITY_HOLD	= 20,  /* samples (~5 s) until a better rating counts,
				* a worse rating counts immediately */
	WORST_WINDOW = 20,     /* samples (~5 s) for the worst loss */
	WORST_MIN    = 50,     /* min. frames, a few are not significant */
	GAP_LOG	     = 2000,   /* [ms] log a gap while it lasts, rated bad */
};

struct loss_sample {
	uint32_t put;
	uint32_t lost;
};

struct entry {
	struct le le;
	const struct call *call; /* only compared, may be gone */
	char *id;		 /* a new call can reuse the address */
	struct sl_stats stats;

	/* recent loss (ring buffer) */
	struct loss_sample win[LOSS_WINDOW];
	unsigned win_pos;
	unsigned win_n;

	enum sl_quality better;
	unsigned hold;

	struct jbuf_stat jprev;
	uint64_t ts;	/* last sample [ms] */
	uint64_t ts_rx; /* last sample with new rx packets [ms] */
	bool gap_logged;
};

static struct list entryl;
static struct tmr tmr;
static unsigned refs;


static void entry_destructor(void *arg)
{
	struct entry *e = arg;

	list_unlink(&e->le);
	mem_deref(e->id);
}


static struct entry *entry_find(const struct call *call)
{
	struct le *le;

	LIST_FOREACH(&entryl, le)
	{
		struct entry *e = le->data;

		if (e->call == call && !str_cmp(e->id, call_id(call)))
			return e;
	}

	return NULL;
}


/* Loss in percent over the last n sample intervals, < 0: too few frames */
static double window_loss(const struct entry *e, unsigned n,
			  uint32_t min_frames)
{
	const unsigned pos		= e->win_pos + LOSS_WINDOW - 1;
	const struct loss_sample *last	= &e->win[pos % LOSS_WINDOW];
	const struct loss_sample *first = &e->win[(pos - n) % LOSS_WINDOW];
	const uint32_t put		= last->put - first->put;
	const uint32_t lost		= last->lost - first->lost;

	if (put + lost < min_frames)
		return -1.0;

	return 100.0 * lost / ((double)put + lost);
}


/*
 * Recent loss rate in percent, from jitter buffer counters (received frames
 * vs. frames missing at playout). Frames dropped as too late (n_late_lost)
 * are already counted in n_lost, when the buffer played past them, so they
 * must not be added again.
 */
static double recent_loss(struct entry *e)
{
	const struct jbuf_stat *jb = &e->stats.jbuf;
	const struct loss_sample *last;

	if (!e->stats.jbuf_valid) {
		e->win_n = 0;
		return -1.0;
	}

	/* counters were reset (flush) */
	last = &e->win[(e->win_pos + LOSS_WINDOW - 1) % LOSS_WINDOW];
	if (e->win_n && (jb->n_put < last->put || jb->n_lost < last->lost))
		e->win_n = 0;

	e->win[e->win_pos].put	= jb->n_put;
	e->win[e->win_pos].lost = jb->n_lost;
	e->win_pos		= (e->win_pos + 1) % LOSS_WINDOW;
	if (e->win_n < LOSS_WINDOW)
		++e->win_n;

	return window_loss(e, e->win_n - 1, 1);
}


static void val_add(struct sl_stats_val *val, uint32_t v)
{
	val->sum += v;
	val->max = max(val->max, v);
	++val->n;
}


/* Add the jitter buffer counters, they start again at 0 after a flush */
static void jbuf_add(struct entry *e)
{
	const struct jbuf_stat zero  = {0};
	const struct jbuf_stat *jb   = &e->stats.jbuf;
	const struct jbuf_stat *prev = &e->jprev;
	struct sl_stats_hist *h	     = &e->stats.hist;

	if (jb->n_flush != prev->n_flush)
		prev = &zero;

	h->put += jb->n_put - prev->n_put;
	h->lost += jb->n_lost - prev->n_lost;
	h->late += jb->n_late - prev->n_late;
	h->late_lost += jb->n_late_lost - prev->n_late_lost;
	h->oos += jb->n_oos - prev->n_oos;
	h->dups += jb->n_dups - prev->n_dups;
	h->overflow += jb->n_overflow - prev->n_overflow;

	e->jprev = *jb;
}


/* Loss of the last WORST_WINDOW samples, call it after recent_loss() */
static void worst_loss_update(struct entry *e)
{
	struct sl_stats_hist *h = &e->stats.hist;
	double loss;

	if (e->win_n <= WORST_WINDOW)
		return;

	loss = window_loss(e, WORST_WINDOW, WORST_MIN);
	if (loss > h->worst_loss) {
		h->worst_loss = loss;
		h->worst_at   = call_duration(e->call);
	}
}


/* Time without received packets, RTCP and jitter buffer don't show it */
static void gap_update(struct entry *e, bool rx_new, bool recv, uint64_t now)
{
	struct sl_stats_hist *h = &e->stats.hist;
	uint32_t gap;

	/* not started yet, or on hold */
	if (!e->stats.rx_packets || !recv) {
		e->ts_rx      = now;
		e->gap_logged = false;
		return;
	}

	gap = (uint32_t)(now - e->ts_rx);

	if (gap > h->gap_max) {
		h->gap_max = gap;
		h->gap_at  = call_duration(e->call);
	}

	if (rx_new) {
		if (e->gap_logged)
			info("call quality: %s: receiving again after"
			     " %.1f s\n",
			     call_peeruri(e->call), gap / 1000.0);
		e->ts_rx      = now;
		e->gap_logged = false;
		return;
	}

	if (gap >= GAP_LOG && !e->gap_logged) {
		info("call quality: %s: no packets received for %.1f s\n",
		     call_peeruri(e->call), gap / 1000.0);
		e->gap_logged = true;
	}
}


static void quality_log(const struct entry *e, enum sl_quality old)
{
	const struct sl_stats *s = &e->stats;

	if (s->quality == old)
		return;

	info("call quality: %s: %s -> %s (loss %.1f%%, jitter %.1f ms,"
	     " rtt %.1f ms)\n",
	     call_peeruri(e->call), sl_quality_name(old),
	     sl_quality_name(s->quality), s->loss > 0 ? s->loss : 0.0,
	     s->rtcp.rx.jit / 1000.0, s->rtcp.rtt / 1000.0);
}


static enum sl_quality rate(const struct entry *e)
{
	const struct sl_stats *s = &e->stats;
	const uint32_t rtt	 = s->rtcp.rtt;	   /* [us] */
	const uint32_t jit	 = s->rtcp.rx.jit; /* [us] */

	if (!s->rx_packets)
		return SL_QUALITY_NONE;

	/* nothing received: no loss is counted and RTT/jitter are outdated */
	if (e->ts - e->ts_rx >= GAP_LOG)
		return SL_QUALITY_BAD;

	/* loss unknown (< 0): rate by RTT/jitter only */
	if (s->loss > 5.0 || rtt > 400000 || jit > 60000)
		return SL_QUALITY_BAD;
	if (s->loss > 1.0 || rtt > 200000 || jit > 30000)
		return SL_QUALITY_FAIR;

	return SL_QUALITY_GOOD;
}


/* A better rating has to be stable, then the worst rating seen during the
 * hold time is used */
static void quality_update(struct entry *e, enum sl_quality q)
{
	struct sl_stats *s = &e->stats;

	if (q != SL_QUALITY_NONE && q < s->quality) {
		e->better = max(e->better, q);
		if (++e->hold < QUALITY_HOLD)
			return;

		q = e->better;
	}

	s->quality = q;
	e->better  = SL_QUALITY_NONE;
	e->hold	   = 0;
}


static void entry_sample(struct entry *e)
{
	const struct audio *au	      = call_audio(e->call);
	const struct stream *strm     = audio_strm(au);
	const struct rtcp_stats *rtcp = stream_rtcp_stats(strm);
	struct sl_stats *s	      = &e->stats;
	struct sl_stats_hist *h	      = &s->hist;
	const enum sl_quality old     = s->quality;
	const uint32_t rx_old	      = s->rx_packets;
	const uint32_t rx_packets     = stream_metric_get_rx_n_packets(strm);
	const uint64_t now	      = tmr_jiffies();
	/* a peer that holds the call can stop sending (recvonly for us), so
	 * packets are only expected with sendrecv, like baresip's RTP timeout
	 */
	const bool recv = sdp_media_dir(stream_sdpmedia(strm)) == SDP_SENDRECV;

	/* the time since the last sample had the old rating */
	if (e->ts)
		h->quality_ms[old] += now - e->ts;
	e->ts = now;

	/* the receiver is released before the call is closed by an RTP
	 * timeout, keep the last sample */
	if (rx_old && !rx_packets)
		return;

	s->rx_packets	  = rx_packets;
	s->rx_bytes	  = stream_metric_get_rx_n_bytes(strm);
	s->rx_err	  = stream_metric_get_rx_n_err(strm);
	s->rx_avg_bitrate = stream_metric_get_rx_avg_bitrate(strm);
	s->tx_packets	  = stream_metric_get_tx_n_packets(strm);
	s->rx_bitrate	  = stream_metric_get_rx_bitrate(strm);
	s->tx_bitrate	  = stream_metric_get_tx_bitrate(strm);
	s->buffer	  = audio_jb_current_value(au);
	s->jbuf_valid	  = 0 == stream_jbuf_stats(strm, &s->jbuf);
	if (rtcp)
		s->rtcp = *rtcp;

	s->loss = recent_loss(e);
	gap_update(e, s->rx_packets != rx_old, recv, now);
	quality_update(e, rate(e));
	quality_log(e, old);

	if (s->jbuf_valid) {
		jbuf_add(e);
		worst_loss_update(e);
		if (s->rx_packets)
			val_add(&h->delay, s->jbuf.c_delay);
	}

	/* 0 until the first RTCP report */
	if (s->rtcp.rx.sent)
		val_add(&h->rx_jitter, s->rtcp.rx.jit);
	if (s->rtcp.tx.sent)
		val_add(&h->tx_jitter, s->rtcp.tx.jit);
	if (s->rtcp.rtt)
		val_add(&h->rtt, s->rtcp.rtt);
}


/* Get the entry of a call, a new call is added and sampled */
static struct entry *entry_get(const struct call *call)
{
	struct entry *e;

	if (!refs || !audio_strm(call_audio(call)))
		return NULL;

	e = entry_find(call);
	if (e)
		return e;

	e = mem_zalloc(sizeof(*e), entry_destructor);
	if (!e)
		return NULL;

	if (str_dup(&e->id, call_id(call))) {
		mem_deref(e);
		return NULL;
	}

	e->call			 = call;
	e->stats.hist.worst_loss = -1.0;
	/* packets can arrive before the first sample */
	e->ts_rx = tmr_jiffies();
	list_append(&entryl, &e->le, e);
	entry_sample(e);

	return e;
}


static bool call_exists(const struct entry *e)
{
	struct le *leu, *lec;

	LIST_FOREACH(uag_list(), leu)
	{
		LIST_FOREACH(ua_calls(leu->data), lec)
		{
			const struct call *call = lec->data;

			if (call == e->call && !str_cmp(call_id(call), e->id))
				return true;
		}
	}

	return false;
}


static void sample_handler(void *arg)
{
	struct le *le, *leu, *lec;
	(void)arg;

	tmr_start(&tmr, SAMPLE_INTERVAL, sample_handler, NULL);

	le = list_head(&entryl);
	while (le) {
		struct entry *e = le->data;
		le		= le->next;

		if (call_exists(e))
			entry_sample(e);
		else
			mem_deref(e);
	}

	LIST_FOREACH(uag_list(), leu)
	{
		LIST_FOREACH(ua_calls(leu->data), lec)
		(void)entry_get(lec->data);
	}
}


void sl_stats_init(void)
{
	if (refs++)
		return;

	list_init(&entryl);
	tmr_init(&tmr);
	tmr_start(&tmr, SAMPLE_INTERVAL, sample_handler, NULL);
}


void sl_stats_close(void)
{
	if (!refs || --refs)
		return;

	tmr_cancel(&tmr);
	list_flush(&entryl);
}


const struct sl_stats *sl_stats_get(const struct call *call)
{
	const struct entry *e = entry_get(call);

	return e ? &e->stats : NULL;
}


const struct sl_stats *sl_stats_update(const struct call *call)
{
	struct entry *e = entry_get(call);

	if (!e)
		return NULL;

	entry_sample(e);

	return &e->stats;
}


double sl_stats_avg(const struct sl_stats_val *val)
{
	return val && val->n ? (double)val->sum / val->n : 0.0;
}


const char *sl_quality_name(enum sl_quality quality)
{
	switch (quality) {

		case SL_QUALITY_GOOD:
			return "good";
		case SL_QUALITY_FAIR:
			return "fair";
		case SL_QUALITY_BAD:
			return "bad";
		default:
			return "none";
	}
}
