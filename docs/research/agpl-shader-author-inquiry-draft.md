# Draft: question to the original author about AGPL-headed stock shaders (DRAFT, NOT SENT)

Status: draft only. Sending, any relicensing and any external release are separate decisions of the project owner. Not legal advice.

## Facts (from docs/license-provenance-msl-shaders-2026-12.md in libapplegfx-vulkan)
- The parent repo MattJackson/libapplegfx-vulkan states its whole tree is MIT (relicensed from AGPL-3.0 on 2026-07-19 by the sole copyright holder), while 30 shader files (5 MSL stock shaders, their 10 GLSL twins, and copies under upstream-pr/) still carry `SPDX-License-Identifier: AGPL-3.0-or-later` with "Copyright (c) 2026 Matthew Jackson".
- Those headers date from 2026-04-20; the relicense commit changed no .metal/.vert/.frag file.
- The Henge iOS reference-test app holds byte-identical copies of the five stock MSL shaders with the AGPL headers. Compiled SPIR-V built from the GLSL twins is probably linked into the Android test APK (not confirmed; check command in section 8.6 of that document).

## Draft (English, for a GitHub issue on the parent repo or a direct message)
Title: Licence header of the stock shaders (src/shaders/{msl,glsl}) vs. the repo-wide MIT relicence

Hello Matthew, thank you for libapplegfx-vulkan. I maintain a fork (muns5965/libapplegfx-vulkan) used with an Android port of Henge.

While checking licence provenance I noticed that the README says the whole tree was relicensed from AGPL-3.0 to MIT on 2026-07-19, and LICENSE is MIT, but 30 files (src/shaders/msl/{blit,clear,color_fill,composite_over,cursor}.metal, the matching src/shaders/glsl/*.vert/.frag, and the copies under upstream-pr/) still have the header "Copyright (c) 2026 Matthew Jackson / SPDX-License-Identifier: AGPL-3.0-or-later". The relicence commit (d7a0f9d) did not touch them.

Could you tell us which was intended?
1. The shader files are meant to be MIT like the rest of the tree and the headers are leftovers, or
2. they are intentionally AGPL-3.0-or-later.

We have not changed any header and will not until you answer. If (1), would you be willing to update the headers upstream (or confirm in the issue)? We would then follow upstream. Until then we avoid shipping the five stock shaders in new artifacts.

Thank you.

## Not decided
- Whether to send this, where (issue on the parent repo vs. direct contact), and under whose account.
