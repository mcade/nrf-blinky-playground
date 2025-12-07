/*
 * Copyright (c) 2016 Intel Corporation
 * Copyright (c) 2020 Nordic Semiconductor ASA
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* Probe DRV2605 on EN=P0.14 and cycle through ROM effects for visibility. */

#include <errno.h>
#include <zephyr/device.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/sys/printk.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/drivers/i2c.h>
#include <zephyr/sys/util.h>

LOG_MODULE_REGISTER(main, LOG_LEVEL_INF);

#define DRV2605_REG_STATUS      0x00
#define DRV2605_REG_MODE        0x01
#define DRV2605_REG_RT_PLAYBACK 0x02
#define DRV2605_REG_LIBRARY     0x03
#define DRV2605_REG_WAVEFORM1   0x04
#define DRV2605_REG_GO          0x0c
#define DRV2605_REG_RATED_VOLT  0x16
#define DRV2605_REG_OD_CLAMP    0x17
#define DRV2605_REG_FEEDBACK    0x1a
#define DRV2605_FEEDBACK_LRA    BIT(7)
#define DRV2605_MODE_INTERNAL   0x00
#define DRV2605_MODE_RTP        0x05
#define DRV2605_MODE_AUTOCAL    0x07
#define DRV2605_GO_BIT          BIT(0)
#define DRV2605_LIB_LRA         6

/* Set to 0 to disable kicking the motor; set to 1 to re-enable. */
#define HAPTICS_ENABLED         0

static int drv2605_wait_go_clear(const struct i2c_dt_spec *spec)
{
	uint8_t go = 0;
	int ret;
	int retries = 50;

	do {
		ret = i2c_reg_read_byte_dt(spec, DRV2605_REG_GO, &go);
		if (ret < 0) {
			return ret;
		}
		if (!(go & DRV2605_GO_BIT)) {
			return 0;
		}
		k_msleep(10);
	} while (--retries > 0);

	return -ETIMEDOUT;
}

struct drv_slot {
	const char *label;
	struct gpio_dt_spec en;
};

static const struct drv_slot drv_slots[] = {
	{ .label = "DRV4 EN=P0.14",
	  .en = { .port = DEVICE_DT_GET(DT_NODELABEL(gpio0)), .pin = 14,
		  .dt_flags = GPIO_ACTIVE_HIGH } },
};

/* Default DRV2605 is 0x5A; try 0x5B too in case the ADR pin is strapped. */
static const uint8_t drv_addrs[] = { 0x5a, 0x5b };

static const struct i2c_dt_spec drv_bus = {
	.bus = DEVICE_DT_GET(DT_NODELABEL(i2c0)),
	.addr = 0x5a,
};

static void disable_all_en(void)
{
	for (size_t i = 0; i < ARRAY_SIZE(drv_slots); i++) {
		gpio_pin_set_dt(&drv_slots[i].en, 0);
	}
}

static int configure_all_en_pins(void)
{
	for (size_t i = 0; i < ARRAY_SIZE(drv_slots); i++) {
		int ret = gpio_pin_configure_dt(&drv_slots[i].en,
						GPIO_OUTPUT_INACTIVE | drv_slots[i].en.dt_flags);
		if (ret < 0) {
			LOG_ERR("Failed to configure %s (pin %d): %d", drv_slots[i].label,
				drv_slots[i].en.pin, ret);
			return ret;
		}
	}

	disable_all_en();
	return 0;
}

static int drv2605_configure(const struct i2c_dt_spec *spec)
{
	int ret;

	ret = i2c_reg_write_byte_dt(spec, DRV2605_REG_MODE, DRV2605_MODE_INTERNAL);
	if (ret < 0) {
		return ret;
	}

	ret = i2c_reg_write_byte_dt(spec, DRV2605_REG_LIBRARY, DRV2605_LIB_LRA);
	if (ret < 0) {
		return ret;
	}

	ret = i2c_reg_update_byte_dt(spec, DRV2605_REG_FEEDBACK, DRV2605_FEEDBACK_LRA,
				     DRV2605_FEEDBACK_LRA);
	if (ret < 0) {
		return ret;
	}

	ret = i2c_reg_write_byte_dt(spec, DRV2605_REG_RATED_VOLT, 0xA0);
	if (ret < 0) {
		return ret;
	}

	ret = i2c_reg_write_byte_dt(spec, DRV2605_REG_OD_CLAMP, 0xA0);
	if (ret < 0) {
		return ret;
	}

	ret = i2c_reg_write_byte_dt(spec, DRV2605_REG_MODE, DRV2605_MODE_AUTOCAL);
	if (ret < 0) {
		return ret;
	}

	ret = i2c_reg_write_byte_dt(spec, DRV2605_REG_GO, DRV2605_GO_BIT);
	if (ret < 0) {
		return ret;
	}

	ret = drv2605_wait_go_clear(spec);
	if (ret < 0) {
		return ret;
	}

	ret = i2c_reg_write_byte_dt(spec, DRV2605_REG_MODE, DRV2605_MODE_INTERNAL);
	if (ret < 0) {
		return ret;
	}

	ret = i2c_reg_write_byte_dt(spec, DRV2605_REG_LIBRARY, DRV2605_LIB_LRA);
	if (ret < 0) {
		return ret;
	}

	ret = i2c_reg_write_byte_dt(spec, DRV2605_REG_WAVEFORM1, 47);
	if (ret < 0) {
		return ret;
	}

	ret = i2c_reg_write_byte_dt(spec, DRV2605_REG_WAVEFORM1 + 1, 0);
	if (ret < 0) {
		return ret;
	}

	return 0;
}

