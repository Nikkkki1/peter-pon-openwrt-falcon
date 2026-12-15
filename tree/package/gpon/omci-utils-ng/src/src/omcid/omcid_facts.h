/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef OMCID_FACTS_H
#define OMCID_FACTS_H
#include "base/base.h"
#include "sysglue/omcid_rb.h"
#include "pol/pol_det.h"

void omcid_detect_render(const struct omcid_rb_ops *rb, const struct pol_det *d);

#endif
