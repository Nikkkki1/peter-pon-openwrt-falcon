# SPDX-License-Identifier: Apache-2.0
define luci_override_findrev
$(shell cd '$(LUCI_OVERRIDE_FEED)' 2>/dev/null && git log -1 >/dev/null 2>&1 && \
  set -- $$(git log -1 --format="%ct %h" --abbrev=7 -- $(if $(1),. ':(exclude)po',po)) && [ -n "$$1" ] && \
  printf '%s.%05d~%s' "$$(date --utc --date="@$$1" "+%y.%j")" "$$(($$1 % 86400))" "$$2")
endef
ifeq ($(DUMP),)
  _lo_po := $(strip $(call luci_override_findrev))
  _lo_src := $(strip $(call luci_override_findrev,1))
  _lo_branch := $(strip $(shell cd '$(LUCI_OVERRIDE_FEED)' 2>/dev/null && git log -1 >/dev/null 2>&1 && { \
	branch=$$(git branch --format='%(refname:strip=3)' --remote --no-abbrev --contains 2>/dev/null | tail -n1); \
	branch=$${branch:-$$(git -c core.abbrev=7 branch --format='%(refname:strip=2)' --contains 2>/dev/null | tail -n1)}; \
	if [ "$$branch" != "master" ]; then echo "LuCI $${branch:-unknown} branch"; else echo "LuCI Master"; fi; }))
  ifneq ($(_lo_po),)
    PKG_PO_VERSION := $(_lo_po)
  endif
  ifneq ($(_lo_src),)
    PKG_SRC_VERSION := $(_lo_src)
  endif
  ifneq ($(_lo_branch),)
    PKG_GITBRANCH := $(_lo_branch)
  endif
endif
