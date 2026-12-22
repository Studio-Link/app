import addcontact from "../templates/addcontact.handlebars";
import keyboard from "../templates/keyboard.handlebars";
import activecalls from "../templates/activecalls.handlebars";
import idletracks from "../templates/idletracks.handlebars";
import { Dropdown } from "bootstrap";
import { qs, on, render, onEnter, dialog, hideDialog, notify, serializeForm, validateForm } from "../ui.js";
'use strict';

var ws_calls_dropdown_open = 0;

/* Sliding window (~10 s at 250 ms reports) for the recent packet loss rate */
const NETSTATUS_WINDOW = 40;
/* A better rating is only shown after it held for ~5 s (20 reports),
 * a worse rating is shown immediately */
const NETSTATUS_HOLD = 20;
const NETSTATUS_RANK = { "netstatus-good": 0, "netstatus-fair": 1,
			 "netstatus-bad": 2 };
var netstatus_history = {};
var netstatus_shown = {};

/* Plugin: tracks owned by a plugin instance (from STATS) and tracks with a
 * call (from the calls list), the difference is shown as empty slots.
 * inslot is the meter slot of the plugin instance input (sess->ch). */
var instance_tracks = [];
var call_tracks = new Set();
var idletracks_shown = null;

function idletracks_update() {
	const idle = instance_tracks.filter((t) => !call_tracks.has(t.track));
	const key = idle.map((t) => t.track + ":" + t.inslot).join(",");

	if (key === idletracks_shown)
		return;

	idletracks_shown = key;
	render(qs("#idletracks"), idletracks(idle));
	if (window.ws_baresip_uag_fill)
		window.ws_baresip_uag_fill();
}

function fmt_kbit(bps) {
	return (bps / 1000).toFixed(0) + " kbit/s";
}

function fmt_ms_us(us) {
	return (us / 1000).toFixed(1) + " ms";
}

/* Recent loss rate in percent, from jitter buffer counters (received
 * frames vs. frames missing at playout). Frames dropped as too late
 * (late_lost) are already counted in lost, when the buffer played past
 * them, so they must not be added again. */
function netstatus_loss(t) {
	let h = netstatus_history[t.track];
	if (!h || !t.jbuf || !t.active) {
		h = netstatus_history[t.track] = [];
		if (!t.jbuf || !t.active)
			return null;
	}

	const lost = t.jbuf.lost;
	/* counters reset (new call) */
	if (h.length && (t.jbuf.put < h[h.length-1].put ||
			lost < h[h.length-1].lost))
		h.length = 0;

	h.push({ put: t.jbuf.put, lost: lost });
	if (h.length > NETSTATUS_WINDOW)
		h.shift();

	const put = h[h.length-1].put - h[0].put;
	const dlost = h[h.length-1].lost - h[0].lost;
	if (put + dlost <= 0)
		return null;

	return 100 * dlost / (put + dlost);
}

function netstatus_quality(t, loss) {
	/* no RTP received yet */
	if (!t.active || !t.rx_packets)
		return { cls: "netstatus-none", text: "no data" };

	/* loss unknown (no jitter buffer stats): rate by RTT/jitter only */
	if (loss === null)
		loss = 0;

	const rtt = t.rtt || 0;        /* us */
	const jit = t.rx_jitter || 0;  /* us */

	if (loss > 5 || rtt > 400000 || jit > 60000)
		return { cls: "netstatus-bad", text: "bad" };
	if (loss > 1 || rtt > 200000 || jit > 30000)
		return { cls: "netstatus-fair", text: "fair" };

	return { cls: "netstatus-good", text: "good" };
}

function netstatus_smooth(track, q) {
	let s = netstatus_shown[track];

	if (!s || !(q.cls in NETSTATUS_RANK) ||
	    !(s.q.cls in NETSTATUS_RANK) ||
	    NETSTATUS_RANK[q.cls] >= NETSTATUS_RANK[s.q.cls]) {
		netstatus_shown[track] = { q: q, better: null, count: 0 };
		return q;
	}

	/* better than shown: wait until it is stable, then show the worst
	 * rating seen during the hold time */
	if (!s.better || NETSTATUS_RANK[q.cls] > NETSTATUS_RANK[s.better.cls])
		s.better = q;

	if (++s.count >= NETSTATUS_HOLD) {
		const b = s.better;
		netstatus_shown[track] = { q: b, better: null, count: 0 };
		return b;
	}

	return s.q;
}

