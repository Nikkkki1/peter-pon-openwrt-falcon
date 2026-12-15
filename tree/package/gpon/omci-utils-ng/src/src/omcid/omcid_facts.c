/* SPDX-License-Identifier: GPL-2.0-only */
#include "omcid_facts.h"

void omcid_detect_render(const struct omcid_rb_ops *rb, const struct pol_det *d)
{
	rb->boolean(rb->u, "down_seen", d->down_seen);
	rb->u32(rb->u, "cycles", d->cycles);
	rb->str(rb->u, "cycle", !d->prov.armed ? "none" : d->prov_fired ? "provisioned" : d->prov.upload ? "uploading" : "reset");
	rb->u32(rb->u, "signatures", d->nsig);
	rb->u32(rb->u, "provisioned", d->n_provisioned);
	rb->u32(rb->u, "refused", d->n_refused);
	rb->u32(rb->u, "refused_fresh", d->n_fresh);
	rb->u32(rb->u, "stalls", d->n_stall);
	rb->u32(rb->u, "stalls_routine", d->n_routine);
	rb->u32(rb->u, "o5_silences", d->n_o5);
}
