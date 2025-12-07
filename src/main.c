/*
 * Copyright (c) 2016 Intel Corporation
 * Copyright (c) 2020 Nordic Semiconductor ASA
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* Probe DRV2605 on EN=P0.14 and cycle through ROM effects for visibility. */

#include <errno.h>
#include <zephyr/device.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/drivers/i2c.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/sys/printk.h>
#include <zephyr/sys/util.h>

LOG_MODULE_REGISTER(main, LOG_LEVEL_INF);

#define DRV2605_REG_STATUS 0x00
#define DRV2605_REG_MODE 0x01
#define DRV2605_REG_RT_PLAYBACK 0x02
#define DRV2605_REG_LIBRARY 0x03
#define DRV2605_REG_WAVEFORM1 0x04
#define DRV2605_REG_GO 0x0c
#define DRV2605_REG_RATED_VOLT 0x16
#define DRV2605_REG_OD_CLAMP 0x17
#define DRV2605_REG_FEEDBACK 0x1a
#define DRV2605_FEEDBACK_LRA BIT(7)
#define DRV2605_MODE_INTERNAL 0x00
#define DRV2605_MODE_RTP 0x05
#define DRV2605_MODE_AUTOCAL 0x07
#define DRV2605_GO_BIT BIT(0)
#define DRV2605_LIB_LRA 6

/* Set to 0 to disable kicking the motor; set to 1 to re-enable. */
#define HAPTICS_ENABLED 1

static int drv2605_wait_go_clear(const struct i2c_dt_spec *spec) {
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
    {.label = "DRV1 EN=P0.15",
     .en = {.port = DEVICE_DT_GET(DT_NODELABEL(gpio0)),
            .pin = 15,
            .dt_flags = GPIO_ACTIVE_HIGH}},
    {.label = "DRV2 EN=P0.00",
     .en = {.port = DEVICE_DT_GET(DT_NODELABEL(gpio0)),
            .pin = 0,
            .dt_flags = GPIO_ACTIVE_HIGH}},
    {.label = "DRV3 EN=P0.05",
     .en = {.port = DEVICE_DT_GET(DT_NODELABEL(gpio0)),
            .pin = 5,
            .dt_flags = GPIO_ACTIVE_HIGH}},
    {.label = "DRV4 EN=P0.14",
     .en = {.port = DEVICE_DT_GET(DT_NODELABEL(gpio0)),
            .pin = 14,
            .dt_flags = GPIO_ACTIVE_HIGH}},
};

/* Default DRV2605 is 0x5A; try 0x5B too in case the ADR pin is strapped. */
static const uint8_t drv_addrs[] = {0x5a, 0x5b};

static const struct i2c_dt_spec drv_bus = {
    .bus = DEVICE_DT_GET(DT_NODELABEL(i2c0)),
    .addr = 0x5a,
};

static void disable_all_en(void) {
  for (size_t i = 0; i < ARRAY_SIZE(drv_slots); i++) {
    gpio_pin_set_dt(&drv_slots[i].en, 0);
  }
}

static int configure_all_en_pins(void) {
  for (size_t i = 0; i < ARRAY_SIZE(drv_slots); i++) {
    int ret = gpio_pin_configure_dt(
        &drv_slots[i].en, GPIO_OUTPUT_INACTIVE | drv_slots[i].en.dt_flags);
    if (ret < 0) {
      LOG_ERR("Failed to configure %s (pin %d): %d", drv_slots[i].label,
              drv_slots[i].en.pin, ret);
      return ret;
    }
  }

  disable_all_en();
  return 0;
}

