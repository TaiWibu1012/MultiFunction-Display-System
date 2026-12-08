// SPDX-License-Identifier: GPL-2.0-only
/**
 * @file mfds_ctrl.c
 * @brief Multi-Function Display System (MFDS) Kiosk Hardware Platform Driver
 *
 * Provides hardware supervisory capabilities for a 24/7 headless Kiosk:
 *  - Physical Push Button with debouncing & threaded interrupt for screen toggle.
 *  - Kiosk Status LED showing operational / screen power state.
 *  - SoC Thermal Telemetry from BCM2711 thermal zone.
 *  - Userspace sysfs interface with sysfs_notify for real-time reactivity.
 *
 * Target: Raspberry Pi 4 Model B (Broadcom BCM2711) - Linux 6.6+ (aarch64)
 */

#include <linux/init.h>
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/platform_device.h>
#include <linux/of.h>
#include <linux/of_device.h>
#include <linux/gpio/consumer.h>
#include <linux/interrupt.h>
#include <linux/irq.h>
#include <linux/sysfs.h>
#include <linux/device.h>
#include <linux/mutex.h>
#include <linux/jiffies.h>
#include <linux/timekeeping.h>
#include <linux/workqueue.h>
#include <linux/thermal.h>
#include <linux/kstrtox.h>
#include <linux/version.h>

#define DRIVER_NAME "mfds_ctrl"
#define BTN_SETTLE_DELAY_MS 25
#define DEBOUNCE_DELAY_MS 250

struct mfds_kiosk_dev {
	struct device *dev;
	struct gpio_desc *btn_gpiod;
	struct gpio_desc *led_gpiod;
	int btn_irq;
	struct mutex lock;
	struct delayed_work btn_work;
	unsigned int button_count;
	bool screen_active;
	bool led_state;
	bool removing;
	u64 last_btn_ns;
	u64 last_heartbeat;
	struct thermal_zone_device *tz_dev;
};

/* Delayed Work Handler (Process Context after 25ms contact settle) */
static void mfds_btn_work_fn(struct work_struct *work)
{
	struct mfds_kiosk_dev *mdev = container_of(work, struct mfds_kiosk_dev, btn_work.work);
	u64 now_ns = ktime_get_boottime_ns();
	unsigned int btn_count;
	bool active;

	mutex_lock(&mdev->lock);

	if (mdev->removing) {
		mutex_unlock(&mdev->lock);
		return;
	}

	/* Verify button is actually pressed after settle delay (ignore release bounce) */
	if (!mdev->btn_gpiod || gpiod_get_value_cansleep(mdev->btn_gpiod) <= 0) {
		mutex_unlock(&mdev->lock);
		return;
	}

	/* Software debouncing via monotonic boottime nanoseconds */
	if (mdev->last_btn_ns != 0 &&
	    (now_ns - mdev->last_btn_ns) < ((u64)DEBOUNCE_DELAY_MS * NSEC_PER_MSEC)) {
		mutex_unlock(&mdev->lock);
		return;
	}

	mdev->last_btn_ns = now_ns;

	/* Register button event */
	mdev->button_count++;

	/* Toggle display screen state and sync LED */
	mdev->screen_active = !mdev->screen_active;
	mdev->led_state = mdev->screen_active;

	if (mdev->led_gpiod)
		gpiod_set_value_cansleep(mdev->led_gpiod, mdev->led_state ? 1 : 0);

	btn_count = mdev->button_count;
	active = mdev->screen_active;

	mutex_unlock(&mdev->lock);

	dev_info(mdev->dev, "Kiosk button pressed #%u -> Screen Power: %s\n",
		 btn_count, active ? "ON" : "OFF");

	/* Notify userspace sysfs listeners (poll/select/epoll) */
	sysfs_notify(&mdev->dev->kobj, NULL, "screen_power");
	sysfs_notify(&mdev->dev->kobj, NULL, "button_count");
	sysfs_notify(&mdev->dev->kobj, NULL, "led_state");
}

