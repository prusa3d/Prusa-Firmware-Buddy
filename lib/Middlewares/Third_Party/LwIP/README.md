# LwIP_212

lwIP 2.1.2 (`STABLE-2_1_2_RELEASE`), with `src/apps` removed. The mDNS and SNTP apps Buddy
uses are vendored separately in `lib/WUI/mdns` and `lib/WUI/sntp`.

## Local changes

This directory is a git-subrepo of `prusa3d/LwIP_212`, but changes are made here, in Buddy's tree;
this file is the record of how it differs from 2.1.2.

- `CMakeLists.txt` and `system/`: Buddy's build and port (`arch/cc.h`: the assert ends in a BSOD,
  `LWIP_ERROR` logs and runs its handler).
- `src/include/lwip/apps/`: only the headers Buddy uses; `src/include/posix/`: compatibility headers.
- `src/core/altcp_tcp.c`: no-op debug macros.
- `src/core/ipv4/etharp.c`: ignore ARP replies that look like the ESP answering for our own
  address, so DHCP's address conflict check does not reject every offer.
- `src/core/timeouts.c`: `sys_timeouts_init()` uses `sys_timeout_abs()`, because the core-lock
  check fails before the tcpip thread runs.
- `src/include/lwip/opt.h`, `src/include/lwip/priv/memp_std.h`: Buddy's include paths for
  `lwipopts.h` / `lwippools.h`; smaller DNS table defaults.

## Backported upstream fixes

Applied on top of 2.1.2. Drop them when upgrading to a release that contains them.

| Upstream commit | Fix | First upstream release | Test |
|---|---|---|---|
| `adbc5b5f` | tcp: tighten up checks for received SYN (bug #56397) | 2.2.0 | yes |
| `574bd6e5` | tcp_in: fix ooseq update error | 2.2.1 | — |
| `3b94c1ab` | tcp: fix receiving out-of-window segment with TCP_QUEUE_OOSEQ (bug #68925) | master | yes |
| `777e6d40` | tcp: fix Denial-of-Service via FIN-copy after window trimming (bug #68416) | master | yes |
| `6a3a9442` | tcp_in: missing seqno checks in SYN_RCVD state | master | yes |
| `3d896ba0` | tcp_in: bounds check for next option byte | master | — |
| `e80d4ff2` | tcp: fix double free in tcp_split_unsent_seg() | 2.2.0 | — |
| `73b45e26` | dhcp: OOB read if a DHCP option spans more than 2 pbufs (ported; context differs) | master | yes |
| `56b29f8b` | ip4_frag: NULL-pointer access on memory errors (ipv4 part only) | master | — |

Tests: `tests/unit/lib/Middlewares/lwip`.
