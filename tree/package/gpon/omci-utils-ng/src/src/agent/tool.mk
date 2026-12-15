# SPDX-License-Identifier: GPL-2.0-only
.DEFAULT_GOAL := all

AGENT_DIR := src/agent
OMNG_SRC_agent := $(addprefix $(AGENT_DIR)/,agent.c ag_json.c ag_state.c ag_events.c ag_timer.c ag_auth.c ag_issue.c ag_inspect.c \
                    ag_fwlive.c ag_wait.c ag_monitor.c ag_model.c)
