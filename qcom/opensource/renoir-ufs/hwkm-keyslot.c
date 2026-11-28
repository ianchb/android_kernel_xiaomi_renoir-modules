// SPDX-License-Identifier: GPL-2.0-only
/*
 * Shima HWKM v1 storage key operations.
 * Based on Qualcomm's 5.4 crypto-qti-hwkm.c, Copyright (c) 2020, Linux Foundation.
 */
#include <linux/io.h>
#include "hwkm-v1.h"

#define GP_SLOT			140
#define SECRET_SLOT		141
#define TP_SLOT			0x92
#define EMPTY_SLOT		0x1000
#define SECRET_BYTES		32
#define ICE_CFG_OFFSET		0x4040
#define ICE_CFG_STRIDE		0x80

static int hwkm_clear(struct shima_hwkm *hwkm, u8 slot, bool pair)
{
	struct hwkm_cmd cmd = {
		.op = KEY_SLOT_CLEAR,
		.clear = { .dks = slot, .is_double_key = pair },
	};
	struct hwkm_rsp rsp = {};
	int ret = shima_hwkm_command(hwkm, &cmd, &rsp);

	if (ret == EMPTY_SLOT)
		return 0;
	return ret > 0 ? -EIO : ret;
}

static int hwkm_unwrap(struct shima_hwkm *hwkm, const u8 *blob)
{
	struct hwkm_cmd cmd = {
		.op = KEY_UNWRAP_IMPORT,
		.unwrap = { .dks = GP_SLOT, .kwk = TP_SLOT, .sz = HWKM_MAX_BLOB_SIZE },
	};
	struct hwkm_rsp rsp = {};
	int ret;

	memcpy(cmd.unwrap.wkb, blob, sizeof(cmd.unwrap.wkb));
	ret = shima_hwkm_command(hwkm, &cmd, &rsp);
	memzero_explicit(&cmd, sizeof(cmd));
	return ret > 0 ? -EIO : ret;
}

static int hwkm_kdf(struct shima_hwkm *hwkm, u8 dest, bool contents)
{
	const char *label = contents ? "inline encryption key" : "raw secret";
	struct hwkm_cmd cmd = {
		.op = SYSTEM_KDF,
		.kdf = {
			.dks = dest, .kdk = GP_SLOT,
			.bsve = { .enabled = true, .km_swc_en = true, .km_child_key_policy_en = true },
			.policy = { .hw_destination = ICEMEM_SLAVE, .key_type = GENERIC_KEY,
				    .enc_allowed = true, .dec_allowed = true, .km_by_nsec_allowed = true },
		},
	};
	struct hwkm_rsp rsp = {};
	int ret;

	cmd.kdf.policy.security_lvl = contents ? MANAGED_KEY : SW_KEY;
	cmd.kdf.policy.alg_allowed = contents ? AES256_XTS : AES256_CBC;
	cmd.kdf.sz = ALIGN(strlen(label), 8);
	memcpy(cmd.kdf.ctx, label, strlen(label));
	ret = shima_hwkm_command(hwkm, &cmd, &rsp);
	return ret > 0 ? -EIO : ret;
}

int shima_hwkm_program(struct shima_hwkm *hwkm, const struct blk_crypto_key *key,
		       unsigned int slot, u8 data_unit, u8 cap)
{
	const u8 *blob = key->raw;
	unsigned int dest = 10 + 2 * slot;
	void __iomem *cfg;
	int ret, cleanup;

	if (!key->crypto_cfg.is_hw_wrapped || slot >= SHIMA_HWKM_ICE_SLOTS)
		return -EINVAL;
	if (key->size == HWKM_MAX_BLOB_SIZE + SECRET_BYTES)
		blob += SECRET_BYTES;
	else if (key->size != HWKM_MAX_BLOB_SIZE)
		return -EINVAL;

	ret = shima_hwkm_start(hwkm);
	if (ret)
		return ret;
	cfg = hwkm->ice_regs + ICE_CFG_OFFSET + ICE_CFG_STRIDE * slot;
	writel(0, cfg);
	ret = hwkm_clear(hwkm, GP_SLOT, false);
	if (!ret)
		ret = hwkm_unwrap(hwkm, blob);
	if (!ret)
		ret = hwkm_clear(hwkm, dest, true);
	if (!ret)
		ret = hwkm_kdf(hwkm, dest, true);
	cleanup = hwkm_clear(hwkm, GP_SLOT, false);
	if (!ret)
		ret = cleanup;
	if (!ret)
		writel(BIT(31) | (u32)cap << 8 | data_unit, cfg);
	else
		hwkm_clear(hwkm, dest, true);
	shima_hwkm_stop(hwkm);
	return ret;
}

int shima_hwkm_evict(struct shima_hwkm *hwkm, unsigned int slot)
{
	int ret;

	if (slot >= SHIMA_HWKM_ICE_SLOTS)
		return -EINVAL;
	ret = shima_hwkm_start(hwkm);
	if (ret)
		return ret;
	writel(0, hwkm->ice_regs + ICE_CFG_OFFSET + ICE_CFG_STRIDE * slot);
	ret = hwkm_clear(hwkm, 10 + 2 * slot, true);
	shima_hwkm_stop(hwkm);
	return ret;
}

int shima_hwkm_derive(struct shima_hwkm *hwkm, const u8 *blob, size_t size,
		      u8 *secret, size_t secret_size)
{
	struct hwkm_cmd read = { .op = KEY_SLOT_RDWR, .rdwr = { .slot = SECRET_SLOT } };
	struct hwkm_rsp rsp = {};
	int ret, cleanup;

	if (secret_size != SECRET_BYTES || size <= SECRET_BYTES ||
	    size > BLK_CRYPTO_MAX_WRAPPED_KEY_SIZE)
		return -EINVAL;
	if (size != HWKM_MAX_BLOB_SIZE) {
		/* The prefixed format carries the software secret separately. */
		memcpy(secret, blob, secret_size);
		return 0;
	}
	ret = shima_hwkm_start(hwkm);
	if (ret)
		return ret;
	ret = hwkm_clear(hwkm, GP_SLOT, false);
	if (!ret)
		ret = hwkm_unwrap(hwkm, blob);
	if (!ret)
		ret = hwkm_clear(hwkm, SECRET_SLOT, false);
	if (!ret)
		ret = hwkm_kdf(hwkm, SECRET_SLOT, false);
	if (!ret) {
		ret = shima_hwkm_command(hwkm, &read, &rsp);
		if (ret > 0 || (!ret && rsp.rdwr.sz != secret_size))
			ret = -EIO;
	}
	cleanup = hwkm_clear(hwkm, GP_SLOT, false);
	if (!ret)
		ret = cleanup;
	cleanup = hwkm_clear(hwkm, SECRET_SLOT, false);
	if (!ret)
		ret = cleanup;
	if (!ret)
		memcpy(secret, rsp.rdwr.key, secret_size);
	memzero_explicit(&rsp, sizeof(rsp));
	shima_hwkm_stop(hwkm);
	return ret;
}
