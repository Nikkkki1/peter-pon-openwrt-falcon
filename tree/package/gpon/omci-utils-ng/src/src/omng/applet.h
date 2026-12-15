/* SPDX-License-Identifier: GPL-2.0-only */
/* applet.h — force-included into every applet source of omng: main is compiled as omng_<applet>_main (-Dmain=…),
 * and this is its prototype (the build is -Wmissing-prototypes). */
int main(int argc, char **argv, char **envp);
