// SPDX-License-Identifier: GPL-2.0-only
/* Copyright (c) 2015-2017, The Linux Foundation. All rights reserved. */

#include <linux/err.h>
#include <linux/module.h>
#include <linux/regmap.h>
#include <linux/slab.h>
#include <asm/unaligned.h>
#include <soc/soundwire.h>

/* Shima SoundWire codecs use little-endian 16-bit registers and 8-bit values. */
static int regmap_swr_gather_write(void *context, const void *reg,
				 size_t reg_size, const void *val, size_t val_len)
{
	struct swr_device *swr = context;
	const u8 *values = val;
	u16 address;
	size_t i;
	int ret;

	if (reg_size != sizeof(address) || !val_len)
		return -EINVAL;
	address = get_unaligned_le16(reg);
	if (val_len > U16_MAX + 1UL - address)
		return -EINVAL;
	for (i = 0; i < val_len; i++) {
		ret = swr_write(swr, swr->dev_num, address + i, &values[i]);
		if (ret)
			return ret;
	}
	return 0;
}

static int regmap_swr_write(void *context, const void *data, size_t count)
{
	struct swr_device *swr = context;
	const u8 *buffer = data;
	size_t i, registers;
	u16 *reg;
	u8 *val;
	int ret;

	if (!count || count % 3)
		return -EINVAL;
	if (count == 3)
		return regmap_swr_gather_write(context, data, 2, buffer + 2, 1);
	registers = count / 3;
	if (registers > U16_MAX)
		return -E2BIG;
	reg = kcalloc(registers, sizeof(*reg), GFP_KERNEL);
	if (!reg)
		return -ENOMEM;
	val = kmalloc(registers, GFP_KERNEL);
	if (!val) {
		kfree(reg);
		return -ENOMEM;
	}
	for (i = 0; i < registers; i++) {
		reg[i] = get_unaligned_le16(buffer + 3 * i);
		val[i] = buffer[3 * i + 2];
	}
	ret = swr_bulk_write(swr, swr->dev_num, reg, val, registers);
	kfree(val);
	kfree(reg);
	return ret;
}

static int regmap_swr_read(void *context, const void *reg, size_t reg_size,
			   void *val, size_t val_size)
{
	struct swr_device *swr = context;
	u16 address;

	if (reg_size != sizeof(address) || !val_size)
		return -EINVAL;
	address = get_unaligned_le16(reg);
	if (val_size > U16_MAX + 1UL - address)
		return -EINVAL;
	return swr_read(swr, swr->dev_num, address, val, val_size);
}

static const struct regmap_bus regmap_swr = {
	.write = regmap_swr_write,
	.gather_write = regmap_swr_gather_write,
	.read = regmap_swr_read,
	.reg_format_endian_default = REGMAP_ENDIAN_LITTLE,
	.val_format_endian_default = REGMAP_ENDIAN_NATIVE,
};

static bool regmap_swr_supported(const struct regmap_config *config)
{
	return config && config->reg_bits == 16 && config->val_bits == 8 &&
		!config->pad_bits &&
		(config->reg_format_endian == REGMAP_ENDIAN_DEFAULT ||
		 config->reg_format_endian == REGMAP_ENDIAN_NATIVE ||
		 config->reg_format_endian == REGMAP_ENDIAN_LITTLE);
}

struct regmap *__regmap_init_swr(struct swr_device *swr,
				const struct regmap_config *config,
				struct lock_class_key *lock_key,
				const char *lock_name)
{
	if (!swr || !regmap_swr_supported(config))
		return ERR_PTR(-EINVAL);
	return __regmap_init(&swr->dev, &regmap_swr, swr, config,
			     lock_key, lock_name);
}
EXPORT_SYMBOL(__regmap_init_swr);

struct regmap *__devm_regmap_init_swr(struct swr_device *swr,
				     const struct regmap_config *config,
				     struct lock_class_key *lock_key,
				     const char *lock_name)
{
	if (!swr || !regmap_swr_supported(config))
		return ERR_PTR(-EINVAL);
	return __devm_regmap_init(&swr->dev, &regmap_swr, swr, config,
				  lock_key, lock_name);
}
EXPORT_SYMBOL(__devm_regmap_init_swr);

MODULE_LICENSE("GPL v2");
