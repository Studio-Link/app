/**
 * @file slogging.c Local file logging
 *
 * Writes all baresip log messages to <conf_path>/logs/studio-link.0.log.
 * On every start the previous files are rotated and the last SL_LOG_KEEP
 * starts are kept (see sllog.h). A summary with statistics is logged for
 * every closed call.
 *
 * Copyright (C) 2026 studio-link.de
 */
#include <re.h>
#include <baresip.h>
#include <sllog.h>
#include <slstats.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <errno.h>
#ifdef WIN32
#include <share.h>
#endif


static FILE *log_fp = NULL;
/* Static (never freed): other threads may still be inside log_handler()
 * while the module is closed, see module_close() */
static mtx_t lock;
static once_flag lock_once = ONCE_FLAG_INIT;


static void lock_init(void)
{
	mtx_init(&lock, mtx_plain);
}


static const char *level_name(uint32_t level)
{
	static const char *names[] = {"DEBUG", "INFO", "WARN", "ERROR"};

	return names[MIN(level, RE_ARRAY_SIZE(names) - 1)];
}


/* May be called from any thread */
static void log_handler(uint32_t level, const char *msg)
{
	char ts[32] = "";
	time_t now = time(NULL);
	struct tm tm;
	size_t len;

	if (!msg)
		return;

#ifdef WIN32
	if (!localtime_s(&tm, &now))
#else
	if (localtime_r(&now, &tm))
#endif
		strftime(ts, sizeof(ts), "%Y-%m-%d %H:%M:%S", &tm);

	len = strlen(msg);

	mtx_lock(&lock);
	if (log_fp) {
		(void)fprintf(log_fp, "%s %-5s %s%s", ts, level_name(level),
			      msg,
			      (len && msg[len - 1] == '\n') ? "" : "\n");
		(void)fflush(log_fp);
	}
	mtx_unlock(&lock);
}


static struct log lg = {
	.h = log_handler,
};


static double loss_percent(uint32_t expected, int lost)
{
	/* the cumulative RTCP value is negative with duplicate packets */
	if (lost <= 0 || !expected)
		return 0.0;

	return 100.0 * lost / expected;
}


static int print_call_time(struct re_printf *pf, const uint32_t *sec)
{
	return re_hprintf(pf, "%u:%02u:%02u", *sec / 3600, *sec / 60 % 60,
			  *sec % 60);
}


static void network_summary(const struct sl_stats *st)
{
	const struct sl_stats_hist *h = &st->hist;
	const struct rtcp_stats *rtcp = &st->rtcp;

	if (st->jbuf_valid) {
		info("call summary:   rx loss: %u of %u (%.2f%%)\n",
		     h->lost, h->put + h->lost,
		     loss_percent(h->put + h->lost, (int)h->lost));
	}
	if (h->worst_loss > 0) {
		info("call summary:   rx loss worst 5 s: %.1f%% at %H\n",
		     h->worst_loss, print_call_time, &h->worst_at);
	}
	/* shorter ones are within the sample interval */
	if (h->gap_max >= 500) {
		info("call summary:   rx longest gap: %.1f s at %H\n",
		     h->gap_max / 1000.0, print_call_time, &h->gap_at);
	}

	/* tx as reported by the peer, empty if it never sent a report */
	if (rtcp->tx.sent) {
		info("call summary:   tx loss: %d of %u (%.2f%%)\n",
		     rtcp->tx.lost, rtcp->tx.sent,
		     loss_percent(rtcp->tx.sent, rtcp->tx.lost));
	}
	if (rtcp->tx.sent || rtcp->rx.sent) {
		info("call summary:   avg/max/last ms:"
		     " rx jitter %.1f/%.1f/%.1f, tx jitter %.1f/%.1f/%.1f,"
		     " rtt %.1f/%.1f/%.1f\n",
		     sl_stats_avg(&h->rx_jitter) / 1000.0,
		     h->rx_jitter.max / 1000.0, rtcp->rx.jit / 1000.0,
		     sl_stats_avg(&h->tx_jitter) / 1000.0,
		     h->tx_jitter.max / 1000.0, rtcp->tx.jit / 1000.0,
		     sl_stats_avg(&h->rtt) / 1000.0,
		     h->rtt.max / 1000.0, rtcp->rtt / 1000.0);
	}

	if (st->jbuf_valid) {
		info("call summary:   jitter buffer: delay avg/max/last"
		     " %.1f/%u/%u ms, %u late, %u late lost,"
		     " %u out of sequence, %u duplicates, %u overflows,"
		     " %u flushes\n",
		     sl_stats_avg(&h->delay), h->delay.max,
		     st->jbuf.c_delay, h->late, h->late_lost, h->oos,
		     h->dups, h->overflow, st->jbuf.n_flush);
	}

	info("call summary:   quality: good %.1f s, fair %.1f s,"
	     " bad %.1f s\n",
	     h->quality_ms[SL_QUALITY_GOOD] / 1000.0,
	     h->quality_ms[SL_QUALITY_FAIR] / 1000.0,
	     h->quality_ms[SL_QUALITY_BAD] / 1000.0);
}


/* Log a summary of a closed call, the counters are valid until the call is
 * destroyed (after the event) */
