// SPDX-License-Identifier: GPL-2.0
/*
 * ledgroup.c - RouterOS-compatible LED group driver
 *
 * Recovered from the official RouterOS 7.26beta7 arm64 rootfs module
 * lib/modules/5.6.3/misc/ledgroup.ko
 *   sha256 e96623f5dfa91bf65682df7c8d728770057829b81f077b92e518c50bf3ce3f03
 * via server-side REA (Ghidra 12.2):
 *   - init_module   @0x101450: register 4 LED class devices named "group%u",
 *     each with 8 triggers named "group%u.%u".
 *   - ledgroup_set  @0x100304: fan a group brightness value out to the
 *     attached trigger slots as an evenly spaced on/off bar graph.
 *
 * Behavior is kept 1:1 with the official binary; only kernel-API drift
 * (Linux 5.6.3 -> 6.18.60) is adapted.  The official module is an in-tree
 * LED-group helper loaded unconditionally by nova/bin/led via
 * nv::mod::loadMany("ledgroup.ko"); nova/bin/led then reads
 * /sys/class/leds/group0/trigger.
 */

#include <linux/leds.h>
#include <linux/module.h>
#include <linux/slab.h>

#define LEDGROUP_GROUPS		4
#define LEDGROUP_TRIGGERS	8

struct ledgroup {
	struct led_classdev cdev;
	struct led_trigger triggers[LEDGROUP_TRIGGERS];
	char cdev_name[8];				/* "group%u" */
	char trigger_name[LEDGROUP_TRIGGERS][9];	/* "group%u.%u" */
};

static struct ledgroup *ledgroup_devs[LEDGROUP_GROUPS];

/*
 * Official behavior (REA 0x100304):
 *   - count how many of the group's 8 trigger slots have at least one LED
 *     attached (trigger.led_cdevs non-empty);
 *   - walk the slots again in order; for every attached slot compute
 *     threshold = slot_index * 255 / attached_count;
 *   - drive the slot with LED_FULL when requested brightness >= threshold + 1,
 *     LED_OFF otherwise.
 * The result is a bar graph whose lit fraction follows group brightness.
 */
static void ledgroup_set(struct led_classdev *cdev, enum led_brightness brightness)
{
	struct ledgroup *group = container_of(cdev, struct ledgroup, cdev);
	unsigned int attached = 0;
	unsigned int index = 0;
	unsigned int i;

	for (i = 0; i < LEDGROUP_TRIGGERS; i++) {
		if (!list_empty(&group->triggers[i].led_cdevs))
			attached++;
	}

	for (i = 0; i < LEDGROUP_TRIGGERS; i++) {
		unsigned int threshold;
		enum led_brightness value;

		if (list_empty(&group->triggers[i].led_cdevs))
			continue;

		threshold = attached ? (index * 255) / attached : 0;
		index++;

		value = (brightness >= threshold + 1) ? LED_FULL : LED_OFF;
		led_trigger_event(&group->triggers[i], value);
	}
}

static int __init ledgroup_register(unsigned int id)
{
	struct ledgroup *group;
	unsigned int i;
	int ret;

	group = kzalloc(sizeof(*group), GFP_KERNEL);
	if (!group)
		return -ENOMEM;

	snprintf(group->cdev_name, sizeof(group->cdev_name), "group%u", id);
	group->cdev.name = group->cdev_name;
	group->cdev.max_brightness = 255;
	group->cdev.brightness_set = ledgroup_set;

	ret = led_classdev_register_ext(NULL, &group->cdev, NULL);
	if (ret)
		goto err_free;

	for (i = 0; i < LEDGROUP_TRIGGERS; i++) {
		snprintf(group->trigger_name[i], sizeof(group->trigger_name[i]),
			 "group%u.%u", id, i);
		group->triggers[i].name = group->trigger_name[i];
		ret = led_trigger_register(&group->triggers[i]);
		if (ret) {
			while (i--)
				led_trigger_unregister(&group->triggers[i]);
			led_classdev_unregister(&group->cdev);
			goto err_free;
		}
	}

	ledgroup_devs[id] = group;
	return 0;

err_free:
	kfree(group);
	return ret;
}

static void ledgroup_unregister(unsigned int id)
{
	struct ledgroup *group = ledgroup_devs[id];
	unsigned int i;

	if (!group)
		return;

	for (i = 0; i < LEDGROUP_TRIGGERS; i++)
		led_trigger_unregister(&group->triggers[i]);
	led_classdev_unregister(&group->cdev);
	kfree(group);
	ledgroup_devs[id] = NULL;
}

static int __init ledgroup_init(void)
{
	unsigned int id;
	int ret;

	for (id = 0; id < LEDGROUP_GROUPS; id++) {
		ret = ledgroup_register(id);
		if (ret) {
			while (id--)
				ledgroup_unregister(id);
			return ret;
		}
	}

	return 0;
}

static void __exit ledgroup_exit(void)
{
	unsigned int id;

	for (id = 0; id < LEDGROUP_GROUPS; id++)
		ledgroup_unregister(id);
}

module_init(ledgroup_init);
module_exit(ledgroup_exit);

MODULE_DESCRIPTION("RouterOS-compatible LED group driver (ledgroup)");
MODULE_LICENSE("GPL");
