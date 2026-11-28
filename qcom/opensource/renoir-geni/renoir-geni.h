/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef RENOIR_GENI_H
#define RENOIR_GENI_H

#include <linux/completion.h>
#include <linux/dma-mapping.h>
#include <linux/dmaengine.h>
#include <linux/of_platform.h>
#include <linux/qcom-geni-se.h>
#include <linux/scatterlist.h>
#include <linux/slab.h>
#include <linux/sizes.h>

static void renoir_geni_put_wrapper(void *data)
{
	put_device(data);
}

static int renoir_geni_get_wrapper(struct geni_se *se, struct device **payload_dev)
{
	struct device_node *node;
	struct platform_device *wrapper;
	struct device_link *link;
	enum device_link_state state;
	int ret;

	node = of_parse_phandle(se->dev->of_node, "qcom,wrapper-core", 0);
	if (!node)
		return -EINVAL;
	if (!of_device_is_compatible(node, "qcom,geni-se-qup")) {
		of_node_put(node);
		return -EINVAL;
	}
	wrapper = of_find_device_by_node(node);
	of_node_put(node);
	if (!wrapper)
		return -EPROBE_DEFER;
	link = device_link_add(se->dev, &wrapper->dev, DL_FLAG_AUTOREMOVE_CONSUMER);
	if (!link) {
		put_device(&wrapper->dev);
		return -ENOMEM;
	}
	state = READ_ONCE(link->status);
	if (state != DL_STATE_CONSUMER_PROBE && state != DL_STATE_ACTIVE &&
	    state != DL_STATE_AVAILABLE) {
		device_link_del(link);
		put_device(&wrapper->dev);
		return -EPROBE_DEFER;
	}
	se->wrapper = dev_get_drvdata(&wrapper->dev);
	if (!se->wrapper) {
		device_link_del(link);
		put_device(&wrapper->dev);
		return -EPROBE_DEFER;
	}
	ret = devm_add_action_or_reset(se->dev, renoir_geni_put_wrapper, &wrapper->dev);
	if (!ret)
		*payload_dev = &wrapper->dev;
	return ret;
}

static int renoir_geni_icc_get(struct geni_se *se)
{
	static const char * const names[] = { "qup-core", "qup-config", "qup-memory" };
	unsigned int i;
	int ret;

	for (i = 0; i < ARRAY_SIZE(names); i++)
		if (of_property_match_string(se->dev->of_node,
					    "interconnect-names", names[i]) < 0)
			return dev_err_probe(se->dev, -EINVAL, "missing %s route\n", names[i]);
	ret = geni_icc_get(se, "qup-memory");
	if (ret)
		return ret;
	for (i = 0; i < ARRAY_SIZE(names); i++)
		if (!se->icc_paths[i].path)
			return -ENODEV;
	return 0;
}

struct renoir_geni_dma_completion {
	struct completion done;
	int status;
};

struct renoir_geni_dma {
	struct dma_chan *tx;
	struct dma_chan *rx;
	struct device *payload_dev;
	bool failed;
	struct renoir_geni_dma_completion tx_done;
	struct renoir_geni_dma_completion rx_done;
};

static void renoir_geni_release_dma(void *data)
{
	dma_release_channel(data);
}

static int renoir_geni_request_dma(struct device *dev, struct renoir_geni_dma *dma)
{
	int ret;

	if (!dma->payload_dev)
		return -ENODEV;

	dma->tx = dma_request_chan(dev, "tx");
	if (IS_ERR(dma->tx))
		return PTR_ERR(dma->tx);
	ret = devm_add_action_or_reset(dev, renoir_geni_release_dma, dma->tx);
	if (ret)
		return ret;
	dma->rx = dma_request_chan(dev, "rx");
	if (IS_ERR(dma->rx))
		return PTR_ERR(dma->rx);
	return devm_add_action_or_reset(dev, renoir_geni_release_dma, dma->rx);
}

static void renoir_geni_dma_done(void *data, const struct dmaengine_result *result)
{
	struct renoir_geni_dma_completion *done = data;

	done->status = result && result->result == DMA_TRANS_NOERROR ? 0 : -EIO;
	complete(&done->done);
}

