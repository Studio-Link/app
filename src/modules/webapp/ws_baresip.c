#include <limits.h>
#include <re.h>
#include <baresip.h>
#include <slua.h>
#include "webapp.h"

#define SIP_EMPTY "{ \"callback\": \"CLOSED\",\
	\"message\": \"SIP Number Empty\" }"

#define SIP_MAX_CALLS "{ \"callback\": \"CLOSED\",\
	\"message\": \"Max Calls reached...\" }"

#define SIP_TRACK_BUSY "{ \"callback\": \"CLOSED\",\
	\"message\": \"Track is not available\" }"

static void sip_delete(struct odict *cmd, const struct odict_entry *e)
{
	char user[50] = {0};
	char domain[70] = {0};
	const char *s;

	e = odict_lookup(cmd, "user");
	s = odict_entry_str(e);
	if (!s)
		return;
	str_ncpy(user, s, sizeof(user));

	e = odict_lookup(cmd, "domain");
	s = odict_entry_str(e);
	if (!s)
		return;
	str_ncpy(domain, s, sizeof(domain));

	webapp_account_delete(user, domain);
	warning("delete executed\n");
	webapp_accounts_send();
}


/* Replace an account. The webui does not know the password, so the stored one
 * is kept if there is no new one */
static void sip_edit(struct odict *cmd)
{
	char user[50] = {0};
	char domain[70] = {0};
	const char *pass;

	if (!odict_string(cmd, "old_user") || !odict_string(cmd, "old_domain"))
		return;

	str_ncpy(user, odict_string(cmd, "old_user"), sizeof(user));
	str_ncpy(domain, odict_string(cmd, "old_domain"), sizeof(domain));

	/* everything left in cmd is stored as account parameter */
	odict_entry_del(cmd, "old_user");
	odict_entry_del(cmd, "old_domain");

	if (!str_isset(odict_string(cmd, "password"))) {
		odict_entry_del(cmd, "password");

		pass = webapp_account_password(user, domain);
		if (pass)
			odict_entry_add(cmd, "password", ODICT_STRING, pass);
	}

	webapp_account_delete(user, domain);
	webapp_account_add(cmd);
	webapp_accounts_send();
}


void webapp_ws_baresip(const struct websock_hdr *hdr,
				     struct mbuf *mb, void *arg)
{
	(void)hdr;
	(void)arg;
	struct odict *cmd = NULL;
	const struct odict_entry *e = NULL;
	struct call *call = NULL;
	int err = 0;

	err = json_decode_odict(&cmd, DICT_BSIZE, (const char *)mbuf_buf(mb),
			mbuf_get_left(mb), MAX_LEVELS);
	if (err)
		goto out;

	e = odict_lookup(cmd, "command");
	if (!e)
		goto out;

	if (!str_cmp(odict_entry_str(e), "call")) {
		e = odict_lookup(cmd, "dial");
		if (!str_cmp(odict_entry_str(e), "")) {
			ws_send_all(WS_CALLS, SIP_EMPTY);
		}
		else {
			uint64_t num = 0;
			unsigned track = 0;

			/* optional: call out on this track (plugin track) */
			if (odict_get_number(cmd, &num, "track") &&
			    num <= UINT_MAX)
				track = (unsigned)num;

			if (!webapp_session_available_track(track)) {
				ws_send_all(WS_CALLS, track ? SIP_TRACK_BUSY :
					    SIP_MAX_CALLS);
				goto out;
			}

			err = sl_ua_connect(webapp_ua_current(), &call,
					odict_entry_str(e));
			if (err) {
				webapp_call_error(odict_entry_str(e), err);
				goto out;
			}
			webapp_call_update_track(call, "Outgoing", track);
		}
	}
	else if (!str_cmp(odict_entry_str(e), "addsip")) {
		webapp_account_add(cmd);
		webapp_accounts_send();
	}
	else if (!str_cmp(odict_entry_str(e), "editsip")) {
		sip_edit(cmd);
	}
	else if (!str_cmp(odict_entry_str(e), "deletesip")) {
		sip_delete(cmd, e);
	}
	else if (!str_cmp(odict_entry_str(e), "uagcurrent")) {
		char aorfind[100] = {0};

		e = odict_lookup(cmd, "aor");
		if (!e)
			goto out;
		snprintf(aorfind, sizeof(aorfind), "sip:%s",
			 odict_entry_str(e));
		webapp_ua_current_set(uag_find_aor(aorfind));
		webapp_account_current();
		webapp_accounts_send();
	}

out:
	mem_deref(cmd);
}
