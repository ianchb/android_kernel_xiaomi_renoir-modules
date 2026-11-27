// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (c) 2017, 2019-2020 The Linux Foundation. All rights reserved.
 */

#include <dsp/audio_service.h>
#include <linux/kernel.h>
#include <linux/module.h>
#include "q6_init.h"

static struct renoir_audio_services audio_q6_services;

#define START_AUDIO_SERVICE(name) do { \
	ret = renoir_audio_service_start(&audio_q6_services, name##_init, name##_exit); \
	if (ret) { \
		pr_err("%s: " #name " initialization failed: %d\n", __func__, ret); \
		goto fail; \
	} \
} while (0)

static int __init audio_q6_init(void)
{
	int ret;

	START_AUDIO_SERVICE(adsp_err);
	START_AUDIO_SERVICE(q6core_uevent);
	START_AUDIO_SERVICE(audio_cal);
	START_AUDIO_SERVICE(rtac);
	START_AUDIO_SERVICE(adm);
	START_AUDIO_SERVICE(afe);
	START_AUDIO_SERVICE(spk_params);
	START_AUDIO_SERVICE(q6asm);
	START_AUDIO_SERVICE(q6lsm);
	START_AUDIO_SERVICE(voice);
	START_AUDIO_SERVICE(core);
	START_AUDIO_SERVICE(audio_slimslave);
	START_AUDIO_SERVICE(avtimer);
#ifdef CONFIG_MSM_CSPL
	START_AUDIO_SERVICE(crus_sp);
#endif
#ifdef CONFIG_ELUS_PROXIMITY
	START_AUDIO_SERVICE(elliptic_driver);
#endif
	START_AUDIO_SERVICE(msm_mdf);
	START_AUDIO_SERVICE(voice_mhi);
#ifdef CONFIG_MIUS_PROXIMITY
	START_AUDIO_SERVICE(mius_driver);
#endif
	return 0;
fail:
	renoir_audio_services_stop(&audio_q6_services);
	return ret;
}

static void __exit audio_q6_exit(void)
{
	renoir_audio_services_stop(&audio_q6_services);
}

#undef START_AUDIO_SERVICE

module_init(audio_q6_init);
module_exit(audio_q6_exit);
MODULE_DESCRIPTION("Q6 module");
MODULE_LICENSE("GPL v2");
