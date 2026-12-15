/* SPDX-License-Identifier: GPL-2.0-only */
/* sfp_main.c — the omng applet `sfp_i2c`. sfp_i2c.c and the files it needs are OMNG_SHARED since omci_ngd
 * became an omng applet: its EEPROM monitor (sfp_daemon.c, linked into the omci_ngd applet) calls sfp_i2c.c's helpers (the A0
 * fields, the bit rate, write protect, the env images), and a sealed applet keeps none of its symbols global. There sfp_i2c.c is
 * compiled with its main renamed sfp_i2c_verbs_main (src/omng/tool.mk OMNG_SH_FL_sfp_i2c); this file is the applet's entry. */
int sfp_i2c_verbs_main(int argc, char **argv, char **envp);

int main(int argc, char **argv, char **envp)
{
	return sfp_i2c_verbs_main(argc, argv, envp);
}
