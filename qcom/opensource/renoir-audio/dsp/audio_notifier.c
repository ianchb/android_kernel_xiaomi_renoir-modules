// SPDX-License-Identifier: GPL-2.0-only
/* Copyright (c) 2016, 2018, 2020 The Linux Foundation. All rights reserved. */

#include <linux/err.h>
#include <linux/list.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/notifier.h>
#include <linux/remoteproc/qcom_rproc.h>
#include <linux/slab.h>
#include <linux/soc/qcom/pdr.h>
#include <dsp/audio_notifier.h>

struct audio_domain {
	const char *ssr_name;
	struct notifier_block ssr_nb;
	void *ssr_handle;
	struct srcu_notifier_head clients;
	struct mutex event_lock;
	int id;
	bool valid;
	unsigned int state;
	unsigned int service;
};

struct audio_client {
	struct list_head node;
	struct notifier_block wrapper;
	struct notifier_block *notifier;
	struct audio_domain *domain;
	char *name;
};

static struct audio_domain audio_domains[AUDIO_NOTIFIER_MAX_DOMAINS] = {
	[AUDIO_NOTIFIER_ADSP_DOMAIN] = { .ssr_name = "lpass" },
	[AUDIO_NOTIFIER_MODEM_DOMAIN] = { .ssr_name = "mpss" },
};
static LIST_HEAD(audio_clients);
static DEFINE_MUTEX(audio_clients_lock);
static struct pdr_handle *audio_pdr;

static int audio_client_notify(struct notifier_block *nb,
			       unsigned long state, void *data)
{
	struct audio_client *client = container_of(nb, struct audio_client, wrapper);

	return client->notifier->notifier_call(client->notifier, state, data);
}

static void audio_domain_notify(struct audio_domain *domain, unsigned int state,
				unsigned int service)
{
	struct audio_notifier_cb_data data = {
		.service = service,
		.domain = domain->id,
	};

	mutex_lock(&domain->event_lock);
	if (!domain->valid || state != domain->state || service != domain->service) {
		domain->state = state;
		domain->service = service;
		domain->valid = true;
		srcu_notifier_call_chain(&domain->clients, state, &data);
	}
	mutex_unlock(&domain->event_lock);
}

static int audio_ssr_notify(struct notifier_block *nb,
			    unsigned long event, void *unused)
{
	struct audio_domain *domain = container_of(nb, struct audio_domain, ssr_nb);

	if (event == QCOM_SSR_AFTER_SHUTDOWN)
		audio_domain_notify(domain, AUDIO_NOTIFIER_SERVICE_DOWN,
				    AUDIO_NOTIFIER_SSR_SERVICE);
	else if (event == QCOM_SSR_AFTER_POWERUP &&
		 domain->id == AUDIO_NOTIFIER_MODEM_DOMAIN)
		audio_domain_notify(domain, AUDIO_NOTIFIER_SERVICE_UP,
				    AUDIO_NOTIFIER_SSR_SERVICE);
	/* ADSP availability is reported by avs/audio, not merely PIL startup. */
	return NOTIFY_OK;
}

static void audio_pdr_notify(int state, char *path, void *unused)
{
	struct audio_domain *domain = &audio_domains[AUDIO_NOTIFIER_ADSP_DOMAIN];

	if (state == SERVREG_SERVICE_STATE_UP)
		audio_domain_notify(domain, AUDIO_NOTIFIER_SERVICE_UP,
				    AUDIO_NOTIFIER_PDR_SERVICE);
	else if (state == SERVREG_SERVICE_STATE_DOWN ||
		 state == SERVREG_SERVICE_STATE_EARLY_DOWN ||
		 state == SERVREG_LOCATOR_ERR)
		audio_domain_notify(domain, AUDIO_NOTIFIER_SERVICE_DOWN,
				    AUDIO_NOTIFIER_PDR_SERVICE);
}

