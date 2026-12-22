import audiointerface from "../templates/audiointerface.handlebars";
import { qs, on, dialog, render } from "../ui.js";
"use strict";
var audio_config = {};

window.ws_audio_init = function() {
  var ws_audio = new WebSocket("ws://" + window.ws_host + "/ws_audio");

  function RefreshEventListener() {
    on("#interface_driver", "change", function() {
      ws_audio.send(
        '{"command": "driver", "id": ' +
          parseInt(this.value) +
          "}"
      );
    });
    on("#interface_input", "change", function() {
      ws_audio.send(
        '{"command": "input", "id": ' +
          parseInt(this.value) +
          "}"
      );
    });
    on("#first_input_channel", "change", function() {
      ws_audio.send(
        '{"command": "first_input_channel", "id": ' +
          parseInt(this.value) +
          "}"
      );
    });
    on("#hw_input_volume", "change", function() {
      /* no sync from the server (keeps focus), so keep the config current */
      audio_config.hw_input_volume = parseInt(this.value);
      ws_audio.send(
        '{"command": "hw_input_volume", "id": ' +
          parseInt(this.value) +
          "}"
      );
    });
    on("#interface_output", "change", function() {
      ws_audio.send(
        '{"command": "output", "id": ' +
          parseInt(this.value) +
          "}"
      );
    });
    on("#buffer_ms", "change", function() {
      ws_audio.send(
        '{"command": "buffer_ms", "id": ' +
          parseInt(this.value) +
          "}"
      );
    });
  }

  ws_audio.onmessage = function(message) {
    audio_config = JSON.parse(message.data);
    var body = qs(".audiointerface-dialog .dialog-body");
    /* keeps keyboard/screen reader focus on the same control */
    render(body, audiointerface(audio_config));
    RefreshEventListener();
  };

  on("#btn-interface", "click", function() {
    var el = dialog({
      title: "Change audio device",
      message: audiointerface(audio_config),
      buttons: {
        reload: {
          label: "Reload",
          callback: function() {
            ws_audio.send('{"command": "reload"}');
            return false;
          },
        },
        close: {
          label: "Close",
          callback: function() {
            return true;
          },
        },
      },
    });
    el.classList.add("audiointerface-dialog");
    RefreshEventListener();
  });
};