static int drv2605_play_once(const struct i2c_dt_spec *spec)
{
	int ret = i2c_reg_write_byte_dt(spec, DRV2605_REG_GO, DRV2605_GO_BIT);

	if (ret < 0) {
		return ret;
	}

	return drv2605_wait_go_clear(spec);
}

static int probe_any_addr(uint8_t *addr_found, uint8_t *status)
{
	int ret = -ENODEV;
	struct i2c_dt_spec spec = drv_bus;

	for (size_t i = 0; i < ARRAY_SIZE(drv_addrs); i++) {
		spec.addr = drv_addrs[i];
		ret = i2c_reg_read_byte_dt(&spec, DRV2605_REG_STATUS, status);
		if (ret == 0) {
			*addr_found = drv_addrs[i];
			return 0;
		}
	}

	return ret;
}

static int probe_one_slot(const struct drv_slot *slot, uint8_t *addr_found, uint8_t *status)
{
	ARG_UNUSED(slot);
	return probe_any_addr(addr_found, status);
}

int main(void)
{
	int ret;

	printk("DRV2605 multi-slot probe starting\n");

	if (!device_is_ready(drv_bus.bus) || !device_is_ready(drv_slots[0].en.port)) {
		LOG_ERR("i2c or EN GPIO port not ready");
		return -ENODEV;
	}

	ret = configure_all_en_pins();
	if (ret < 0) {
		return ret;
	}

	/* Guard: with all EN low, probe to ensure no device is stuck enabled. */
	disable_all_en();
	k_msleep(20);
	uint8_t addr = 0;
	uint8_t status = 0;
	ret = probe_any_addr(&addr, &status);
	if (ret == 0) {
		LOG_WRN("EN all low: device still responds at 0x%02x status=0x%02x", addr,
			status);
	} else {
		LOG_INF("EN all low: no ACK (expected)");
	}

	uint32_t effect = 1;

	while (true) {
		struct i2c_dt_spec dev = drv_bus;
		uint8_t addr = 0;
		uint8_t status = 0;

		/* Bring EN high once and keep it on. */
		gpio_pin_set_dt(&drv_slots[0].en, 1);
		k_msleep(20);

		ret = probe_one_slot(&drv_slots[0], &addr, &status);
		if (ret < 0) {
			LOG_INF("[cfg] %s: no ACK (%d)", drv_slots[0].label, ret);
			k_msleep(500);
			continue;
		}

		dev.addr = addr;
		LOG_INF("[cfg] %s: found at 0x%02x status=0x%02x", drv_slots[0].label, addr,
			status);

		ret = drv2605_configure(&dev);
		if (ret < 0) {
			LOG_ERR("[cfg] %s: config failed (%d)", drv_slots[0].label, ret);
			k_msleep(500);
			continue;
		}

		/* Run effects forever; cycle through DRV2605 ROM effect IDs. */
		while (true) {
			if (effect > 123) {
				effect = 1;
			}

			ret = i2c_reg_write_byte_dt(&dev, DRV2605_REG_WAVEFORM1, effect);
			if (ret < 0) {
				LOG_ERR("[fx %u] write waveform failed (%d)", effect, ret);
				break;
			}

			ret = i2c_reg_write_byte_dt(&dev, DRV2605_REG_WAVEFORM1 + 1, 0);
			if (ret < 0) {
				LOG_ERR("[fx %u] write terminator failed (%d)", effect, ret);
				break;
			}

		if (HAPTICS_ENABLED) {
			ret = drv2605_play_once(&dev);
			LOG_INF("[fx %u] GO ret=%d", effect, ret);
		} else {
			LOG_INF("[fx %u] HAPTICS_DISABLED", effect);
		}
		effect++;

		/* Short pause between effects; adjust if too fast/slow. */
		k_msleep(400);
	}

		/* On error, drop EN and retry. */
		disable_all_en();
		k_msleep(500);
	}
}