/* Top-half Interrupt Service Routine (Non-blocking Interrupt Context) */
static irqreturn_t mfds_btn_isr(int irq, void *dev_id)
{
	struct mfds_kiosk_dev *mdev = dev_id;

	if (!READ_ONCE(mdev->removing))
		mod_delayed_work(system_wq, &mdev->btn_work,
				 msecs_to_jiffies(BTN_SETTLE_DELAY_MS));

	return IRQ_HANDLED;
}

/* --- Sysfs Attributes --- */

static ssize_t screen_power_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct mfds_kiosk_dev *mdev = dev_get_drvdata(dev);
	bool active;

	mutex_lock(&mdev->lock);
	active = mdev->screen_active;
	mutex_unlock(&mdev->lock);

	return sysfs_emit(buf, "%d\n", active ? 1 : 0);
}

static ssize_t screen_power_store(struct device *dev, struct device_attribute *attr,
				  const char *buf, size_t count)
{
	struct mfds_kiosk_dev *mdev = dev_get_drvdata(dev);
	bool new_state;
	int ret;

	ret = kstrtobool(buf, &new_state);
	if (ret)
		return ret;

	mutex_lock(&mdev->lock);
	mdev->screen_active = new_state;
	mdev->led_state = new_state;
	if (mdev->led_gpiod)
		gpiod_set_value_cansleep(mdev->led_gpiod, mdev->led_state ? 1 : 0);
	mutex_unlock(&mdev->lock);

	sysfs_notify(&dev->kobj, NULL, "screen_power");
	sysfs_notify(&dev->kobj, NULL, "led_state");
	return count;
}
static DEVICE_ATTR_RW(screen_power);

static ssize_t button_count_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct mfds_kiosk_dev *mdev = dev_get_drvdata(dev);
	unsigned int count;

	mutex_lock(&mdev->lock);
	count = mdev->button_count;
	mutex_unlock(&mdev->lock);

	return sysfs_emit(buf, "%u\n", count);
}
static DEVICE_ATTR_RO(button_count);

static ssize_t led_state_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct mfds_kiosk_dev *mdev = dev_get_drvdata(dev);
	bool state;

	mutex_lock(&mdev->lock);
	state = mdev->led_state;
	mutex_unlock(&mdev->lock);

	return sysfs_emit(buf, "%d\n", state ? 1 : 0);
}

static ssize_t led_state_store(struct device *dev, struct device_attribute *attr,
			       const char *buf, size_t count)
{
	struct mfds_kiosk_dev *mdev = dev_get_drvdata(dev);
	bool new_state;
	int ret;

	ret = kstrtobool(buf, &new_state);
	if (ret)
		return ret;

	mutex_lock(&mdev->lock);
	mdev->led_state = new_state;
	if (mdev->led_gpiod)
		gpiod_set_value_cansleep(mdev->led_gpiod, mdev->led_state ? 1 : 0);
	mutex_unlock(&mdev->lock);

	/* DEF-07: Awaken pollers on led_state changes */
	sysfs_notify(&dev->kobj, NULL, "led_state");

	return count;
}
static DEVICE_ATTR_RW(led_state);

static struct thermal_zone_device *mfds_get_thermal_zone_locked(struct mfds_kiosk_dev *mdev)
{
	struct thermal_zone_device *tz;

	if (!IS_ERR_OR_NULL(mdev->tz_dev))
		return mdev->tz_dev;

	tz = thermal_zone_get_zone_by_name("cpu-thermal");
	if (IS_ERR_OR_NULL(tz))
		tz = thermal_zone_get_zone_by_name("bcm2711_thermal");

	if (!IS_ERR_OR_NULL(tz)) {
		mdev->tz_dev = tz;
		return mdev->tz_dev;
	}

	mdev->tz_dev = NULL;
	return NULL;
}