static void call_summary(const struct call *call, const char *reason)
{
	const struct audio *au = call_audio(call);
	const struct stream *strm = audio_strm(au);
	/* the rx codec is already reset when the call is closed */
	const struct aucodec *ac = audio_codec(au, true);
	const uint32_t dur = call_duration(call);
	const uint32_t tx_packets = stream_metric_get_tx_n_packets(strm);
	const uint32_t rx_packets = stream_metric_get_rx_n_packets(strm);
	const struct sl_stats *st;

	info("call summary: %s %s, id: %s, closed: %s\n",
	     call_is_outgoing(call) ? "outgoing to" : "incoming from",
	     call_peeruri(call), call_id(call),
	     str_isset(reason) ? reason : "normal");

	if (!dur && !tx_packets && !rx_packets) {
		info("call summary:   no media (not answered or failed)\n");
		return;
	}

	info("call summary:   duration: %H, tx codec: %s/%u/%u\n",
	     fmt_human_time, &dur, ac ? ac->name : "none",
	     ac ? ac->srate : 0, ac ? ac->ch : 0);

	info("call summary:   tx: %u packets, %u bytes, avg %.1f kbit/s,"
	     " %u errors\n", tx_packets,
	     stream_metric_get_tx_n_bytes(strm),
	     stream_metric_get_tx_avg_bitrate(strm) / 1000.0,
	     stream_metric_get_tx_n_err(strm));

	st = sl_stats_update(call);
	if (!st)
		return;

	/* the counters of the stream are gone after an RTP timeout */
	info("call summary:   rx: %u packets, %u bytes, avg %.1f kbit/s,"
	     " %u errors\n", st->rx_packets, st->rx_bytes,
	     st->rx_avg_bitrate / 1000.0, st->rx_err);
	network_summary(st);
}


static void event_handler(enum bevent_ev ev, struct bevent *event, void *arg)
{
	const struct call *call;
	const char *reason;
	struct le *le;
	(void)arg;

	switch (ev) {

	case BEVENT_CALL_CLOSED:
		call = bevent_get_call(event);
		if (!call)
			break;

		/* baresip reports every local hangup without a reason as
		 * "Rejected by user", even if the call was established */
		reason = bevent_get_text(event);
		if (!str_cmp(reason, "Rejected by user"))
			reason = "local hangup";

		call_summary(call, reason);
		break;

	case BEVENT_SHUTDOWN:
		/* ua_destroy() frees active calls without a closed event */
		LIST_FOREACH(ua_calls(bevent_get_ua(event)), le) {
			call_summary(le->data, "Studio Link quit");
		}
		break;

	default:
		break;
	}
}


static int log_file_path(char *buf, size_t sz, const char *dir,
			 unsigned idx)
{
	if (re_snprintf(buf, sz, "%s/" SL_LOG_FILE_FMT, dir, idx) < 0)
		return ENOMEM;

	return 0;
}


/* Shift studio-link.N.log -> studio-link.N+1.log, drop the oldest */
static void log_rotate(const char *dir)
{
	char from[512], to[512];
	unsigned i;

	if (log_file_path(to, sizeof(to), dir, SL_LOG_KEEP - 1))
		return;

	(void)remove(to);

	for (i = SL_LOG_KEEP - 1; i > 0; i--) {
		if (log_file_path(from, sizeof(from), dir, i - 1) ||
		    log_file_path(to, sizeof(to), dir, i))
			return;

		/* Windows rename() fails if the target exists */
		(void)remove(to);
		(void)rename(from, to);
	}
}


static int module_init(void)
{
	char dir[256];
	char file[512];
	int err;

	err = conf_path_get(dir, sizeof(dir));
	if (err)
		return err;

	if (re_snprintf(dir + strlen(dir), sizeof(dir) - strlen(dir),
			"/" SL_LOG_DIR) < 0)
		return ENOMEM;

	if (!fs_isdir(dir)) {
		err = fs_mkdir(dir, 0700);
		if (err) {
			warning("slogging: mkdir %s failed (%m)\n", dir, err);
			return err;
		}
	}

	log_rotate(dir);

	err = log_file_path(file, sizeof(file), dir, 0);
	if (err)
		return err;

	call_once(&lock_once, lock_init);

#ifdef WIN32
	/* fs_fopen() uses fopen_s(), which opens without sharing: the
	 * webapp log download (and other readers) could not read the
	 * current log while it is open. Allow readers, deny writers. */
	log_fp = _fsopen(file, "w", _SH_DENYWR);
	err = log_fp ? 0 : errno;
#else
	err = fs_fopen(&log_fp, file, "w");
#endif
	if (err) {
		warning("slogging: open %s failed (%m)\n", file, err);
		return err;
	}

	log_register_handler(&lg);

	info("slogging: started (%s)\n", dir);
	info("slogging: Version %s (baresip %s)\n", SLVERSION,
	     BARESIP_VERSION);
	info("slogging: Machine %s/%s\n", sys_arch_get(), sys_os_get());
	info("slogging: Kernel %H\n", sys_kernel_get, NULL);
	info("slogging: Build %H\n", sys_build_get, NULL);
	info("slogging: Network %H\n", net_debug, baresip_network());

	sl_stats_init();
	err = bevent_register(event_handler, NULL);
	if (err)
		warning("slogging: no call summaries (%m)\n", err);

	return 0;
}


static int module_close(void)
{
	bevent_unregister(event_handler);
	sl_stats_close();
	log_unregister_handler(&lg);

	mtx_lock(&lock);
	if (log_fp) {
		(void)fclose(log_fp);
		log_fp = NULL;
	}
	mtx_unlock(&lock);

	return 0;
}


const struct mod_export DECL_EXPORTS(slogging) = {
	"slogging",
	"application",
	module_init,
	module_close
};
