/**
 * @file hwgain_mac.c System input volume, CoreAudio backend
 *
 * Copyright (C) 2026 studio-link.de
 */
#include <errno.h>
#include <stdbool.h>
#include <stdlib.h>
#include <CoreAudio/CoreAudio.h>
#include <portaudio.h>
#include <pa_mac_core.h>
#include "hwgain.h"

#ifndef ENOTSUP
#define ENOTSUP EOPNOTSUPP
#endif

/* kAudioObjectPropertyElementMain needs macOS 12 SDK, the value is 0 */
#define ELEMENT_MAIN 0


static AudioObjectPropertyAddress vol_addr(UInt32 element)
{
	AudioObjectPropertyAddress addr = {
		kAudioDevicePropertyVolumeScalar,
		kAudioDevicePropertyScopeInput,
		element
	};

	return addr;
}


static bool element_settable(AudioDeviceID id, UInt32 element)
{
	AudioObjectPropertyAddress addr = vol_addr(element);
	Boolean settable = false;

	if (!AudioObjectHasProperty(id, &addr))
		return false;

	if (AudioObjectIsPropertySettable(id, &addr, &settable) != noErr)
		return false;

	return settable;
}


static UInt32 input_channels(AudioDeviceID id)
{
	AudioObjectPropertyAddress addr = {
		kAudioDevicePropertyStreamConfiguration,
		kAudioDevicePropertyScopeInput,
		ELEMENT_MAIN
	};
	AudioBufferList *bl;
	UInt32 size = 0;
	UInt32 channels = 0;

	if (AudioObjectGetPropertyDataSize(id, &addr, 0, NULL, &size) != noErr
	    || !size)
		return 0;

	bl = malloc(size);
	if (!bl)
		return 0;

	if (AudioObjectGetPropertyData(id, &addr, 0, NULL, &size, bl) ==
	    noErr) {
		for (UInt32 i = 0; i < bl->mNumberBuffers; i++)
			channels += bl->mBuffers[i].mNumberChannels;
	}

	free(bl);

	return channels;
}


static int element_get(AudioDeviceID id, UInt32 element, float *vol)
{
	AudioObjectPropertyAddress addr = vol_addr(element);
	Float32 v = 0;
	UInt32 size = sizeof(v);

	if (AudioObjectGetPropertyData(id, &addr, 0, NULL, &size, &v) != noErr)
		return EIO;

	*vol = v;

	return 0;
}


static int element_set(AudioDeviceID id, UInt32 element, float vol)
{
	AudioObjectPropertyAddress addr = vol_addr(element);
	Float32 v = vol;

	if (AudioObjectSetPropertyData(id, &addr, 0, NULL, sizeof(v), &v) !=
	    noErr)
		return EIO;

	return 0;
}


int hwgain_coreaudio_get(PaStream *in_stream, int ch, float *vol)
{
	AudioDeviceID id = PaMacCore_GetStreamInputDevice(in_stream);
	UInt32 element;

	if (id == kAudioObjectUnknown)
		return ENOTSUP;

	if (element_settable(id, ELEMENT_MAIN))
		return element_get(id, ELEMENT_MAIN, vol);

	/* per-channel control, CoreAudio channel elements start at 1 */
	element = ch < 0 ? 1 : (UInt32)ch + 1;
	if (element_settable(id, element))
		return element_get(id, element, vol);

	return ENOTSUP;
}


int hwgain_coreaudio_set(PaStream *in_stream, int ch, int chc, float vol)
{
	AudioDeviceID id = PaMacCore_GetStreamInputDevice(in_stream);
	UInt32 first, last;
	bool done = false;
	int err = 0;

	if (id == kAudioObjectUnknown)
		return ENOTSUP;

	if (element_settable(id, ELEMENT_MAIN))
		return element_set(id, ELEMENT_MAIN, vol);

	if (ch < 0) {
		first = 1;
		last  = input_channels(id);
	}
	else {
		first = (UInt32)ch + 1;
		last  = first + (UInt32)(chc > 1 ? chc : 1) - 1;
	}

	for (UInt32 e = first; e <= last; e++) {
		if (!element_settable(id, e))
			continue;

		err |= element_set(id, e, vol);
		done = true;
	}

	if (!done)
		return ENOTSUP;

	return err ? EIO : 0;
}
