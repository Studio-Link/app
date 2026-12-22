#include <re.h>
#include <baresip.h>
#include <slcacert.h>
#include <string.h>
#include "webapp.h"

static struct tmr tmr;
static struct odict *accs = NULL;
static char filename[256] = "";
static struct http_req *req = NULL;
static struct http_cli *cli = NULL;
static struct ua *current_ua = NULL;


/* baresip 4.x has no "current UA" anymore, track it here */
struct ua *webapp_ua_current(void)
{
	struct le *le;

	for (le = list_head(uag_list()); le; le = le->next) {
		if (le->data == current_ua)
			return current_ua;
	}

	current_ua = list_ledata(list_head(uag_list()));

	return current_ua;
}


const struct odict* webapp_accounts_get(void) {
	return (const struct odict *)accs;
}


static int sip_register(const struct odict *o)
{
	struct le *le;
	char buf[512] = {0};
	char user[50] = {0};
	char password[50] = {0};
	char domain[50] = {0};
	char transport[4] = "udp";
	char opt[300] = {0};
	struct ua *ua = NULL;

	int err = 0;

	if (!o)
		return EINVAL;

	for (le = o->lst.head; le; le = le->next) {
		const struct odict_entry *e = le->data;

		if (odict_entry_type(e) != ODICT_STRING) {
			continue;
		}

		if (!str_cmp(odict_entry_key(e), "user")) {
			str_ncpy(user, odict_entry_str(e), sizeof(user));
		}
		else if (!str_cmp(odict_entry_key(e), "password")) {
			str_ncpy(password, odict_entry_str(e), sizeof(password));
		}
		else if (!str_cmp(odict_entry_key(e), "domain")) {
			str_ncpy(domain, odict_entry_str(e), sizeof(domain));
		}
		else if (!str_cmp(odict_entry_key(e), "transport")) {
			str_ncpy(transport, odict_entry_str(e), sizeof(transport));
		}
		else if (!str_cmp(odict_entry_key(e), "command")) {
			continue;
		}
		else if (!str_cmp(odict_entry_key(e), "status")) {
			continue;
		}
		else {
			size_t len = str_len(opt);

			re_snprintf(opt + len, sizeof(opt) - len, ";%s=%s",
					odict_entry_key(e), odict_entry_str(e));
		}
	}
	re_snprintf(buf, sizeof(buf),
			"<sip:%s@%s;transport=%s>;auth_pass=%s;%s",
			user, domain, transport, password, opt);
	err = ua_alloc(&ua, buf);
	if (err) {
		warning("apponair/account: ua_alloc failed for %s@%s (%m)\n",
			user, domain, err);
		return err;
	}
	ua_register(ua);

	return err;
}

void webapp_account_delete(char *user, char *domain)
{
        struct le *le;
        bool user_delete;

        if (!accs)
                return;

        for (le = accs->lst.head; le;) {
                char o_user[50] = {0};
                char o_domain[70] = {0};
                char aor[120];
                const struct odict_entry *o = le->data;
                const struct odict_entry *e;

                e = odict_lookup(odict_entry_object(o), "user");
                if (!e) {
                        le = le->next;
                        continue;
                }
                str_ncpy(o_user, odict_entry_str(e), sizeof(o_user));

                e = odict_lookup(odict_entry_object(o), "domain");
                if (!e) {
                        le = le->next;
                        continue;
                }

                str_ncpy(o_domain, odict_entry_str(e), sizeof(o_domain));

                if (!user)
                        user_delete = true; /* Delete only by domain selection */
                else
                        user_delete = !str_cmp(o_user, user);

                if (user_delete && !str_cmp(o_domain, domain)) {
                        odict_entry_del(accs, odict_entry_key(o));
                        re_snprintf(aor, sizeof(aor), "sip:%s@%s", o_user, o_domain);
                        struct ua *ua = uag_find_aor(aor);
                        if (ua == current_ua)
                                current_ua = NULL;
                        mem_deref(ua);
                        webapp_write_file_json(accs, filename);
                        info("webapp/account: delete user %s\n", aor);

                        if (user) 
                                break;

                        le = accs->lst.head;
                        continue;
                }
                le = le->next;
        }

}


void webapp_account_status(const char *aor, bool status)
{
	const struct odict_entry *e;
	const struct odict_entry *eg;
	struct le *le;
	char user[50] = {0};
	char domain[50] = {0};
	char aor_find[100] = {0};

	if (!accs)
		return;

	for (le = accs->lst.head; le; le = le->next) {
		eg = le->data;
		e = odict_lookup(odict_entry_object(eg), "user");
		if (!e)
			continue;
		str_ncpy(user, odict_entry_str(e), sizeof(user));

		e = odict_lookup(odict_entry_object(eg), "domain");
		if (!e)
			continue;
		str_ncpy(domain, odict_entry_str(e), sizeof(domain));
		re_snprintf(aor_find, sizeof(aor_find), "sip:%s@%s", user,
				domain);


		if (!str_cmp(aor_find, aor)) {
			if (odict_lookup(odict_entry_object(eg), "status"))
				odict_entry_del(odict_entry_object(eg), "status");
			odict_entry_add(odict_entry_object(eg), "status",
					ODICT_BOOL, status);
		}
	}
}