static int drv2605_configure(const struct i2c_dt_spec *spec) {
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

static __maybe_unused int drv2605_play_once(const struct i2c_dt_spec *spec) {
  int ret = i2c_reg_write_byte_dt(spec, DRV2605_REG_GO, DRV2605_GO_BIT);

  if (ret < 0) {
    return ret;
  }

  return drv2605_wait_go_clear(spec);
}

static int probe_any_addr(uint8_t *addr_found, uint8_t *status) {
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

static void dump_registers(const struct i2c_dt_spec *spec, const char *label) {
  uint8_t data[6];

  /* Read Status(0x00) */
  i2c_reg_read_byte_dt(spec, 0x00, &data[0]);

  /* Read A_CAL_COMP(0x18), A_CAL_BEMF(0x19), Feedback(0x1A) */
  i2c_burst_read_dt(spec, 0x18, &data[1], 3);

  LOG_INF("[%s] Registers: Status=0x%02x Feedback=0x%02x", label, data[0],
          data[3]);
  LOG_INF("[%s] Auto-Cal Result: Comp(0x18)=0x%02x BackEMF(0x19)=0x%02x", label,
          data[1], data[2]);
}

static __maybe_unused int probe_one_slot(const struct drv_slot *slot,
                                         uint8_t *addr_found, uint8_t *status) {
  ARG_UNUSED(slot);
  return probe_any_addr(addr_found, status);
}

int main(void) {
  int ret;

  printk("DRV2605 multi-slot probe starting\n");

  if (!device_is_ready(drv_bus.bus) || !device_is_ready(drv_slots[0].en.port)) {
    LOG_ERR("i2c or EN GPIO port not ready");
    return -ENODEV;
  }

  /* DIAGNOSTIC: Check for stuck pins by reading them as inputs */
  ret = 0;
  LOG_INF("--- GPIO DIAGNOSIS START ---");
  for (size_t i = 0; i < ARRAY_SIZE(drv_slots); i++) {
    /* Configure as Input with Pull-Down to detect external highs */
    ret = gpio_pin_configure_dt(&drv_slots[i].en, GPIO_INPUT | GPIO_PULL_DOWN);
    if (ret < 0) {
      LOG_ERR("Failed to set input: %s (Pin %d) Err: %d", drv_slots[i].label,
              drv_slots[i].en.pin, ret);
      continue;
    }
    /* Wait for voltage to settle */
    k_msleep(5);

    /* Read value */
    int val = gpio_pin_get_dt(&drv_slots[i].en);
    if (val > 0) {
      LOG_ERR(
          "FAULT: %s reads HIGH (1) when configured as Input! (Short/Conflict)",
          drv_slots[i].label);
    } else if (val == 0) {
      LOG_INF("OK: %s reads LOW (0)", drv_slots[i].label);
    } else {
      LOG_ERR("Error reading %s (%d)", drv_slots[i].label, val);
    }
  }
  LOG_INF("--- GPIO DIAGNOSIS END ---");

  /* BLIND FIRE SWEEP: Bypass Masking by ignoring reads and forcing writes */
  LOG_WRN("--- BLIND FIRE SWEEP START ---");
  LOG_WRN("PUT YOUR HAND ON THE BOARD.");
  LOG_WRN(
      "I will vibrate 0x5A on every GPIO. Note which Pin causes Vibration!");

  struct i2c_dt_spec blind_dev = drv_bus;

  /* Safe pins search: Only skip CRITICAL pins */
  /* Skip I2C (6,8), UART (19,20), Reset (21). */
  /* UNBLOCKING: 18, 22, 23, 24 (User has custom PCB, these might be used!) */
  for (int pin = 0; pin < 32; pin++) {
    if (pin == 6 || pin == 8 || pin == 19 || pin == 20 || pin == 21)
      continue;

    LOG_INF("Testing Pin P0.%d...", pin);

    /* 1. Enable Pin with HIGH DRIVE (in case of LEDs loading the line) */
    const struct device *gpio_port = drv_slots[0].en.port;
    /* GPIO_DS_ALT_HIGH = High Drive for both 0 and 1 (or just use correct
     * flags) */
    /* Ensure we can drive the LED and the EN pin */
    gpio_pin_configure(gpio_port, pin, GPIO_OUTPUT_ACTIVE | GPIO_OUTPUT_HIGH);
    k_msleep(10); /* Wait for wake */

    /* 2. Blind Configure & Fire (Assume default 0x5A AND 0x5B) */
    /* We iterate both possible addresses in case of strapping */
    uint8_t addrs[] = {0x5A, 0x5B};

    for (int a = 0; a < 2; a++) {
      blind_dev.addr = addrs[a];

      LOG_INF("  -> Firing at 0x%02x...", blind_dev.addr);

      /* Exit Standby */
      i2c_reg_write_byte_dt(&blind_dev, DRV2605_REG_MODE,
                            DRV2605_MODE_INTERNAL);
      i2c_reg_write_byte_dt(&blind_dev, DRV2605_REG_RATED_VOLT, 0xA0);
      i2c_reg_write_byte_dt(&blind_dev, DRV2605_REG_OD_CLAMP, 0xA0);

      /* RTP Mode */
      i2c_reg_write_byte_dt(&blind_dev, DRV2605_REG_MODE, DRV2605_MODE_RTP);

      /* Fire! */
      i2c_reg_write_byte_dt(&blind_dev, DRV2605_REG_RT_PLAYBACK, 0x7F); // 50%
    }

    k_msleep(3000); /* 3s Buzz - Very Long */

    /* Stop Both */
    for (int a = 0; a < 2; a++) {
      blind_dev.addr = addrs[a];
      i2c_reg_write_byte_dt(&blind_dev, DRV2605_REG_RT_PLAYBACK, 0x00);
      i2c_reg_write_byte_dt(&blind_dev, DRV2605_REG_MODE,
                            DRV2605_MODE_INTERNAL);
    }

    /* 3. Disable Pin */
    gpio_pin_configure(gpio_port, pin, GPIO_INPUT);

    LOG_INF("Done P0.%d. Waiting...", pin);
    k_msleep(3000); /* 3s Wait */
  }
  LOG_INF("--- BLIND FIRE SWEEP END ---");

  /* Restore Known EN Pins to Output Low */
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

  while (true) {
    for (size_t i = 0; i < ARRAY_SIZE(drv_slots); i++) {
      struct i2c_dt_spec dev = drv_bus;
      uint8_t addr = 0;
      uint8_t status = 0;

      /* Bring EN high for this slot only */
      gpio_pin_set_dt(&drv_slots[i].en, 1);
      k_msleep(20);

      ret = probe_one_slot(&drv_slots[i], &addr, &status);
      if (ret < 0) {
        LOG_INF("[cfg] %s: no ACK (%d)", drv_slots[i].label, ret);
        /* Disable and continue to next slot */
        gpio_pin_set_dt(&drv_slots[i].en, 0);
        k_msleep(100);
        continue;
      }

      dev.addr = addr;
      LOG_INF("[cfg] %s: found at 0x%02x status=0x%02x", drv_slots[i].label,
              addr, status);

      ret = drv2605_configure(&dev);
      if (ret < 0) {
        LOG_ERR("[cfg] %s: config failed (%d)", drv_slots[i].label, ret);
        gpio_pin_set_dt(&drv_slots[i].en, 0);
        continue;
      }

      /* Check if we actually reset the device (Meaning we have valid control)
       */
      uint8_t check_mode = 0;
      i2c_reg_read_byte_dt(&dev, DRV2605_REG_MODE, &check_mode);
      if (check_mode == DRV2605_MODE_AUTOCAL) {
        /* Config set it to AUTOCAL, so we can write to it. Good. */
        LOG_INF("%s: ACTIVE & CONTROLLABLE! (Registers updated)",
                drv_slots[i].label);
      } else {
        LOG_WRN("%s: Registers NOT updating. Probably the Ghost?",
                drv_slots[i].label);
      }

      /* Use Real-Time Playback (RTP) mode to force vibration */
      ret = i2c_reg_write_byte_dt(&dev, DRV2605_REG_MODE, DRV2605_MODE_RTP);
      if (ret < 0) {
        LOG_ERR("Failed to set RTP mode (%d)", ret);
      } else {
        /* Dump registers to check auto-cal results */
        dump_registers(&dev, drv_slots[i].label);

        /* Drive at 100% intensity */
        ret = i2c_reg_write_byte_dt(&dev, DRV2605_REG_RT_PLAYBACK,
                                    0x7F); // 50-100%
        if (ret < 0) {
          LOG_ERR("Failed to write RTP intensity (%d)", ret);
        } else {
          LOG_INF("%s: RTP START (Driving...)", drv_slots[i].label);
          k_msleep(2000); // Vibrate for 2 seconds

          /* Stop */
          i2c_reg_write_byte_dt(&dev, DRV2605_REG_RT_PLAYBACK, 0x00);
          LOG_INF("%s: RTP STOP", drv_slots[i].label);
        }
      }

      /* Set back to internal trigger to be safe */
      i2c_reg_write_byte_dt(&dev, DRV2605_REG_MODE, DRV2605_MODE_INTERNAL);

      /* Disable this slot before moving to next */
      gpio_pin_set_dt(&drv_slots[i].en, 0);
      k_msleep(1000);
    }

    k_msleep(1000);
  }
}
