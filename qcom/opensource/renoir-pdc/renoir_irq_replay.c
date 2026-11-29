// SPDX-License-Identifier: GPL-2.0-only
#include <linux/irq.h>
#include <linux/interrupt.h>
#include <linux/irqdesc.h>
#include <linux/irqchip/arm-gic-v3.h>
#include <linux/list.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/preempt.h>
#include <linux/slab.h>
#include <trace/hooks/gic_v3.h>

struct renoir_replay_chip {
	struct irq_chip chip;
	struct irq_chip *parent;
	struct list_head node;
	struct tasklet_struct replay;
	unsigned int irq;
};

static LIST_HEAD(replay_chips);
static DEFINE_RAW_SPINLOCK(replay_lock);
static DEFINE_PER_CPU(bool, replaying_irq);
static unsigned int installed_count;
module_param(installed_count, uint, 0444);
MODULE_PARM_DESC(installed_count, "Number of Shima IRQ chip adapters installed");

static struct irq_data *renoir_gic_replay_data(struct irq_data *d)
{
	for (; d; d = d->parent_data) {
		if (!d->chip || strcmp(d->chip->name, "GICv3"))
			continue;
		if ((d->hwirq >= 32 && d->hwirq <= 1019) ||
		    (d->hwirq >= ESPI_BASE_INTID &&
		     d->hwirq <= ESPI_BASE_INTID + 1023))
			return d;
	}
	return NULL;
}

static bool renoir_replay_allowed(struct irq_data *d)
{
	struct irq_data *p;
	struct irq_desc *desc = irq_to_desc(d->irq);

	/* GIC enforces generic resend context for ACK/EOI ordering. Our EOI
	 * wrapper handles that pairing without clearing the core's flag. */
	if (!desc || (desc->status_use_accessors & IRQ_NESTED_THREAD) ||
	    irqd_is_level_type(d) ||
	    !renoir_gic_replay_data(d))
		return false;
	for (p = d; p; p = p->parent_data)
		if (p->chip && (p->chip->flags & IRQCHIP_EOI_THREADED))
			return false;
	return true;
}

static void renoir_replay_eoi(struct irq_data *d)
{
	struct renoir_replay_chip *c =
		container_of(d->chip, struct renoir_replay_chip, chip);

	/* Software dispatch has no hardware ACK to pair with an EOI/DIR. */
	if (this_cpu_read(replaying_irq) && !in_irq())
		return;
	if (c->parent->irq_eoi)
		c->parent->irq_eoi(d);
}

static void renoir_replay_irq(unsigned long arg)
{
	struct renoir_replay_chip *c = (void *)arg;
	struct irq_desc *desc = irq_to_desc(c->irq);
	unsigned long flags;
	bool was_replaying;

	if (!desc || desc->irq_data.chip != &c->chip)
		return;
	local_irq_save(flags);
	was_replaying = this_cpu_read(replaying_irq);
	this_cpu_write(replaying_irq, true);
	desc->handle_irq(desc);
	this_cpu_write(replaying_irq, was_replaying);
	local_irq_restore(flags);
}

static int renoir_replay_retrigger(struct irq_data *d)
{
	struct renoir_replay_chip *c =
		container_of(d->chip, struct renoir_replay_chip, chip);

	if (renoir_replay_allowed(d)) {
		tasklet_schedule(&c->replay);
		return 1;
	}
	if (c->parent->irq_retrigger)
		return c->parent->irq_retrigger(d);
	return irq_chip_retrigger_hierarchy(d);
}

/* Both the initial scan and the affinity hook hold the descriptor lock. */
static int renoir_replay_install(struct irq_desc *desc)
{
	struct renoir_replay_chip *c;
	struct irq_data *d = &desc->irq_data;
	unsigned long flags;

	if (!renoir_replay_allowed(d) || d->chip->irq_eoi == renoir_replay_eoi)
		return 0;
	raw_spin_lock_irqsave(&replay_lock, flags);
	list_for_each_entry(c, &replay_chips, node)
		if (c->parent == d->chip && c->irq == d->irq)
			goto found;
	c = kzalloc(sizeof(*c), GFP_ATOMIC);
	if (!c) {
		raw_spin_unlock_irqrestore(&replay_lock, flags);
		return -ENOMEM;
	}
	c->parent = d->chip;
	c->irq = d->irq;
	tasklet_init(&c->replay, renoir_replay_irq, (unsigned long)c);
	c->chip = *d->chip;
	c->chip.irq_retrigger = renoir_replay_retrigger;
	c->chip.irq_eoi = renoir_replay_eoi;
	list_add(&c->node, &replay_chips);
	installed_count++;
found:
	d->chip = &c->chip;
	raw_spin_unlock_irqrestore(&replay_lock, flags);
	return 0;
}

static void renoir_replay_affinity(void *unused, struct irq_data *d,
		const struct cpumask *mask, u64 *affinity, bool force,
		void __iomem *base, void __iomem *rbase, u64 redist_stride)
{
	struct irq_desc *desc = irq_to_desc(d->irq);

	if (desc)
		WARN_ON_ONCE(renoir_replay_install(desc));
}

static int __init renoir_irq_replay_init(void)
{
	struct device_node *np;
	struct irq_desc *desc;
	unsigned long flags;
	unsigned int irq;
	bool enabled;
	int ret;

	if (!of_machine_is_compatible("qcom,shima"))
		return -ENODEV;
	np = of_find_compatible_node(NULL, NULL, "arm,gic-v3");
	if (!np)
		return -ENODEV;
	enabled = of_property_read_bool(np, "qcom,software-replay-suspended-edge");
	of_node_put(np);
	if (!enabled)
		return -ENODEV;
	ret = register_trace_android_rvh_gic_v3_set_affinity(renoir_replay_affinity, NULL);
	if (ret)
		return ret;
	/* The restricted hook and installed chips are resident for this boot. */
	for_each_irq_desc(irq, desc) {
		raw_spin_lock_irqsave(&desc->lock, flags);
		ret = renoir_replay_install(desc);
		raw_spin_unlock_irqrestore(&desc->lock, flags);
		if (ret)
			pr_err("renoir IRQ replay: IRQ %u adapter allocation failed: %d\n", irq, ret);
	}
	pr_info("renoir IRQ replay: Shima software edge replay registered, %u adapters\n",
		installed_count);
	return 0;
}
module_init(renoir_irq_replay_init);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Shima edge IRQ software replay for legacy hypervisor");
