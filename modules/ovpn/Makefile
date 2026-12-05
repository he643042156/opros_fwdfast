# SPDX-License-Identifier: GPL-2.0
#
# Usage (do not run until the shared kernel tree is released):
#   make KDIR=/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev
#
# The module is out-of-tree; it must not be added to the kernel tree's
# Kconfig/Makefile.  Install target used by the official ppp daemon:
#   /lib/modules/6.18.60/misc/ovpn.ko
#
KDIR ?= /lib/modules/$(shell uname -r)/build
PWD  := $(shell pwd)

all:
	$(MAKE) -C $(KDIR) M=$(PWD) modules

modules_install:
	$(MAKE) -C $(KDIR) M=$(PWD) modules_install

clean:
	$(MAKE) -C $(KDIR) M=$(PWD) clean

.PHONY: all modules_install clean
