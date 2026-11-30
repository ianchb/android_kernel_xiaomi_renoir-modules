// SPDX-License-Identifier: GPL-2.0-only
/* Copyright (c) 2011-2014, 2017-2019 The Linux Foundation. All rights reserved.
 * Copyright (c) 2023 Qualcomm Innovation Center, Inc. All rights reserved.
 */

#include <linux/init.h>
#include <linux/module.h>
#include <linux/platform_device.h>
#include <linux/of_device.h>
#include <sound/core.h>
#include <sound/soc.h>
#include <sound/pcm.h>
#include "msm-pcm-hostless.h"

#define DRV_NAME "msm-pcm-hostless"

static int msm_pcm_hostless_prepare(struct snd_soc_component *component,
				    struct snd_pcm_substream *substream)
{
	struct snd_soc_pcm_runtime *rtd;

	if (!substream || !substream->runtime) {
		pr_err("%s: invalid params\n", __func__);
		return -EINVAL;
	}
	rtd = asoc_substream_to_rtd(substream);
	/* The DSP supplies playback samples on these links. ALSA's free-running
	 * mode allows START after PREPARE without a userspace write.
	 */
	if (substream->stream == SNDRV_PCM_STREAM_PLAYBACK &&
	    renoir_no_host_stream(rtd->dai_link->stream_name))
		substream->runtime->stop_threshold = substream->runtime->boundary;

	if (cpu_latency_qos_request_active(&substream->latency_pm_qos_req))
		cpu_latency_qos_remove_request(&substream->latency_pm_qos_req);
	return 0;
}

static struct snd_soc_component_driver msm_soc_hostless_component = {
	.name		= DRV_NAME,
	.open		= renoir_hostless_open,
	.pcm_construct	= renoir_hostless_construct,
	.prepare	= msm_pcm_hostless_prepare,
};

static int msm_pcm_hostless_probe(struct platform_device *pdev)
{

	pr_debug("%s: dev name %s\n", __func__, dev_name(&pdev->dev));
	return snd_soc_register_component(&pdev->dev,
				&msm_soc_hostless_component,
				NULL, 0);
}

static int msm_pcm_hostless_remove(struct platform_device *pdev)
{
	snd_soc_unregister_component(&pdev->dev);
	return 0;
}

static const struct of_device_id msm_pcm_hostless_dt_match[] = {
	{.compatible = "qcom,msm-pcm-hostless"},
	{}
};
MODULE_DEVICE_TABLE(of, msm_pcm_hostless_dt_match);

static struct platform_driver msm_pcm_hostless_driver = {
	.driver = {
		.name = "msm-pcm-hostless",
		.owner = THIS_MODULE,
		.of_match_table = msm_pcm_hostless_dt_match,
		.suppress_bind_attrs = true,
	},
	.probe = msm_pcm_hostless_probe,
	.remove = msm_pcm_hostless_remove,
};

module_platform_driver(msm_pcm_hostless_driver);

MODULE_DESCRIPTION("Hostless platform driver");
MODULE_LICENSE("GPL v2");