static ssize_t temp_mc_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct mfds_kiosk_dev *mdev = dev_get_drvdata(dev);
	struct thermal_zone_device *tz;
	int temp = 0;
	int ret;

	mutex_lock(&mdev->lock);
	tz = mfds_get_thermal_zone_locked(mdev);
	mutex_unlock(&mdev->lock);

	if (!tz)
		return -ENODATA;

	ret = thermal_zone_get_temp(tz, &temp);
	if (ret) {
		if (ret == -ENODEV) {
			mutex_lock(&mdev->lock);
			if (mdev->tz_dev == tz)
				mdev->tz_dev = NULL;
			mutex_unlock(&mdev->lock);
		}
		return ret;
	}

	return sysfs_emit(buf, "%d\n", temp);
}
static DEVICE_ATTR_RO(temp_mc);

static ssize_t temp_c_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct mfds_kiosk_dev *mdev = dev_get_drvdata(dev);
	struct thermal_zone_device *tz;
	int temp = 0;
	int abs_temp;
	int ret;

	mutex_lock(&mdev->lock);
	tz = mfds_get_thermal_zone_locked(mdev);
	mutex_unlock(&mdev->lock);

	if (!tz)
		return -ENODATA;

	ret = thermal_zone_get_temp(tz, &temp);
	if (ret) {
		if (ret == -ENODEV) {
			mutex_lock(&mdev->lock);
			if (mdev->tz_dev == tz)
				mdev->tz_dev = NULL;
			mutex_unlock(&mdev->lock);
		}
		return ret;
	}

	abs_temp = abs(temp);
	return sysfs_emit(buf, "%s%d.%d C\n",
			  temp < 0 ? "-" : "",
			  abs_temp / 1000,
			  (abs_temp % 1000) / 100);
}
static DEVICE_ATTR_RO(temp_c);

/* Standardized SoC telemetry attribute per ipc-deploy-kiosk workflow */
static ssize_t soc_temp_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	return temp_c_show(dev, attr, buf);
}
static DEVICE_ATTR_RO(soc_temp);

static ssize_t heartbeat_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct mfds_kiosk_dev *mdev = dev_get_drvdata(dev);
	u64 last;

	mutex_lock(&mdev->lock);
	last = mdev->last_heartbeat;
	mutex_unlock(&mdev->lock);

	return sysfs_emit(buf, "%llu\n", last);
}

static ssize_t heartbeat_store(struct device *dev, struct device_attribute *attr,
			       const char *buf, size_t count)
{
	struct mfds_kiosk_dev *mdev = dev_get_drvdata(dev);
	u64 hb;

	if (count == 0)
		return -EINVAL;

	mutex_lock(&mdev->lock);
	hb = get_jiffies_64();
	mdev->last_heartbeat = hb;
	mutex_unlock(&mdev->lock);

	dev_dbg(dev, "Heartbeat ping received from userspace kiosk (jiffies=%llu)\n", hb);
	return count;
}
static DEVICE_ATTR_RW(heartbeat);

static struct attribute *mfds_attrs[] = {
	&dev_attr_screen_power.attr,
	&dev_attr_button_count.attr,
	&dev_attr_led_state.attr,
	&dev_attr_temp_mc.attr,
	&dev_attr_temp_c.attr,
	&dev_attr_soc_temp.attr,
	&dev_attr_heartbeat.attr,
	NULL,
};
ATTRIBUTE_GROUPS(mfds);

/* --- Platform Driver Lifecycle --- */

