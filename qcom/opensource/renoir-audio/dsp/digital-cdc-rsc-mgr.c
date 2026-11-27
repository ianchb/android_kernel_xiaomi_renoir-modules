// SPDX-License-Identifier: GPL-2.0-only
/* Copyright (c) 2019-2020, The Linux Foundation. All rights reserved.
 * Copyright (c) 2022 Qualcomm Innovation Center, Inc. All rights reserved.
 */
#include <linux/clk.h>
#include <linux/err.h>
#include <linux/list.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/slab.h>
#include <dsp/digital-cdc-rsc-mgr.h>

struct audio_hw_vote {
	struct list_head node;
	struct clk *clock;
	unsigned int users;
	unsigned int enabled;
};

static DEFINE_MUTEX(hw_vote_lock);
static LIST_HEAD(hw_votes);

static struct audio_hw_vote *audio_find_hw_vote(struct clk *clock)
{
	struct audio_hw_vote *vote;

	list_for_each_entry(vote, &hw_votes, node)
		if (vote->clock == clock)
			return vote;
	return NULL;
}

int digital_cdc_rsc_mgr_hw_vote_enable(struct clk *clock)
{
	struct audio_hw_vote *vote;
	bool added = false;
	int ret;

	if (IS_ERR_OR_NULL(clock))
		return clock ? PTR_ERR(clock) : -EINVAL;
	mutex_lock(&hw_vote_lock);
	vote = audio_find_hw_vote(clock);
	if (!vote) {
		vote = kzalloc(sizeof(*vote), GFP_KERNEL);
		if (!vote) {
			ret = -ENOMEM;
			goto out;
		}
		vote->clock = clock;
		list_add_tail(&vote->node, &hw_votes);
		added = true;
	}
	if (vote->users == UINT_MAX) {
		ret = -EOVERFLOW;
		goto out;
	}
	ret = clk_prepare_enable(clock);
	if (!ret) {
		vote->users++;
		vote->enabled++;
	} else if (added) {
		list_del(&vote->node);
		kfree(vote);
	}
out:
	mutex_unlock(&hw_vote_lock);
	return ret;
}
EXPORT_SYMBOL(digital_cdc_rsc_mgr_hw_vote_enable);

void digital_cdc_rsc_mgr_hw_vote_disable(struct clk *clock)
{
	struct audio_hw_vote *vote;

	mutex_lock(&hw_vote_lock);
	vote = audio_find_hw_vote(clock);
	if (!vote || !vote->users) {
		pr_err_ratelimited("audio: unbalanced hardware clock vote release\n");
		goto out;
	}
	vote->users--;
	if (vote->enabled > vote->users) {
		clk_disable_unprepare(clock);
		vote->enabled--;
	}
	if (!vote->users) {
		list_del(&vote->node);
		kfree(vote);
	}
out:
	mutex_unlock(&hw_vote_lock);
}
EXPORT_SYMBOL(digital_cdc_rsc_mgr_hw_vote_disable);

void digital_cdc_rsc_mgr_hw_vote_reset(struct clk *clock)
{
	struct audio_hw_vote *vote;
	int ret;

	mutex_lock(&hw_vote_lock);
	vote = audio_find_hw_vote(clock);
	if (!vote)
		goto out;
	/* Reapply only votes owned here; other clock consumers remain untouched. */
	while (vote->enabled) {
		clk_disable_unprepare(clock);
		vote->enabled--;
	}
	while (vote->enabled < vote->users) {
		ret = clk_prepare_enable(clock);
		if (ret) {
			pr_err_ratelimited("audio: restoring hardware clock vote failed: %d\n",
					   ret);
			break;
		}
		vote->enabled++;
	}
out:
	mutex_unlock(&hw_vote_lock);
}
EXPORT_SYMBOL(digital_cdc_rsc_mgr_hw_vote_reset);

static void __exit digital_cdc_rsc_mgr_exit(void)
{
	struct audio_hw_vote *vote, *next;

	list_for_each_entry_safe(vote, next, &hw_votes, node) {
		while (vote->enabled) {
			clk_disable_unprepare(vote->clock);
			vote->enabled--;
		}
		list_del(&vote->node);
		kfree(vote);
	}
}
module_exit(digital_cdc_rsc_mgr_exit);
MODULE_DESCRIPTION("Renoir audio hardware clock vote ownership");
MODULE_LICENSE("GPL v2");
