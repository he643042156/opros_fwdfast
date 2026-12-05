// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * RouterOS bridge2: instantiate the net/bridge tracepoints inside the module.
 *
 * Upstream instantiates them in net/core/net-traces.c under
 * IS_ENABLED(CONFIG_BRIDGE).  The standard bridge is not built here
 * (CONFIG_BRIDGE=n, bridge2.ko is the only bridge implementation), so the
 * tracepoint objects and iterator functions must live in this module or the
 * trace_br_*() calls in br_fdb.c/br_multicast.c would be left as undefined
 * symbols at modpost time.  The official 5.6.3 bridge2.ko has no bridge
 * tracepoint references at all; keeping the upstream calls compiled is a
 * 6.18-source-preserving deviation (S1-WP12S11R7-BR2-02), not a functional
 * path.
 */
#include "br_private.h"

#define CREATE_TRACE_POINTS
#include <trace/events/bridge.h>
