/* SPDX-License-Identifier: GPL-2.0-only */
#include "omcid.h"
#include "base/base.h"

extern const struct omcid_group *const __start_omcid_groups[] __attribute__((weak));
extern const struct omcid_group *const __stop_omcid_groups[] __attribute__((weak));

u32 omcid_group_count(void)
{
	if (!__start_omcid_groups || !__stop_omcid_groups)
		return 0;
	return (u32)(__stop_omcid_groups - __start_omcid_groups);
}

const struct omcid_group *omcid_group_at(u32 i)
{
	return i < omcid_group_count() ? __start_omcid_groups[i] : NULL;
}

const struct me_class *omci_me_class_find(u16 class_id)
{
	for (u32 g = 0; g < omcid_group_count(); g++) {
		const struct omcid_group *grp = __start_omcid_groups[g];
		for (u32 i = 0; i < grp->nclasses; i++)
			if (grp->classes[i]->class_id == class_id)
				return grp->classes[i];
	}
	return NULL;
}

bool omcid_class_is_capability(u16 class_id)
{
	for (u32 g = 0; g < omcid_group_count(); g++) {
		const struct omcid_group *grp = __start_omcid_groups[g];
		for (u32 i = 0; i < grp->nclasses; i++)
			if (grp->classes[i]->class_id == class_id)
				return grp->classes[i]->persona_gated;
	}
	return false;
}

void omcid_groups_reset(struct omci_ctx *ctx)
{
	for (u32 g = 0; g < omcid_group_count(); g++)
		if (__start_omcid_groups[g]->reset)
			__start_omcid_groups[g]->reset(ctx);
}
