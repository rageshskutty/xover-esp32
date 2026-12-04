# ADR 0030: mDNS name xover.local

Status: Accepted. The maintainer asked on 2026-12-04: "i recommend a easy name like xover.local for
the web page". The user page needs no address lookup then.

## Context
- The user page is at `http://192.168.4.1/` on the user AP. On the home network the address comes
  from the router's DHCP server, the console does not print it, and the user has to look it up in the
  router's client list.
- iPhone, iPad, macOS, Windows 10 and later, Linux with Avahi and recent Android versions resolve
  `<name>.local` names through multicast DNS (RFC 6762) without any app.

## Decision
1. The device runs an mDNS responder with the host name `xover` and advertises its page as the
   service `_http._tcp` on port 80 (instance name "XOVER crossover"). It answers on the station
   interface and on the soft-AP interface (user AP; the admin AP is the same interface).
2. The responder is the Espressif `espressif/mdns` component, version 1.15.1 (Apache-2.0), pinned
   with `==1.15.1` in `firmware/components/xoweb/idf_component.yml` (X4, docs/licenses.md).
3. It starts once, after the main web server first starts (`xoweb_start`). A start failure is logged
   (`mdns: <error>`), the responder is freed and the server keeps running: only the name is lost,
   the IP address still works.
4. Internal RAM is short (ADR 0029). The responder task and its buffers are placed in PSRAM
   (`CONFIG_MDNS_TASK_CREATE_FROM_SPIRAM`, `CONFIG_MDNS_MEMORY_ALLOC_SPIRAM`, which needs
   `CONFIG_FREERTOS_TASK_CREATE_ALLOW_EXT_MEM`) and pinned to core 0 (`CONFIG_MDNS_TASK_AFFINITY_CPU0`).
   The DSP task on core 1 is not touched (R1-R4).
5. Network traffic (X5): mDNS queries and answers on UDP port 5353 to the link-local multicast group
   224.0.0.251, on the local link only. No other outbound traffic is added. The device does not set
   a DHCP host name (the station connects before the web server starts).

## Consequences
- The page opens at `http://xover.local/` on both networks for clients that support mDNS; older
  Android versions and some guest networks that drop multicast still need the IP address.
- Two devices on one network would both claim `xover`; the second is renamed by the mDNS conflict
  rule (for example `xover-2.local`). A per-device name is not needed for v2 (one device per home).
- No public header changes; no protection, mute or DSP path changes (S2, S4, S5 unchanged).