static int mfds_kiosk_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct mfds_kiosk_dev *mdev;
	int ret;

	mdev = devm_kzalloc(dev, sizeof(*mdev), GFP_KERNEL);
	if (!mdev)
		return -ENOMEM;

	mdev->dev = dev;
	mutex_init(&mdev->lock);
	INIT_DELAYED_WORK(&mdev->btn_work, mfds_btn_work_fn);
	mdev->removing = false;
	mdev->screen_active = true;
	mdev->led_state = true;
	mdev->last_btn_ns = 0;
	platform_set_drvdata(pdev, mdev);

	/* Acquire optional GPIO descriptors from Device Tree */
	mdev->btn_gpiod = devm_gpiod_get_optional(dev, "button", GPIOD_IN);
	if (IS_ERR(mdev->btn_gpiod))
		return dev_err_probe(dev, PTR_ERR(mdev->btn_gpiod),
				     "Failed to acquire button GPIO\n");

	mdev->led_gpiod = devm_gpiod_get_optional(dev, "led", GPIOD_OUT_HIGH);
	if (IS_ERR(mdev->led_gpiod))
		return dev_err_probe(dev, PTR_ERR(mdev->led_gpiod),
				     "Failed to acquire LED GPIO\n");

	/* Configure interrupt if button GPIO is present */
	if (mdev->btn_gpiod) {
		mdev->btn_irq = gpiod_to_irq(mdev->btn_gpiod);
		if (mdev->btn_irq < 0)
			return dev_err_probe(dev, mdev->btn_irq,
					     "Failed to map button GPIO to IRQ\n");

		if (mdev->btn_irq > 0) {
			unsigned int irq_flags = irq_get_trigger_type(mdev->btn_irq);

			if (!irq_flags)
				irq_flags = gpiod_is_active_low(mdev->btn_gpiod) ?
					    IRQF_TRIGGER_FALLING : IRQF_TRIGGER_RISING;

			ret = devm_request_irq(dev, mdev->btn_irq,
					       mfds_btn_isr,
					       irq_flags,
					       "mfds_button", mdev);
			if (ret)
				return dev_err_probe(dev, ret,
						     "Failed to register IRQ %d\n",
						     mdev->btn_irq);
		}
	}

	mdev->last_heartbeat = get_jiffies_64();

	/* Locate BCM2711 SoC thermal zone lazily (never fail probe if unavailable) */
	mutex_lock(&mdev->lock);
	mfds_get_thermal_zone_locked(mdev);
	mutex_unlock(&mdev->lock);

	dev_info(dev, "MFDS Kiosk Platform Controller initialized (IRQ=%d, LED=%s, Thermal=%s)\n",
		 mdev->btn_irq,
		 mdev->led_gpiod ? "GPIO" : "Virtual",
		 !IS_ERR_OR_NULL(mdev->tz_dev) ? "Active" : "Deferred");

	return 0;
}

static void mfds_kiosk_cleanup(struct platform_device *pdev)
{
	struct mfds_kiosk_dev *mdev = platform_get_drvdata(pdev);

	if (!mdev)
		return;

	mutex_lock(&mdev->lock);
	WRITE_ONCE(mdev->removing, true);
	mutex_unlock(&mdev->lock);

	if (mdev->btn_irq > 0)
		disable_irq(mdev->btn_irq);

	cancel_delayed_work_sync(&mdev->btn_work);

	mutex_lock(&mdev->lock);
	if (mdev->led_gpiod)
		gpiod_set_value_cansleep(mdev->led_gpiod, 0);
	mutex_unlock(&mdev->lock);

	dev_info(&pdev->dev, "MFDS Kiosk Platform Controller unloaded\n");
}

#if LINUX_VERSION_CODE >= KERNEL_VERSION(6, 11, 0)
static void mfds_kiosk_remove(struct platform_device *pdev)
{
	mfds_kiosk_cleanup(pdev);
}
#else
static int mfds_kiosk_remove(struct platform_device *pdev)
{
	mfds_kiosk_cleanup(pdev);
	return 0;
}
#endif

static const struct of_device_id mfds_of_match[] = {
	{ .compatible = "mfds,kiosk-ctrl" },
	{ /* sentinel */ }
};
MODULE_DEVICE_TABLE(of, mfds_of_match);

static struct platform_driver mfds_platform_driver = {
	.probe = mfds_kiosk_probe,
	.remove = mfds_kiosk_remove,
	.driver = {
		.name = DRIVER_NAME,
		.of_match_table = mfds_of_match,
		.dev_groups = mfds_groups,
	},
};

module_platform_driver(mfds_platform_driver);

MODULE_LICENSE("GPL");
MODULE_AUTHOR("Tai Le <lephuctai10@gmail.com>");
MODULE_DESCRIPTION("Multi-Function Display System (MFDS) Kiosk Hardware Platform Driver");
MODULE_VERSION("1.0.0");
