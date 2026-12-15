# lib/ — what no C library has

omci-utils-ng's programs (`omng` with every applet, `omci_ngd` included; OUR `omcid`; `gh_issue`, `boot_readahead`; the tests) are
musl programs. **Everything musl has is called as
musl** — the memory and string functions, `getenv`, the formatter (`snprintf` / `vsnprintf` / `dprintf`), every system call,
`posix_spawn`. What is left is here, one library per job, each with the reason no library serves it.

`#include "<name>/<name>.h"` (the build passes `-Ilib`); one archive, `build/mips/libng.a`. PURE libraries also compile for
the x86_64 host; SYS libraries are MIPS only.

| library | tier | what | why ours |
|---|---|---|---|
| `base/` | both | `u8`…`s64`, `ATTR_PRINTF`, `ARRAY_LEN`, `MIPS_IOC` (+ musl's `MIN`/`MAX` from `<sys/param.h>`) | shorthand no library defines with these names (libubox's `ARRAY_SIZE` would collide in the programs that include it); an ioctl encoder that names the MIPS numbers on the host too |
| `str/` | PURE | `strbuf` + `sb_*` (the bounded builder), `sb_path_join`, `str_eq` (NULL-safe), `str_startswith` | no library has a builder that LATCHES on overflow (later appends no-ops, always terminated, one check at the end) instead of truncating silently, nor a path join that refuses a traversal component |
| `parse/` | PURE | `parse_u32` / `_s32` / `_u64` / `_s64` (+ `_full`), `parse_mac` | `strtoul` accepts what a configuration value must refuse (a `-` on an unsigned wraps, no digits gives 0, trailing garbage, overflow only through errno) |
| `arena/` | PURE | `struct arena`, `arena_*` | the tools keep no heap (a fixed footprint over months of uptime); musl's malloc is a general allocator |
| `crc32/` | PURE | `crc32_ieee` (zlib's), `crc32_aal5` (OMCI) | zlib is a SHARED library and `omng` stays one static program; AAL5 is in no library |
| `sha256/` | PURE | SHA-256, HMAC-SHA256 | musl has no hash (its crypt's SHA-256 is internal) |
| `sha512crypt/` | PURE | `crypt_sha512` (SHA-512 crypt, "$6$": the agent's login token hash) — musl 1.2.6's own file, imported (`sha512crypt/README.md`) | musl's crypt() links all five of its algorithms into a static program (~23 KB for the four unused); the SHA-512 routine is not public |
| `json/` | PURE | `struct jv` + `jv_*` / `jit_*` (a value as a span of the text, a dotted path, iteration, unescape) and `jv_strict` (ONE RFC 8259 text) | json-c is a SHARED library (a static `omng` cannot use it) and builds a tree; the agent applet and OUR omcid (the persona library) read documents in place — one reader for both |
| `ucf/` | PURE + SYS | UCI files: parse, query, delta, the atomic commit under uci's lock | libuci is a SHARED library (a static `omng` cannot use it) |
| `mtd/` | PURE + SYS | `/proc/mtd` rows (`mtd_rows`, `mtd_row_find`, `mtd_name_of`, + their sysfs offsets: `mtd_rows_load`), the kernel command line's `mtdparts=` (`mtdparts_value`, `mtdparts_parse`), U-Boot's slot naming (`mtd_slot_by_names`), the o32 MTD ioctl ABI and `mtd_erase` (the caller names its rule for a locked block) | no library parses /proc/mtd or mtdparts= (mtd-utils' libmtd reads sysfs and is a SHARED library); one parser for every program reads an unprintable name, a name on two rows and a second mtdparts= device the same way, and the ioctl numbers live in one place |
| `uenv/` | PURE + SYS | the U-Boot environment: both copies, CRC, the redundant-flag protocol, the MTD writer | no library has it (fw_printenv / fw_setenv are programs); it is the writer next to `goi_config` |
| `gpon/` | PURE + SYS | `/dev/onu0` / `/dev/optic0`: the exchange, the CLI ioctl, the event FIFO; the CLI text the vendor tools send (`gpon_cli_args`, `gpon_join_*`: each word + one space, the running-total bound — PURE, `cli_join.c`) | the GPON drivers' ABI (7.5.1); the join is ONE copy for `onu`, `optic` and `config_onu boot`'s in-process driver words |
| `io/` | SYS | `io_read_full` / `io_write_all` (EINTR / EAGAIN), `io_read_file`, `io_replace_file` (atomic), the FIFO write-open (never blocks for ever), `io_flock_timeout`, unix sockets by path, `io_random` | musl has the system calls, not these composites; -errno returns, `O_CLOEXEC` on every fd they open |
| `mono/` | SYS | `mono_ms` / `mono_us` (fail closed), `mono_sleep_ms` (resumes after signals), `mono_timerfd_arm_ms` | a failing `clock_gettime` read as 0 makes every bounded wait wait for ever; here a failure is past every deadline |
| `proc/` | SYS | `proc_spawn` (musl's `posix_spawn`), `proc_wait` (TERM, grace, KILL, always reaped), `proc_capture` / `proc_capture_ex` (the ONE capture loop: the caller's env and stderr choice, the cut reported) | `posix_spawnp` searches the CALLER's PATH — ours a fixed list; no library has the bounded wait-and-reap |
| `evloop/` | SYS | `struct evloop` (poll, drift-free timers, signals), the signal self-pipe | uloop is libubox, a SHARED library (a static `omng` cannot use it) |
| `slog/` | SYS | the syslog client (`slog_open`, `slog`, `slog_logger`), `/dev/kmsg` fallback, lines dropped on a full queue counted and reported | musl's `syslog` waits when logd stalls (no `MSG_DONTWAIT`, `max_dgram_qlen` 10; our musl patch 960 bounds it at 1 s — omcid must not wait at all), reports no failure (so a kmsg fallback cannot be built on it), drops the tag from `LOG_PERROR` and cuts the ident at 31 bytes |

The conventions (the composites): an `int` / `long` result `< 0` is `-errno`; bounded waits take milliseconds; a descriptor a
helper opens is `O_CLOEXEC`. Callers of musl read `errno` right after the call, and every descriptor in product code is close-on-exec or carries
its reason.

A function here has a caller in a program of this tree: one no program calls is deleted, and a test that wants a
composite of the API defines it itself. A test hook in a product path is compiled only
into the tests: `proc_wait_pidfd_set` / `proc_wait_backoff_sleeps` / `proc_wait_backoff_sleeps_exited` exist under
`-DPROC_TEST_HOOKS` (proc.h; only the tests compile lib/proc/proc.c with it, libng.a never). The declared
sandbox seams: `slog_set_socket` / `slog_set_kmsg` (the sandboxes' log paths; no shipped program links them).
