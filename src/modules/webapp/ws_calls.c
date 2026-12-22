#include <re.h>
#include <baresip.h>
#include "webapp.h"

void webapp_ws_calls(const struct websock_hdr *hdr,
				     struct mbuf *mb, void *arg)
{
	(void)hdr;
	(void)arg;
	struct odict *cmd = NULL;
	struct call *call = NULL;
	const struct odict_entry *e = NULL;
	const struct odict_entry *key = NULL;
	int err = 0;

	err = json_decode_odict(&cmd, DICT_BSIZE, (const char *)mbuf_buf(mb),
			mbuf_get_left(mb), MAX_LEVELS);
	if (err)
	  	goto out;

	e = odict_lookup(cmd, "command");
	if (!e)
		goto out;

	key = odict_lookup(cmd, "key");
	if (!key)
		goto out;

	call = webapp_session_get_call(odict_entry_str(key));
	if (!call)
		goto out;

	if (!str_cmp(odict_entry_str(e), "accept")) {
		ua_answer(call_get_ua(call), call, VIDMODE_OFF);
	}
	else if (!str_cmp(odict_entry_str(e), "hangup")) {
		webapp_session_delete(odict_entry_str(key), NULL);
	}
	else if (!str_cmp(odict_entry_str(e), "chmix")) {
	 	webapp_session_chmix(odict_entry_str(key));
	}
	else if (!str_cmp(odict_entry_str(e), "volume")) {
		const char *value;

		e = odict_lookup(cmd, "value");
		value = odict_entry_str(e);
		if (!value)
			goto out;
		webapp_session_volume(odict_entry_str(key), (char *)value);
	}
	else if (!str_cmp(odict_entry_str(e), "dtmf")) {
		const char *tone;

		e = odict_lookup(cmd, "tone");
		tone = odict_entry_str(e);
		if (!tone || !tone[0])
			goto out;

		call_send_digit(call, tone[0]);
	}

out:
	mem_deref(cmd);
}
