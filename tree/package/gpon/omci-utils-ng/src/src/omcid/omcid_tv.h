/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef OMCID_TV_H
#define OMCID_TV_H
#include "base/base.h"

struct omci_ctx;
struct omcid_rb_ops;

/* is group da (the multicast core's address form: IPv4 in da[0..3], IPv6 whole) a TV channel? NULL = yes, else why
 * not: "link_local" · "protocol" · "outside_list" (the rules: omcid_tv.c). The OLT's channel lists are read from mib through
 * the Service Map's multicast services (their ME 309 / 65531 profiles and service packages); NULL mib = no list */
struct mib;
const char *omcid_tv_not_tv(struct mib *mib, const u8 da[16]);
/* the TV channels among every group the core holds (the Service Map's services[].traffic.channels, tv.json watching.channels) */
u32 omcid_tv_channels(struct mib *mib);

/* once, after omcid_svc_init (the ctx whose MIB the document reads; the state starts over) */
void omcid_tv_init(struct omci_ctx *ctx);
/* every main-loop pass, after omcid_svc_tick (now = mono ms, truncated: compared by unsigned difference) */
void omcid_tv_tick(struct omci_ctx *ctx, u32 now_ms);
/* the ubus method `tv`: the members into the caller's open table; marks a reader (the counters are then read every 10 s) */
void omcid_tv_ubus(const struct omcid_rb_ops *rb);
u32  omcid_tv_doc(char *buf, u32 cap);
#define OMCID_TV_DOC_CAP 98304u      /* 96 KiB */
void omcid_tv_set_pid(u32 pid);      /* the document's header (unset = null) */
void omcid_tv_doc_at(const char *path);   /* NULL = not written (the unit tests) */
#define OMCID_TV_DOC "/var/run/omci-ng/tv.json"

/* the document's bounds (each list says its total beside it: `acl_total`, `ranges_total`, …) */
#define OMCID_TV_SVC_MAX   4u     /* multicast services */
#define OMCID_TV_ACL_MAX   32u    /* access-control rows per service (dynamic + static) */
#define OMCID_TV_RANGE_MAX 16u    /* ME 281 address rows per service */
#define OMCID_TV_PKG_MAX   8u     /* ME 310 service packages */
#define OMCID_TV_CHAN_MAX  64u    /* joined groups */
#define TV_READ_WATCHED_MS 10000u
#define TV_READ_IDLE_MS    60000u
#define TV_WATCH_MS        60000u
#define TV_WRITE_MIN_MS    1000u

#endif
