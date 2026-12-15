# SPDX-License-Identifier: GPL-2.0-only
.DEFAULT_GOAL := all

GH_DIR      := src/gh_issue
GH_PURE     := $(GH_DIR)/gh_pure.c src/common/omng_status.c
GH_SYS      := $(GH_DIR)/gh_issue.c $(GH_DIR)/gh_net.c $(GH_DIR)/gh_seal.c src/common/omng_release.c
# the staging dir's libuclient + libubox: -isystem as omcid's glue (OMCID_GLUE_FL), linked as shared objects (libustream-ssl is
# libuclient's dlopen; recursive: TARGET_STAGING is src/omcid/tool.mk's, read after this file)
GH_LIBS      = -L$(TARGET_STAGING)/usr/lib -Wl,-rpath-link,$(TARGET_STAGING)/usr/lib -luclient -lubox -lz -lmbedcrypto
$(BM)/gh_issue: $(GH_SYS) $(GH_PURE) $(REL)/libng.a
	$(OMCID_GLUE_CHK)
	$(CC) $(STATICFL) $(LTO_LD) -Isrc/common $(OMCID_GLUE_FL) $(LDDYN) -o $@ $(GH_SYS) $(GH_PURE) $(REL)/libng.a $(GH_LIBS)

$(BM)/gh_issue.stripped: $(BM)/gh_issue
	$(STRIP) -o $@ $<
