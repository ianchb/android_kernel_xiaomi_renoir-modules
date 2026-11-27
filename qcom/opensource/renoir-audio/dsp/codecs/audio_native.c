// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (c) 2017, 2020, The Linux Foundation. All rights reserved.
 */

#include <dsp/audio_service.h>
#include "audio_native_init.h"
#include <linux/kernel.h>
#include <linux/module.h>
#include "audio_utils.h"

spinlock_t enc_dec_lock;

static struct renoir_audio_services audio_native_services;

#define START_AUDIO_SERVICE(name) do { \
	ret = renoir_audio_service_start(&audio_native_services, name##_init, name##_exit); \
	if (ret) { \
		pr_err("%s: " #name " initialization failed: %d\n", __func__, ret); \
		goto fail; \
	} \
} while (0)

static int __init audio_native_init(void)
{
	int ret;

	spin_lock_init(&enc_dec_lock);
	START_AUDIO_SERVICE(aac_in);
	START_AUDIO_SERVICE(amrnb_in);
	START_AUDIO_SERVICE(amrwb_in);
	START_AUDIO_SERVICE(audio_aac);
	START_AUDIO_SERVICE(audio_alac);
	START_AUDIO_SERVICE(audio_amrnb);
	START_AUDIO_SERVICE(audio_amrwb);
	START_AUDIO_SERVICE(audio_amrwbplus);
	START_AUDIO_SERVICE(audio_ape);
	START_AUDIO_SERVICE(audio_evrc);
	START_AUDIO_SERVICE(audio_g711alaw);
	START_AUDIO_SERVICE(audio_g711mlaw);
	START_AUDIO_SERVICE(audio_effects);
	START_AUDIO_SERVICE(audio_mp3);
	START_AUDIO_SERVICE(audio_multiaac);
	START_AUDIO_SERVICE(audio_qcelp);
	START_AUDIO_SERVICE(audio_wma);
	START_AUDIO_SERVICE(audio_wmapro);
	START_AUDIO_SERVICE(evrc_in);
	START_AUDIO_SERVICE(g711alaw_in);
	START_AUDIO_SERVICE(g711mlaw_in);
	START_AUDIO_SERVICE(qcelp_in);
	return 0;
fail:
	renoir_audio_services_stop(&audio_native_services);
	return ret;
}

static void __exit audio_native_exit(void)
{
	renoir_audio_services_stop(&audio_native_services);
}

#undef START_AUDIO_SERVICE

module_init(audio_native_init);
module_exit(audio_native_exit);
MODULE_LICENSE("GPL v2");
MODULE_DESCRIPTION("Native Encoder/Decoder module");