int audio_notifier_register(char *name, int id, struct notifier_block *nb)
{
	struct audio_notifier_cb_data data;
	struct audio_domain *domain;
	struct audio_client *client;
	int ret, index = -1;

	if (!name || !name[0] || !nb || !nb->notifier_call ||
	    id < 0 || id >= AUDIO_NOTIFIER_MAX_DOMAINS)
		return -EINVAL;
	domain = &audio_domains[id];
	client = kzalloc(sizeof(*client), GFP_KERNEL);
	if (!client)
		return -ENOMEM;
	client->name = kstrdup(name, GFP_KERNEL);
	if (!client->name) {
		kfree(client);
		return -ENOMEM;
	}
	client->notifier = nb;
	client->domain = domain;
	client->wrapper.notifier_call = audio_client_notify;
	client->wrapper.priority = nb->priority;

	/* Serialize registration/replay with live events; unregister drains SRCU. */
	mutex_lock(&domain->event_lock);
	mutex_lock(&audio_clients_lock);
	ret = srcu_notifier_chain_register(&domain->clients, &client->wrapper);
	if (!ret) {
		list_add_tail(&client->node, &audio_clients);
		index = srcu_read_lock(&domain->clients.srcu);
	}
	mutex_unlock(&audio_clients_lock);
	if (!ret && domain->valid) {
		data.service = domain->service;
		data.domain = id;
		nb->notifier_call(nb, domain->state, &data);
	}
	if (!ret)
		srcu_read_unlock(&domain->clients.srcu, index);
	mutex_unlock(&domain->event_lock);
	if (ret) {
		kfree(client->name);
		kfree(client);
	}
	return ret;
}
EXPORT_SYMBOL(audio_notifier_register);

int audio_notifier_deregister(char *name)
{
	LIST_HEAD(removed);
	struct audio_client *client, *next;

	if (!name)
		return -EINVAL;
	mutex_lock(&audio_clients_lock);
	list_for_each_entry_safe(client, next, &audio_clients, node)
		if (!strcmp(client->name, name))
			list_move_tail(&client->node, &removed);
	mutex_unlock(&audio_clients_lock);
	list_for_each_entry_safe(client, next, &removed, node) {
		srcu_notifier_chain_unregister(&client->domain->clients,
					       &client->wrapper);
		list_del(&client->node);
		kfree(client->name);
		kfree(client);
	}
	return 0;
}
EXPORT_SYMBOL(audio_notifier_deregister);

static int __init audio_notifier_init(void)
{
	struct pdr_service *service;
	int i, ret;

	for (i = 0; i < AUDIO_NOTIFIER_MAX_DOMAINS; i++) {
		struct audio_domain *domain = &audio_domains[i];

		domain->id = i;
		mutex_init(&domain->event_lock);
		srcu_init_notifier_head(&domain->clients);
		domain->ssr_nb.notifier_call = audio_ssr_notify;
	}
	for (i = 0; i < AUDIO_NOTIFIER_MAX_DOMAINS; i++) {
		struct audio_domain *domain = &audio_domains[i];

		domain->ssr_handle = qcom_register_ssr_notifier(domain->ssr_name,
							      &domain->ssr_nb);
		if (IS_ERR_OR_NULL(domain->ssr_handle)) {
			ret = domain->ssr_handle ? PTR_ERR(domain->ssr_handle) : -ENODEV;
			goto release_ssr;
		}
	}
	audio_pdr = pdr_handle_alloc(audio_pdr_notify, NULL);
	if (IS_ERR(audio_pdr)) {
		ret = PTR_ERR(audio_pdr);
		goto release_ssr;
	}
	service = pdr_add_lookup(audio_pdr, "avs/audio", "msm/adsp/audio_pd");
	if (IS_ERR(service)) {
		ret = PTR_ERR(service);
		pdr_handle_release(audio_pdr);
		goto release_ssr;
	}
	return 0;

release_ssr:
	while (i-- > 0)
		qcom_unregister_ssr_notifier(audio_domains[i].ssr_handle,
					     &audio_domains[i].ssr_nb);
	for (i = 0; i < AUDIO_NOTIFIER_MAX_DOMAINS; i++)
		srcu_cleanup_notifier_head(&audio_domains[i].clients);
	return ret;
}
module_init(audio_notifier_init);

static void __exit audio_notifier_exit(void)
{
	int i;

	pdr_handle_release(audio_pdr);
	for (i = 0; i < AUDIO_NOTIFIER_MAX_DOMAINS; i++) {
		qcom_unregister_ssr_notifier(audio_domains[i].ssr_handle,
					     &audio_domains[i].ssr_nb);
		srcu_cleanup_notifier_head(&audio_domains[i].clients);
	}
}
module_exit(audio_notifier_exit);

MODULE_DESCRIPTION("Renoir audio service notifications over native PDR and SSR");
MODULE_LICENSE("GPL v2");
