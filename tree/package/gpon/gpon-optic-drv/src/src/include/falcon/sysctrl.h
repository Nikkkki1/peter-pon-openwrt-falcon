/* SPDX-License-Identifier: GPL-2.0-only OR BSD-2-Clause */
#ifndef _falcon_sysctrl_compat_h
#define _falcon_sysctrl_compat_h
#include <linux/types.h>
#include <asm/mach-lantiq/falcon/lantiq_soc.h>   /* SYSCTL_SYS1 / SYSETH / SYSGPE */


static inline void sys1_hw_activate(unsigned int mask) { ltq_sysctl_activate(SYSCTL_SYS1, mask); }
static inline void sys1_hw_activate_or_reboot(unsigned int mask) { ltq_sysctl_reboot(SYSCTL_SYS1, mask); }
static inline void sys1_hw_deactivate(unsigned int mask) { ltq_sysctl_deactivate(SYSCTL_SYS1, mask); }
static inline void sys1_hw_clk_enable(unsigned int mask) { ltq_sysctl_clken(SYSCTL_SYS1, mask); }
static inline void sys1_hw_clk_disable(unsigned int mask) { ltq_sysctl_clkdis(SYSCTL_SYS1, mask); }
static inline int  sys1_hw_is_activated(unsigned int mask) { return ltq_sysctl_is_activated(SYSCTL_SYS1, mask); }
static inline void sys_eth_hw_activate(unsigned int mask) { ltq_sysctl_activate(SYSCTL_SYSETH, mask); }
static inline void sys_eth_hw_activate_or_reboot(unsigned int mask) { ltq_sysctl_reboot(SYSCTL_SYSETH, mask); }
static inline void sys_eth_hw_deactivate(unsigned int mask) { ltq_sysctl_deactivate(SYSCTL_SYSETH, mask); }
static inline void sys_eth_hw_clk_enable(unsigned int mask) { ltq_sysctl_clken(SYSCTL_SYSETH, mask); }
static inline void sys_eth_hw_clk_disable(unsigned int mask) { ltq_sysctl_clkdis(SYSCTL_SYSETH, mask); }
static inline void sys_gpe_hw_activate(unsigned int mask) { ltq_sysctl_activate(SYSCTL_SYSGPE, mask); }
static inline void sys_gpe_hw_activate_or_reboot(unsigned int mask) { ltq_sysctl_reboot(SYSCTL_SYSGPE, mask); }
static inline void sys_gpe_hw_deactivate(unsigned int mask) { ltq_sysctl_deactivate(SYSCTL_SYSGPE, mask); }
static inline void sys_gpe_hw_clk_enable(unsigned int mask) { ltq_sysctl_clken(SYSCTL_SYSGPE, mask); }
static inline void sys_gpe_hw_clk_disable(unsigned int mask) { ltq_sysctl_clkdis(SYSCTL_SYSGPE, mask); }
static inline int  sys_gpe_hw_is_activated(unsigned int mask) { return ltq_sysctl_is_activated(SYSCTL_SYSGPE, mask); }
static inline void sys_gpon_hw_activate(unsigned int mask) { ltq_sysctl_activate(SYSCTL_SYSGPE, mask); }
static inline void sys_gpon_hw_activate_or_reboot(unsigned int mask) { ltq_sysctl_reboot(SYSCTL_SYSGPE, mask); }
static inline void sys_gpon_hw_deactivate(unsigned int mask) { ltq_sysctl_deactivate(SYSCTL_SYSGPE, mask); }
static inline void sys_gpon_hw_clk_enable(unsigned int mask) { ltq_sysctl_clken(SYSCTL_SYSGPE, mask); }
static inline void sys_gpon_hw_clk_disable(unsigned int mask) { ltq_sysctl_clkdis(SYSCTL_SYSGPE, mask); }
static inline int  sys_gpon_hw_is_activated(unsigned int mask) { return ltq_sysctl_is_activated(SYSCTL_SYSGPE, mask); }

#ifndef FALCON_IRQ_GTC_DS
#define FALCON_IRQ_GTC_DS        101
#define FALCON_IRQ_GTC_US        102
#define FALCON_IRQ_IQM           85   /* TODO verify */
#define FALCON_IRQ_TMU           84
#define FALCON_IRQ_CONFIG_BREAK  92
#define FALCON_IRQ_TOD           87   /* TODO verify */
#define FALCON_IRQ_LINK1         86
#endif
#endif /* _falcon_sysctrl_compat_h */