void webapp_account_add(struct odict *acc)
{
	sip_register(acc);
	webapp_odict_add(accs, acc);
	webapp_write_file_json(accs, filename);
}


void webapp_account_current(void)
{
	const struct odict_entry *e;
	const struct odict_entry *eg;
	char o_user[50] = {0};
	char o_domain[50] = {0};
	char aor_find[100] = {0};
	char aor_current[100] = {0};
	const char *uag = NULL;

	if (!accs)
		return;

	uag = account_aor(ua_account(webapp_ua_current()));
	if (!uag)
		return;
	re_snprintf(aor_current, sizeof(aor_current), "%s", uag);

	struct le *le;
	for (le = accs->lst.head; le; le = le->next) {
		eg = le->data;
		e = odict_lookup(odict_entry_object(eg), "user");
		if (!e)
			continue;
		str_ncpy(o_user, odict_entry_str(e), sizeof(o_user));

		e = odict_lookup(odict_entry_object(eg), "domain");
		if (!e)
			continue;
		str_ncpy(o_domain, odict_entry_str(e), sizeof(o_domain));

		re_snprintf(aor_find, sizeof(aor_find), "sip:%s@%s", o_user,
				o_domain);

		if (odict_lookup(odict_entry_object(eg), "current"))
			odict_entry_del(odict_entry_object(eg), "current");

		if (!str_cmp(aor_find, aor_current))
			odict_entry_add(odict_entry_object(eg), "current",
					ODICT_BOOL, true);
	}
}


static void http_resp_handler(int err, const struct http_msg *msg, void *arg)
{
	struct mbuf *mb = NULL;
	struct odict *o = NULL;
	const struct odict_entry *e;
	char message[8192] = {0};
	char user[50] = {0};
	char domain[50] = {0};
	(void)arg;

	if (!msg)
		goto out2;
	if (err)
		goto out2;


	mb = msg->mb;

	(void)re_snprintf(message, sizeof(message), "%b",
			mb->buf, mb->end);

	{
		/* first JSON object, '}' must follow the '{' */
		const char *start = strchr(message, '{');
		const char *end = start ? strchr(start, '}') : NULL;

		if (!end)
			goto out;

		err = json_decode_odict(&o, DICT_BSIZE, start,
				(size_t)(end - start) + 1, MAX_LEVELS);
		if (err)
			goto out;
	}

	e = odict_lookup(o, "user");
	str_ncpy(user, odict_entry_str(e), sizeof(user));

	e = odict_lookup(o, "domain");
	str_ncpy(domain, odict_entry_str(e), sizeof(domain));

        webapp_account_delete(user, domain);
        webapp_account_delete(NULL, "studio-link.de");
        webapp_account_delete(NULL, "studio.link");


	if (e) {
		webapp_account_add(o);
	}

out:
	mem_deref(o);
out2:
	return;
}


static void provisioning(void)
{
	char url[255] = {0};
	char host[] = "my.studio.link";
	char path[] = "api/v1/provisioning";
	struct config *cfg = conf_config();
	const struct network *net = baresip_network();

        re_snprintf(url, sizeof(url), "https://%s/%s/%s?version=%s",
                        host, path, cfg->sip.uuid, BARESIP_VERSION);


	sl_http_client_alloc(&cli, net_dnsc(net));

	http_request(&req, cli, "GET", url, http_resp_handler,
			NULL, NULL, NULL, NULL);

}

static void startup(void *arg)
{
	(void)arg;
	provisioning();
}

int webapp_accounts_init(void)
{
	char path[256] = "";
	struct mbuf *mb;
	int err = 0;

	mb = mbuf_alloc(8192);
	if (!mb)
		return ENOMEM;

	err = conf_path_get(path, sizeof(path));
	if (err)
		goto out;

	if (re_snprintf(filename, sizeof(filename),
				"%s/accounts.json", path) < 0)
		return ENOMEM;

	err = webapp_load_file(mb, filename);
	if (err) {
		err = odict_alloc(&accs, DICT_BSIZE);
	}
	else {
		err = json_decode_odict(&accs, DICT_BSIZE,
				(char *)mb->buf, mb->end, MAX_LEVELS);
	}
	if (err)
		goto out;


	tmr_init(&tmr);
	tmr_start(&tmr, 1000, startup, NULL);

	webapp_account_current();

out:
	mem_deref(mb);
	return err;
}


void webapp_accounts_close(void)
{
	tmr_cancel(&tmr);
	req = mem_deref(req);
	cli = mem_deref(cli);
	webapp_write_file_json(accs, filename);
	accs = mem_deref(accs);
	current_ua = NULL;
}
