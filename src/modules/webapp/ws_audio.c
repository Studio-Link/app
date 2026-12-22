/**
 * @file ws_audio.c Audio device websocket
 *
 * Copyright (C) 2018-2019 studio-link.de
 */
#include <re.h>
#include <baresip.h>
#include <string.h>
#include "webapp.h"


void webapp_ws_audio_sync(void)
{
#ifndef SLPLUGIN
	ws_send_json(WS_AUDIO, slaudio_get_interfaces());
#endif
}


void webapp_ws_audio(const struct websock_hdr *hdr,
		struct mbuf *mb, void *arg)
{
	(void)hdr;
	(void)arg;
#ifdef SLPLUGIN
	(void)mb;
#else
	struct odict *cmd = NULL;
	const struct odict_entry *e = NULL;
	int err;

	err = json_decode_odict(&cmd, DICT_BSIZE, (const char *)mbuf_buf(mb),
			mbuf_get_left(mb), MAX_LEVELS);
	if (err)
		goto out;

	e = odict_lookup(cmd, "command");
	if (!e)
		goto out;

	if (!str_cmp(odict_entry_str(e), "driver")) {
		e = odict_lookup(cmd, "id");
		slaudio_set_driver(odict_entry_int(e));
		goto out;
	}

	if (!str_cmp(odict_entry_str(e), "input")) {
		e = odict_lookup(cmd, "id");
		slaudio_set_input(odict_entry_int(e));
		goto out;
	}

	if (!str_cmp(odict_entry_str(e), "first_input_channel")) {
		e = odict_lookup(cmd, "id");
		slaudio_set_first_input_channel(odict_entry_int(e));
		goto out;
	}

	if (!str_cmp(odict_entry_str(e), "hw_input_volume")) {
		e = odict_lookup(cmd, "id");
		slaudio_set_hw_input_volume(odict_entry_int(e));
		goto out;
	}

	if (!str_cmp(odict_entry_str(e), "output")) {
		e = odict_lookup(cmd, "id");
		slaudio_set_output(odict_entry_int(e));
		goto out;
	}

	if (!str_cmp(odict_entry_str(e), "buffer_ms")) {
		e = odict_lookup(cmd, "id");
		slaudio_set_buffer(odict_entry_int(e));
		goto out;
	}

	if (!str_cmp(odict_entry_str(e), "reload")) {
		slaudio_reset();
		goto out;
	}

out:
	mem_deref(cmd);
#endif
}