function netstatus_update(t) {
	const el = qs("#netstatus" + t.track);
	if (!el)
		return;

	const loss = netstatus_loss(t);
	const q = netstatus_smooth(t.track, netstatus_quality(t, loss));

	const icon = el.querySelector(".netstatus-icon");
	if (icon) {
		icon.classList.remove("netstatus-none", "netstatus-good",
				      "netstatus-fair", "netstatus-bad");
		icon.classList.add(q.cls);
	}

	const label = el.querySelector(".netstatus-label");
	if (label)
		label.textContent = "Network quality: " + q.text;

	const set = (key, val) => {
		const td = el.querySelector('[data-stat="' + key + '"]');
		if (td)
			td.textContent = val;
	};

	if (!t.active) {
		el.querySelectorAll("[data-stat]").forEach(
			(td) => td.textContent = "-");
		set("quality", q.text);
		return;
	}

	set("quality", q.text + (loss !== null ?
		" (" + loss.toFixed(1) + " % loss)" : ""));
	set("rtt", t.rtt ? fmt_ms_us(t.rtt) : "-");
	set("bitrate", fmt_kbit(t.rx_bitrate) + " / " +
		fmt_kbit(t.tx_bitrate));
	set("packets", t.rx_packets + " / " + t.tx_packets);
	set("lost", (t.rx_lost ?? "-") + " / " + (t.tx_lost ?? "-"));
	set("jitter", t.rx_jitter !== undefined ?
		fmt_ms_us(t.rx_jitter) + " / " + fmt_ms_us(t.tx_jitter) : "-");
	set("buffer", t.buffer + " ms");

	const jb = t.jbuf;
	if (jb) {
		set("jb_delay", jb.delay + " ms");
		set("jb_jitter", jb.jitter + " ms");
		set("jb_skew", jb.skew + " ms");
		set("jb_packets", jb.packets);
		set("jb_lost", jb.lost);
		set("jb_late", jb.late + " / " + jb.late_lost);
		set("jb_oos", jb.oos + " / " + jb.dups);
		set("jb_overflow", jb.overflow + " / " + jb.flush);
	}
}

/* Open dialogs and toasts that belong to a call: { key, incoming, close } */
var call_popups = [];

/* Close the popups of calls that are gone, and the toasts of calls that are
 * not ringing anymore */
function call_popups_update(calls) {
	call_popups = call_popups.filter(function(p) {
		const call = calls[p.key];

		if (call && (!p.incoming || call.state == "Incoming"))
			return true;

		p.close();
		return false;
	});
}

/* Contact name or Studio Link ID of a caller */
function caller_name(uri) {
	const match = uri.match(/sip:(.+@studio\.link)/);
	if (!match)
		return uri;

	const contact = Object.values(window.ws_contacts_list || {})
		.find((c) => c.sip == match[1]);

	return contact ? contact.name : match[1];
}

/* Show the card of a ringing call, but never interrupt the user while a
 * dialog is open or a form field is used (the toast links to the tracks) */
function show_incoming(key) {
	const active = document.activeElement;

	if (qs(".modal") || (active && active.matches("input, textarea, select")))
		return;

	if (qs("#view-tracks").hidden)
		location.hash = "#tracks";

	const card = qs("#track" + key);
	if (card)
		card.scrollIntoView({ block: "nearest" });
}

