# omci-utils-ng

The GPON userland of the Peter-Pon image: our OMCI daemon `omcid` and the tools around it, most of them applets of one static
program, `/usr/sbin/omng`. Each applet keeps its tool's path (a link to `omng`) and its arguments.

| program | what it does |
|---|---|
| `omcid` | answers the OLT's OMCI messages as the ONT profile in force (the profile library: `src/presets/`); its own program, `/usr/sbin/omcid` |
| `omci_ngd` | writes the status files LuCI shows, following omcid's events |
| `config_onu` | applies the GPON settings at boot and from LuCI |
| `monitor` | watches the PON link and recovers it |
| `sfp_i2c` | the SFP EEPROM your router reads |
| `onu`, `optic`, `ocal`, `otop`, `gtop`, `gexdump`, `omci_simulate` | the GPON drivers' command-line tools |
| `omci_pipe`, `ocal_pipe` | send commands to omcid and ocal |
| `omci_trace`, `omci_mib` | the OMCI message log and the operator's whole set-up |
| `gh_issue`, `boot_readahead` | two small programs of their own: the GitHub issue sender, and the boot's read-ahead |

`omng --list` names every applet. Status files: `/var/run/omci-ng/*.json`.

The OpenWrt package `package/gpon/omci-utils-ng` builds this tree (its `release` target, with the package's toolchain). From
the OpenWrt tree:

```
make package/gpon/omci-utils-ng/compile V=s
```
