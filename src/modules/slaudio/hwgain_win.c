/**
 * @file hwgain_win.c System input volume, WASAPI backend
 *
 * Copyright (C) 2026 studio-link.de
 */
#define COBJMACROS
#include <errno.h>
#include <stdbool.h>
#include <windows.h>
#include <mmdeviceapi.h>
#include <endpointvolume.h>
#include <portaudio.h>
#include <pa_win_wasapi.h>
#include "hwgain.h"

#ifndef ENOTSUP
#define ENOTSUP EOPNOTSUPP
#endif

/* local copy, avoids INITGUID/uuid.lib differences between MSVC and MinGW */
static const GUID sl_IID_IAudioEndpointVolume = {
	0x5cdf2c82, 0x841e, 0x4546,
	{0x97, 0x22, 0x0c, 0xf7, 0x40, 0x78, 0x22, 0x9a}
};


static int endpoint_open(PaDeviceIndex dev, IAudioEndpointVolume **epv,
			 bool *co_init)
{
	IMMDevice *immdev = NULL;
	HRESULT hr;

	*co_init = false;

	hr = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
	if (SUCCEEDED(hr))
		*co_init = true; /* S_OK or S_FALSE, needs CoUninitialize */
	else if (hr != RPC_E_CHANGED_MODE)
		return EIO;

	/* owned by PortAudio, no AddRef/Release */
	if (PaWasapi_GetIMMDevice(dev, (void **)&immdev) != paNoError ||
	    !immdev)
		goto notsup;

	hr = IMMDevice_Activate(immdev, &sl_IID_IAudioEndpointVolume,
				CLSCTX_ALL, NULL, (void **)epv);
	if (FAILED(hr) || !*epv)
		goto notsup;

	return 0;

notsup:
	if (*co_init)
		CoUninitialize();
	*co_init = false;
	return ENOTSUP;
}


static void endpoint_close(IAudioEndpointVolume *epv, bool co_init)
{
	if (epv)
		IAudioEndpointVolume_Release(epv);
	if (co_init)
		CoUninitialize();
}


int hwgain_wasapi_get(PaDeviceIndex dev, float *vol)
{
	IAudioEndpointVolume *epv = NULL;
	bool co_init;
	float v = 0;
	int err;

	err = endpoint_open(dev, &epv, &co_init);
	if (err)
		return err;

	if (FAILED(IAudioEndpointVolume_GetMasterVolumeLevelScalar(epv, &v)))
		err = EIO;
	else
		*vol = v;

	endpoint_close(epv, co_init);

	return err;
}


int hwgain_wasapi_set(PaDeviceIndex dev, float vol)
{
	IAudioEndpointVolume *epv = NULL;
	bool co_init;
	int err;

	err = endpoint_open(dev, &epv, &co_init);
	if (err)
		return err;

	if (FAILED(IAudioEndpointVolume_SetMasterVolumeLevelScalar(epv, vol,
								    NULL)))
		err = EIO;

	endpoint_close(epv, co_init);

	return err;
}