window.ws_calls_init = function() {

	function RefreshEventListener() {

        if (ws_calls_dropdown_open) {
            var e = document.getElementById("dropdown"+ws_calls_dropdown_open);
            if (e) {
                Dropdown.getOrCreateInstance(e).show();
                e.scrollIntoView();
            }
        }

        on('.dropdown', 'hide.bs.dropdown', function () {
            ws_calls_dropdown_open = 0;
        });

        // Bootstrap 5 closes dropdowns on clicks inside the menu; keep the
        // Bootstrap 4 behaviour of leaving it open for the buffer/volume forms.
        on('.dropdown-menu form', 'click', function (e) {
            e.stopPropagation();
        });

		on(".netstatus", "keydown", function(e) {
			if (e.key === "Escape")
				this.classList.add("netstatus-dismissed");
		});
		on(".netstatus", "focusout", function() {
			this.classList.remove("netstatus-dismissed");
		});
		on(".netstatus", "mouseleave", function() {
			this.classList.remove("netstatus-dismissed");
		});

		on(".hangup", "click", function() {
			ws_calls.send('{"command": "hangup", "key": "'+
				this.dataset.key+'"}');
		});

		on(".accept", "click", function() {
			ws_calls.send(JSON.stringify({
				command: "accept",
				key: this.dataset.key
			}));
		});

		on(".chmix", "click", function() {
			ws_calls.send('{"command": "chmix", "key": "'+
				this.dataset.key+'"}');
		});

		on(".volume", "change", function() {
			ws_calls.send('{"command": "volume", "key": "'+
				this.dataset.key+'", "value": "'+this.value+'" }');
            ws_calls_dropdown_open = this.dataset.key;
		});

		on(".keyboard", "click", function() {
			var call = this.dataset.key;
			var el = dialog({
				title: "DTMF Keyboard",
				message: keyboard(),
				buttons: {
					close: {
						label: 'Cancel',
						callback: function() {
							return true;
						}
					}
				}
			}
			);
			call_popups.push({
				key: call,
				incoming: false,
				close: () => hideDialog(el)
			});
			on(".btn-dtmf", "click", function() {
				ws_calls.send('{"command": "dtmf", "tone": "'+
					this.textContent.trim() +'", "key": "'+ call +'"}');
			});
		});


		on(".addcontactshort", "click", function() {                             
			dialog({       
				title: "Add Contact",                                          
				message: addcontact({sip: this.dataset.key}),          
				buttons: {     
					close: {                                               
						label: 'Cancel',                               
						callback: function() {                         
							return true;                           
						}                                              
					},     
					success: {                                             
						label: "Save",                                 
						className: "btn-success btn-formaddcontact",                      
						callback: function () {                        
							if (validateForm(qs("#formaddcontact"))) {
								window.ws_contacts.send(JSON.stringify(serializeForm(qs("#formaddcontact"))));                                                     
							} else {                               
								return false;                  
							}                                      
						}                                              
					}      
				}              
			}                      
			);
			onEnter('#formaddcontact-name, #formaddcontact-sip', function() {
				qs('.btn-formaddcontact').click();
			});
		}); 

	}


	function ws_calls_notification(caller) {
		if (!("Notification" in window)) {
			//alert("This browser does not support desktop notification");
		} else if (Notification.permission === "granted") {
			var notification = new Notification("Studio Link call: " + caller);
			notification.onclick = function() {
				window.focus();
			};
		} else if (Notification.permission !== 'denied') {
			Notification.requestPermission(function (permission) {
				// Nothing todo
			});
		}
	}

	var ws_calls = new WebSocket('ws://'+window.ws_host+'/ws_calls');

	ws_calls.onmessage = function (message) {
		var msg = JSON.parse(message.data);
		var established_calls = false;
		if (msg.callback == "INCOMING") {
			call_popups.push({
				key: msg.key,
				incoming: true,
				close: notify("Incoming call from " +
					caller_name(msg.peeruri), "success", {
					link: { href: "#tracks", label: "Show" },
					sticky: true
				})
			});
			ws_calls_notification(msg.peeruri);
			show_incoming(msg.key);

		} else if (msg.callback == "CLOSED") {

			/* its popups are closed with the next calls list */
			notify(msg.message ? "Call closed: " + msg.message : "Call closed", "warn");

		} else if (msg.callback == "STATS") {

			for (const t of msg.tracks) {
				netstatus_update(t);
			}

			instance_tracks = msg.tracks
				.filter((t) => t.instance && !t.call)
				.map((t) => ({ track: t.track, inslot: t.ch - 1 }));
			idletracks_update();

		} else {
            call_popups_update(msg);
            for (var key in msg) {
                /* plugin: ch is the playback slot (sess->ch + 1), the
                 * input of the plugin instance is the slot before */
                if (window.swvariant == "plugin") {
                    msg[key]['plugin'] = true;
                    msg[key]['inslot'] = msg[key]['ch'] - 1;
                }
                if (msg[key]['state'] == 'Established')	{
                    established_calls = true;
                }
                var match = msg[key]['peer'].match("sip:(.+@studio\.link)");
                if (!match)
                    continue;

                for (var contact in ws_contacts_list) {
                    msg[key]['contact'] = "";
                    if (match[1] == ws_contacts_list[contact]['sip']) {
                        msg[key]['contacthide'] = "d-none";
                        msg[key]['peer'] = ws_contacts_list[contact]['name'];
                    }
                }

                if (match[1] == 'echo@studio.link') {
                    msg[key]['contacthide'] = "d-none";
                    msg[key]['peer'] = 'echo';
                }

                if (match[1] == 'music@studio.link') {
                    msg[key]['contacthide'] = "d-none";
                    msg[key]['peer'] = 'music';
                }
            }

            if (established_calls) {
                window.callactive = true;
            } else {
                window.callactive = false;
            }

			call_tracks = new Set(Object.values(msg).map((c) => c.track));
			idletracks_update();

			render(qs("#activecalls"), activecalls(msg));
			RefreshEventListener();
		}
	};

	RefreshEventListener();
};
