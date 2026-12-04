// SPDX-License-Identifier: GPL-2.0-only
#include <linux/cpufreq.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/pm_qos.h>
#include <linux/slab.h>

struct perf_limits {
	struct freq_qos_request min;
	struct freq_qos_request max;
};

struct perf_update {
	struct cpufreq_policy *policy;
	unsigned int value;
};

static DEFINE_MUTEX(perf_lock);
static DEFINE_PER_CPU(struct perf_limits, limits);
static bool ready;

static int perf_set(const char *buf, const struct kernel_param *kp)
{
	const enum freq_qos_req_type *type = kp->arg;
	struct perf_update *updates;
	char *copy, *cursor, *pair;
	unsigned int cpu, parsed = 0;
	int ret = -EINVAL;

	if (!READ_ONCE(ready))
		return -EAGAIN;
	copy = kstrdup(buf, GFP_KERNEL);
	updates = kcalloc(nr_cpu_ids, sizeof(*updates), GFP_KERNEL);
	if (!copy || !updates) {
		ret = -ENOMEM;
		goto free;
	}

	/* Validate the complete request before changing policy constraints. */
	cursor = strim(copy);
	while ((pair = strsep(&cursor, " \t"))) {
		struct cpufreq_policy *policy;
		char *value_text;
		unsigned int id, value;

		if (!*pair)
			continue;
		value_text = strchr(pair, ':');
		if (!value_text)
			goto free;
		*value_text++ = '\0';
		if (kstrtouint(pair, 10, &cpu) || cpu >= nr_cpu_ids ||
		    !cpu_present(cpu))
			goto free;
		if (*type == FREQ_QOS_MAX && !strcmp(value_text, "-1"))
			value = UINT_MAX;
		else if (kstrtouint(value_text, 10, &value))
			goto free;
		if (*type == FREQ_QOS_MAX && value == UINT_MAX)
			value = FREQ_QOS_MAX_DEFAULT_VALUE;
		if (value > INT_MAX)
			goto free;

		policy = cpufreq_cpu_get(cpu);
		if (!policy) {
			ret = -EAGAIN;
			goto free;
		}
		id = cpumask_first(policy->related_cpus);
		if (updates[id].policy) {
			cpufreq_cpu_put(policy);
			if (updates[id].value != value)
				goto free;
		} else {
			updates[id].policy = policy;
			updates[id].value = value;
		}
		parsed++;
	}
	if (!parsed)
		goto free;

	mutex_lock(&perf_lock);
	ret = 0;
	for_each_possible_cpu(cpu) {
		struct perf_update *update = &updates[cpu];
		struct perf_limits *l = &per_cpu(limits, cpu);
		struct freq_qos_request *req = *type == FREQ_QOS_MIN ? &l->min : &l->max;

		if (!update->policy)
			continue;
		if (!freq_qos_request_active(req))
			ret = freq_qos_add_request(&update->policy->constraints,
						   req, *type, update->value);
		else
			ret = freq_qos_update_request(req, update->value);
		if (ret < 0)
			break;
		ret = 0;
	}
	mutex_unlock(&perf_lock);

free:
	if (updates) {
		for_each_possible_cpu(cpu)
			if (updates[cpu].policy)
				cpufreq_cpu_put(updates[cpu].policy);
	}
	kfree(updates);
	kfree(copy);
	return ret;
}

static int perf_get(char *buf, const struct kernel_param *kp)
{
	const enum freq_qos_req_type *type = kp->arg;
	unsigned int cpu;
	int len = 0;

	mutex_lock(&perf_lock);
	for_each_present_cpu(cpu) {
		struct cpufreq_policy *policy = cpufreq_cpu_get(cpu);
		unsigned int value = *type == FREQ_QOS_MIN ? 0 : UINT_MAX;

		if (policy) {
			struct perf_limits *l = &per_cpu(limits,
					cpumask_first(policy->related_cpus));
			struct freq_qos_request *req = *type == FREQ_QOS_MIN ? &l->min : &l->max;

			if (freq_qos_request_active(req)) {
				value = req->pnode.prio;
				if (*type == FREQ_QOS_MAX &&
				    value == FREQ_QOS_MAX_DEFAULT_VALUE)
					value = UINT_MAX;
			}
			cpufreq_cpu_put(policy);
		}
		len += sysfs_emit_at(buf, len, "%u:%u ", cpu, value);
	}
	mutex_unlock(&perf_lock);
	return len + sysfs_emit_at(buf, len, "\n");
}

static void perf_remove_limits(struct perf_limits *l)
{
	if (freq_qos_request_active(&l->min))
		freq_qos_remove_request(&l->min);
	if (freq_qos_request_active(&l->max))
		freq_qos_remove_request(&l->max);
}

static int perf_policy_notify(struct notifier_block *nb, unsigned long event,
			      void *data)
{
	struct cpufreq_policy *policy = data;

	if (event == CPUFREQ_REMOVE_POLICY) {
		mutex_lock(&perf_lock);
		perf_remove_limits(&per_cpu(limits, cpumask_first(policy->related_cpus)));
		mutex_unlock(&perf_lock);
	}
	return NOTIFY_DONE;
}

static struct notifier_block perf_policy_nb = { .notifier_call = perf_policy_notify };
static enum freq_qos_req_type min_type = FREQ_QOS_MIN;
static enum freq_qos_req_type max_type = FREQ_QOS_MAX;
static const struct kernel_param_ops perf_ops = { .set = perf_set, .get = perf_get };

module_param_cb(cpu_min_freq, &perf_ops, &min_type, 0644);
module_param_cb(cpu_max_freq, &perf_ops, &max_type, 0644);

static int __init perf_init(void)
{
	int ret = cpufreq_register_notifier(&perf_policy_nb, CPUFREQ_POLICY_NOTIFIER);

	if (!ret)
		WRITE_ONCE(ready, true);
	return ret;
}

static void __exit perf_exit(void)
{
	unsigned int cpu;

	WRITE_ONCE(ready, false);
	mutex_lock(&perf_lock);
	for_each_possible_cpu(cpu)
		perf_remove_limits(&per_cpu(limits, cpu));
	mutex_unlock(&perf_lock);
	cpufreq_unregister_notifier(&perf_policy_nb, CPUFREQ_POLICY_NOTIFIER);
}

module_init(perf_init);
module_exit(perf_exit);
MODULE_DESCRIPTION("Qualcomm Perf HAL CPU frequency votes");
MODULE_LICENSE("GPL");
