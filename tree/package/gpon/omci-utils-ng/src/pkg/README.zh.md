# omci-utils-ng

Peter-Pon 固件中的 GPON 用户态程序：我们自己的 OMCI 守护进程 `omcid`，以及围绕它的工具——其中大多数是一个静态程序
`/usr/sbin/omng` 的小程序（applet）。每个小程序保留其工具原来的路径（指向 `omng` 的链接）和参数。

| 程序 | 作用 |
|---|---|
| `omcid` | 以当前生效的 ONT 配置文件（配置文件库：`src/presets/`）的身份应答 OLT 的 OMCI 消息；独立程序 `/usr/sbin/omcid` |
| `omci_ngd` | 跟随 omcid 的事件，写出 LuCI 显示的状态文件 |
| `config_onu` | 在启动时和从 LuCI 应用 GPON 设置 |
| `monitor` | 监视 PON 链路并在出错时恢复 |
| `sfp_i2c` | 路由器读取的 SFP EEPROM |
| `onu`、`optic`、`ocal`、`otop`、`gtop`、`gexdump`、`omci_simulate` | GPON 驱动的命令行工具 |
| `omci_pipe`、`ocal_pipe` | 向 omcid 和 ocal 发送命令 |
| `omci_trace`、`omci_mib` | OMCI 消息记录和运营商下发的完整配置 |
| `gh_issue`、`boot_readahead` | 两个独立的小程序：向 GitHub 提交问题报告，以及启动时的预读 |

`omng --list` 列出所有小程序。状态文件：`/var/run/omci-ng/*.json`。

本目录由 OpenWrt 软件包 `package/gpon/omci-utils-ng` 构建（使用该软件包的工具链执行其 `release` 目标）。在 OpenWrt
目录中运行：

```
make package/gpon/omci-utils-ng/compile V=s
```
