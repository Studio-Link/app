/**
 * @file hwgain.c System (hardware) input volume, host API dispatcher
 *
 * Copyright (C) 2026 studio-link.de
 */
#include <errno.h>
#include <portaudio.h>
#include "hwgain.h"

#ifndef ENOTSUP
#define ENOTSUP EOPNOTSUPP
#endif


static PaHostApiTypeId host_api_type(PaDeviceIndex dev)
{
	const PaDeviceInfo *dinfo = Pa_GetDeviceInfo(dev);
	const PaHostApiInfo *api;

	if (!dinfo)
		return paInDevelopment;

	api = Pa_GetHostApiInfo(dinfo->hostApi);
	if (!api)
		return paInDevelopment;

	return api->type;
}


int hwgain_get(PaDeviceIndex dev, PaStream *in_stream, int ch, float *vol)
{
	if (!vol)
		return EINVAL;

	switch (host_api_type(dev)) {

#ifdef __APPLE__
	case paCoreAudio:
		if (!in_stream)
			return ENOTSUP;
		return hwgain_coreaudio_get(in_stream, ch, vol);
#endif
#ifdef WIN32
	case paWASAPI:
		return hwgain_wasapi_get(dev, vol);
#endif
#ifdef SL_HAVE_PULSE
	case paPulseAudio:
		return hwgain_pulse_get(Pa_GetDeviceInfo(dev)->name, vol);
#endif
	default:
		(void)in_stream;
		(void)ch;
		return ENOTSUP;
	}
}


int hwgain_set(PaDeviceIndex dev, PaStream *in_stream, int ch, int chc,
	       float vol)
{
	if (vol < 0.0f)
		vol = 0.0f;
	if (vol > 1.0f)
		vol = 1.0f;

	switch (host_api_type(dev)) {

#ifdef __APPLE__
	case paCoreAudio:
		if (!in_stream)
			return ENOTSUP;
		return hwgain_coreaudio_set(in_stream, ch, chc, vol);
#endif
#ifdef WIN32
	case paWASAPI:
		return hwgain_wasapi_set(dev, vol);
#endif
#ifdef SL_HAVE_PULSE
	case paPulseAudio:
		return hwgain_pulse_set(Pa_GetDeviceInfo(dev)->name, vol);
#endif
	default:
		(void)in_stream;
		(void)ch;
		(void)chc;
		return ENOTSUP;
	}
}
