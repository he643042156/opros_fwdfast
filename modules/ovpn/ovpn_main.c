// SPDX-License-Identifier: GPL-2.0
/*
 * ovpn_main.c - misc device /dev/ovpn and module entry points.
 *
 * REA evidence:
 *   init_module        0x105950  -> misc_register(&ovpn_miscdev)
 *   cleanup_module     0x105990  -> misc_deregister(&ovpn_miscdev)
 *   .data 0x104ab0     struct miscdevice { .minor = 0xfb (251),
 *                        .name = 0x104ecc "ovpn", .fops = 0x104b00 }
 *   .data 0x104b00     file_operations: owner=__this_module,
 *                        read=0x1005d0, poll=0x1003d8, unlocked_ioctl=0x1008ac,
 *                        compat_ioctl=0x1008ac, open=0x100480, release=0x100444
 *
 * The vendor module carries no MODULE_LICENSE() string.  The 6.18 port must
 * declare GPL because crypto_aead_encrypt()/crypto_aead_decrypt() are
 * EXPORT_SYMBOL_GPL and the loader refuses GPL-only symbols otherwise.
 */

#include <linux/module.h>
#include <linux/miscdevice.h>
#include <linux/fs.h>
#include <linux/poll.h>

#include "ovpn.h"

struct file_operations ovpn_fops = {
	.owner		= THIS_MODULE,
	.read		= ovpn_read,
	.poll		= ovpn_poll,
	.unlocked_ioctl	= ovpn_fioctl,
	.compat_ioctl	= ovpn_fioctl,
	.open		= ovpn_fopen,
	.release	= ovpn_frelease,
};

static struct miscdevice ovpn_miscdev = {
	.minor	= OVPN_MISC_MINOR,
	.name	= OVPN_NAME,
	.fops	= &ovpn_fops,
};

static int __init ovpn_init_module(void)
{
	int err;

	err = misc_register(&ovpn_miscdev);
	if (err < 0)
		pr_err("ovpn: failed to register device\n");

	return err;
}

static void __exit ovpn_cleanup_module(void)
{
	misc_deregister(&ovpn_miscdev);
}

module_init(ovpn_init_module);
module_exit(ovpn_cleanup_module);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("RouterOS-compatible OpenVPN data channel offload");