/* GPI fetches rings; GENI reads/writes payloads through the QUP wrapper SID. */
static int renoir_geni_dma_xfer(struct renoir_geni_dma *dma,
			       void *config, size_t config_size,
			       const void *tx, void *rx, size_t len,
			       unsigned long timeout)
{
	struct dma_slave_config slave = {
		.peripheral_config = config,
		.peripheral_size = config_size,
	};
	struct renoir_geni_dma_completion *tx_done = &dma->tx_done;
	struct renoir_geni_dma_completion *rx_done = &dma->rx_done;
	struct dma_async_tx_descriptor *desc;
	struct device *dev = dma->payload_dev;
	struct scatterlist txsg, rxsg;
	dma_addr_t tx_addr = 0, rx_addr = 0;
	void *tx_buf = NULL, *rx_buf = NULL;
	bool tx_mapped = false, rx_mapped = false;
	bool submitted = false;
	dma_cookie_t cookie;
	int ret;

	if (dma->failed)
		return -EIO;
	if (!len || len > SZ_64K || (!tx && !rx))
		return -EINVAL;
	init_completion(&tx_done->done);
	init_completion(&rx_done->done);
	tx_done->status = rx_done->status = 0;
	ret = dmaengine_slave_config(dma->tx, &slave);
	if (ret)
		return ret;
	ret = dmaengine_slave_config(dma->rx, &slave);
	if (ret)
		return ret;
	sg_init_table(&txsg, 1);
	sg_init_table(&rxsg, 1);
	if (tx) {
		tx_buf = kmemdup(tx, len, GFP_KERNEL);
		if (!tx_buf)
			return -ENOMEM;
		tx_addr = dma_map_single(dev, tx_buf, len, DMA_TO_DEVICE);
		ret = -EIO;
		if (dma_mapping_error(dev, tx_addr))
			goto free_buffers;
		tx_mapped = true;
		sg_dma_address(&txsg) = tx_addr;
		sg_dma_len(&txsg) = len;
	}
	if (rx) {
		rx_buf = kmalloc(len, GFP_KERNEL);
		ret = -ENOMEM;
		if (!rx_buf)
			goto unmap;
		rx_addr = dma_map_single(dev, rx_buf, len, DMA_FROM_DEVICE);
		ret = -EIO;
		if (dma_mapping_error(dev, rx_addr))
			goto unmap;
		rx_mapped = true;
		sg_dma_address(&rxsg) = rx_addr;
		sg_dma_len(&rxsg) = len;
		desc = dmaengine_prep_slave_sg(dma->rx, &rxsg, 1, DMA_DEV_TO_MEM,
					       DMA_PREP_INTERRUPT | DMA_CTRL_ACK);
		if (!desc)
			goto unmap;
		desc->callback_result = renoir_geni_dma_done;
		desc->callback_param = rx_done;
		cookie = dmaengine_submit(desc);
		submitted = true;
		ret = dma_submit_error(cookie);
		if (ret)
			goto terminate;
	}
	desc = dmaengine_prep_slave_sg(dma->tx, &txsg, 1, DMA_MEM_TO_DEV,
				       DMA_PREP_INTERRUPT | DMA_CTRL_ACK);
	ret = -EIO;
	if (!desc)
		goto terminate;
	desc->callback_result = renoir_geni_dma_done;
	desc->callback_param = tx_done;
	cookie = dmaengine_submit(desc);
	submitted = true;
	ret = dma_submit_error(cookie);
	if (ret)
		goto terminate;
	if (rx)
		dma_async_issue_pending(dma->rx);
	dma_async_issue_pending(dma->tx);
	timeout = wait_for_completion_timeout(&tx_done->done, timeout);
	ret = timeout ? tx_done->status : -ETIMEDOUT;
	if (!ret && rx) {
		timeout = wait_for_completion_timeout(&rx_done->done, timeout);
		ret = timeout ? rx_done->status : -ETIMEDOUT;
	}
terminate:
	if (ret && submitted) {
		int err = dmaengine_terminate_sync(dma->tx);

		if (err) {
			/* Hardware may still own these buffers; never unmap live DMA. */
			dma->failed = true;
			dev_err(dev, "GPI reset failed %d; buffers quarantined\n", err);
			return ret;
		}
	}
	if (submitted) {
		dmaengine_synchronize(dma->tx);
		dmaengine_synchronize(dma->rx);
	}
unmap:
	if (rx_mapped)
		dma_unmap_single(dev, rx_addr, len, DMA_FROM_DEVICE);
	if (tx_mapped)
		dma_unmap_single(dev, tx_addr, len, DMA_TO_DEVICE);
	if (!ret && rx)
		memcpy(rx, rx_buf, len);
free_buffers:
	kfree(rx_buf);
	kfree(tx_buf);
	return ret;
}

#endif
