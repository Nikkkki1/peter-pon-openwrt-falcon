# SPDX-License-Identifier: GPL-2.0-only
SFP_DIR     := src/sfp_i2c
SFP_APPLET_PURE := $(addprefix $(SFP_DIR)/,sfp_thr.c sfp_rd.c sfp_getopt.c sfp_chip.c)
SFP_APPLET_SYS  := $(addprefix $(SFP_DIR)/,sfp_i2c.c sfp_dev.c sfp_env.c sfp_chipw.c)
SFP_IO          := $(SFP_DIR)/sfp_io_rt.c
SFP_OMNG_SHARED := $(SFP_APPLET_SYS) $(SFP_APPLET_PURE) $(SFP_IO)
$(foreach f,$(SFP_OMNG_SHARED),$(eval OMNG_SH_FL_$(basename $(notdir $(f))) := -DSFP_I2C_MTD_WRITE=1))
OMNG_SH_FL_sfp_i2c := -DSFP_I2C_MTD_WRITE=1 -Dmain=sfp_i2c_verbs_main -include src/omng/applet.h
OMNG_SRC_sfp_i2c := $(SFP_DIR)/sfp_main.c
SFP_DAEMON      := $(SFP_DIR)/sfp_daemon.c
# the EEPROM default images (sfp_defaults.h, not kept in git): written at build time by sfp_defaults.py from the vendor's images
# (its --help); sfp_img.c includes it, so it is made before any program that compiles sfp_img.c
SFP_DEFAULTS    := $(SFP_DIR)/sfp_defaults.h
$(SFP_DEFAULTS): $(SFP_DIR)/sfp_defaults.py tools/vendor_mibs.py $(shell python3 -B $(SFP_DIR)/sfp_defaults.py --make-sources)
	python3 -B $(SFP_DIR)/sfp_defaults.py --out $@
	@touch $@
$(SFP_DIR)/sfp_img.c: $(SFP_DEFAULTS)
