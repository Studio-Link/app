/**
 * @file hwgain.h System (hardware) input volume of the selected device
 *
 * Copyright (C) 2026 studio-link.de
 */

/*
 * Volume is a scalar 0.0 .. 1.0, the same value as the system sound settings
 * show. ch is the first input channel (0-based, < 0 means all channels),
 * chc the channel count used (1 mono, 2 stereo). The channel arguments only
 * matter for devices without a main volume control (CoreAudio per-channel).
 *
 * Returns 0 on success, ENOTSUP if the host API or device has no settable
 * input volume, otherwise an error code. Main thread only.
 */
int hwgain_get(PaDeviceIndex dev, PaStream *in_stream, int ch, float *vol);
int hwgain_set(PaDeviceIndex dev, PaStream *in_stream, int ch, int chc,
	       float vol);

/* backends */
#ifdef __APPLE__
int hwgain_coreaudio_get(PaStream *in_stream, int ch, float *vol);
int hwgain_coreaudio_set(PaStream *in_stream, int ch, int chc, float vol);
#endif
#ifdef WIN32
int hwgain_wasapi_get(PaDeviceIndex dev, float *vol);
int hwgain_wasapi_set(PaDeviceIndex dev, float vol);
#endif
#ifdef SL_HAVE_PULSE
int hwgain_pulse_get(const char *pa_name, float *vol);
int hwgain_pulse_set(const char *pa_name, float vol);
#endif
