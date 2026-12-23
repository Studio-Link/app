/* SLVERSION is set by the build system */
#ifndef SLVERSION
#define SLVERSION "dev"
#endif
#ifndef SLPLUGIN
#include "FLAC/stream_encoder.h"
#endif

#ifdef SLPLUGIN
/*
 * effect/effect.c
 */
void effect_set_bypass(bool value);
#endif

enum ws_type {
	WS_BARESIP,
	WS_CALLS,
	WS_CONTACT,
	WS_CHAT,
	WS_METER,
	WS_CPU,
	WS_OPTIONS,
	WS_AUDIO
};

enum webapp_call_state {
	WS_CALL_OFF,
	WS_CALL_RINGING,
	WS_CALL_ON
};

enum {
	DICT_BSIZE = 32,
	MAX_LEVELS = 8,
};

struct webapp {
	struct websock_conn *wc_srv;
	struct le le;
	enum ws_type ws_type;
};

extern enum webapp_call_state webapp_call_status;
extern struct odict *webapp_calls;


char *webapp_provisioning_host(void);
uint16_t webapp_http_port(void);

enum sess_chmix {
	CH_STEREO,
	CH_MONO_L,
	CH_MONO_R
};

struct session {
	struct le le;
	struct ausrc_st *st_src;
	struct auplay_st *st_play;
	int32_t *dstmix;
	int8_t ch;
	bool run_src;
	bool run_play;
	struct call *call;
	bool stream; /* only used for standalone */
	bool local; /* only used for standalone */
	unsigned track;
	enum sess_chmix chmix;
	char *state;
	bool changed;
	double volume;
#ifdef SLPLUGIN
	bool run_auto_mix;
	bool bypass;
#else
	bool run_record;
	RE_ATOMIC bool rec_used; /* track had a call while recording */
	struct aubuf *aubuf;
	thrd_t record_thread;
	FLAC__StreamEncoder *flac;
	int16_t *sampv;
	FLAC__int32 *pcm;
	float *vumeter;
	FLAC__StreamMetadata *meta[2];
#endif
};

/*
 * sessions.c
 */
void webapp_sessions_init(void);
void webapp_sessions_close(void);
int webapp_session_delete(char * const sess_id, struct call *call);
void webapp_sessions_shutdown(struct ua *ua);
bool webapp_session_local_hangup(void);
unsigned webapp_call_update(struct call *call, char *state);
unsigned webapp_call_update_track(struct call *call, char *state,
				  unsigned want);
void webapp_call_error(const char *dial, int err);
int webapp_session_stop_stream(void);
struct call* webapp_session_get_call(char * const sess_id);
bool webapp_session_available(void);
bool webapp_session_available_track(unsigned track);
void webapp_session_chmix(char * const sess_id);
void webapp_session_volume(char * const sess_id, char * const volume);
void webapp_session_play_read(struct session *sess, int16_t *sampv,
		auplay_write_h *wh, size_t sampc, void *arg);

/*
 * account.c
 */
struct ua* webapp_get_main_ua(void);
struct ua* webapp_get_quick_ua(void);
struct ua* webapp_ua_current(void);
void webapp_ua_current_set(struct ua *ua);
int webapp_accounts_init(void);
void webapp_accounts_close(void);
void webapp_accounts_send(void);
const char *webapp_account_password(const char *user, const char *domain);
void webapp_account_add(struct odict *acc);
void webapp_account_delete(char *user, char *domain);
void webapp_account_current(void);
void webapp_account_status(const char *aor, bool status);

/*
 * contact.c
 */
int webapp_contacts_init(void);
void webapp_contacts_close(void);
void webapp_contact_add(const struct odict *contact);
void webapp_contact_delete(const char *sip);
const struct odict* webapp_contacts_get(void);

/*
 * option.c
 */
int webapp_options_init(void);
void webapp_options_close(void);
const struct odict* webapp_options_get(void);
void webapp_options_set(char *key, char *value);
char* webapp_options_getv(char *key, char *def);

/*
 * ws_*.c
 */
void webapp_ws_baresip(const struct websock_hdr *hdr,
		struct mbuf *mb, void *arg);
void webapp_ws_calls(const struct websock_hdr *hdr,
		struct mbuf *mb, void *arg);
void webapp_ws_contacts(const struct websock_hdr *hdr,
		struct mbuf *mb, void *arg);
void webapp_ws_chat(const struct websock_hdr *hdr,
		struct mbuf *mb, void *arg);
void webapp_ws_meter(const struct websock_hdr *hdr,
		struct mbuf *mb, void *arg);
void webapp_ws_options(const struct websock_hdr *hdr,
		struct mbuf *mb, void *arg);
void ws_meter_process(unsigned int ch, const float *in, unsigned long nframes);
void ws_meter_process_planar(unsigned int ch, const float *l, const float *r,
			     unsigned long nframes);
void webapp_ws_meter_init(void);
void webapp_ws_meter_close(void);
void webapp_ws_audio(const struct websock_hdr *hdr,
		struct mbuf *mb, void *arg);
void webapp_ws_audio_sync(void);

/*
 * websocket.c
 */
void ws_send_all(enum ws_type ws_type, char *str);
void ws_send_all_b(enum ws_type ws_type, struct mbuf *mb);
void ws_send_json(enum ws_type type, const struct odict *o);
void srv_websock_close_handler(int err, void *arg);
int webapp_ws_handler(struct http_conn *conn, enum ws_type type,
		                const struct http_msg *msg,
				websock_recv_h *recvh);
void webapp_ws_init(void);
void webapp_ws_close(void);

/*
 * utils.c
 */
void webapp_odict_add(struct odict *og, const struct odict *src);
int webapp_write_file(char *string, char *filename);
int webapp_write_file_json(struct odict *json, char *filename);
int webapp_load_file(struct mbuf *mb, char *filename);
struct call* webapp_get_call(char *sid);
bool webapp_active_calls(void);

/*
 * slaudio module
 */
const struct odict* slaudio_get_interfaces(void);
void slaudio_record_set(bool status);
void slaudio_record_open_folder(void);
void slaudio_monorecord_set(bool status);
void slaudio_monostream_set(bool status);
void slaudio_mute_set(bool status);
void slaudio_monitor_set(bool status);
int slaudio_reset(void);
void slaudio_set_driver(int value);
void slaudio_set_input(int value);
void slaudio_set_first_input_channel(int value);
void slaudio_set_hw_input_volume(int percent);
void slaudio_set_output(int value);
void slaudio_set_buffer(int value);

