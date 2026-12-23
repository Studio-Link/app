/**
 * @file slstats.h Studio Link network statistics of the active calls
 *
 * Include after re.h and baresip.h, only use it from the re main thread
 *
 * Copyright (C) 2026 studio-link.de
 */
#ifndef SLSTATS_H
#define SLSTATS_H

/** Network quality rating */
enum sl_quality {
	SL_QUALITY_NONE = 0,  /**< No RTP received yet */
	SL_QUALITY_GOOD,
	SL_QUALITY_FAIR,
	SL_QUALITY_BAD,
};

struct sl_stats_val {
	uint64_t sum;
	uint32_t n;
	uint32_t max;
};

/** History of a whole call */
struct sl_stats_hist {
	/* jitter buffer counters, not reset by a flush */
	uint32_t put;
	uint32_t lost;
	uint32_t late;
	uint32_t late_lost;
	uint32_t oos;
	uint32_t dups;
	uint32_t overflow;

	struct sl_stats_val rx_jitter;  /**< [us] */
	struct sl_stats_val tx_jitter;  /**< [us] */
	struct sl_stats_val rtt;        /**< [us] */
	struct sl_stats_val delay;      /**< Jitter buffer delay in [ms] */

	double worst_loss;     /**< Worst rx loss of 5 s [%], < 0: unknown */
	uint32_t worst_at;     /**< Call time in [s] */
	uint32_t gap_max;      /**< Longest time without rx packets in [ms] */
	uint32_t gap_at;       /**< Call time in [s] */
	uint64_t quality_ms[SL_QUALITY_BAD + 1]; /**< Time per rating */
};

struct sl_stats {
	uint32_t rx_packets;
	uint32_t tx_packets;
	uint32_t rx_bytes;
	uint32_t rx_err;
	double rx_avg_bitrate;    /**< Average bitrate in [bit/s]          */
	uint32_t rx_bitrate;      /**< Current bitrate in [bit/s]          */
	uint32_t tx_bitrate;      /**< Current bitrate in [bit/s]          */
	uint64_t buffer;          /**< Receive audio buffer in [ms]        */
	struct rtcp_stats rtcp;   /**< As of the last RTCP report          */
	bool jbuf_valid;          /**< Jitter buffer statistics available  */
	struct jbuf_stat jbuf;    /**< Counters are reset by a flush       */
	double loss;              /**< Recent rx loss in [%], < 0: unknown */
	enum sl_quality quality;  /**< Rating, a better one is delayed     */
	struct sl_stats_hist hist;
};

/** Start sampling the active calls, or add a reference if started */
void sl_stats_init(void);

/** Release a reference, the last one stops the sampling */
void sl_stats_close(void);

/**
 * Get the statistics of a call
 *
 * @param call Call object
 *
 * @return Statistics (valid until the next main loop run), NULL if the call
 *         has no audio stream or sampling is not started
 */
const struct sl_stats *sl_stats_get(const struct call *call);

/**
 * Sample a call now, to include the time since the last regular sample
 * (e.g. if the call is closed), and get the statistics. The last sample is
 * kept if baresip already released the receiver (RTP timeout).
 *
 * @param call Call object
 *
 * @return Statistics, see sl_stats_get()
 */
const struct sl_stats *sl_stats_update(const struct call *call);

/** Average of a sampled value, 0 without samples */
double sl_stats_avg(const struct sl_stats_val *val);

/** Name of a quality rating ("none", "good", "fair" or "bad") */
const char *sl_quality_name(enum sl_quality quality);

#endif /* SLSTATS_H */
