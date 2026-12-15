# Contributing

Thank you for helping. This firmware stands in for the operator's own ONT, and a change that looks right can still take someone's
internet down. That is why every contribution follows the rules below, whoever sends it.

## The rules

1. **No fix without evidence.** Every change names the data it rests on: a logger report, an OMCI recording, or an offset in a
   decoded firmware image. If the data isn't there yet, we ask for it and wait. We don't guess, and we don't patch on a hunch.
2. **No patching of bad designs.** If a design is wrong, the answer is a better design that replaces it, not a workaround on top.
   Fix the shared mechanism that every line runs through. Don't add a special case for one OLT or one user.
3. **To the OLT, the module is the operator's own ONT.** It answers what the operator's device answers, including what that device
   lacks or gets wrong. We use G.988 only where we have no evidence of what the device does. A shipped profile (the library of
   original devices) holds only facts backed by evidence. An owner who wants something different makes his own profile: copy a
   shipped one and change it. Never add a switch to a shipped profile.
4. **Every service the OLT provides (internet, TV, voice) goes to the router.** None of them ends on the module.
5. **No rate limit on the module's own paths by default.** If an owner wants a limit, he sets it himself.
6. **One way to do one thing.** Code that a change leaves unused is removed in the same change.
7. **Plain words in anything a user reads** (log lines, command output, web pages): say what happened and the values that matter.
8. **The maintainer decides releases.** An accepted change may wait for the next one.

## Sending a change or a report

- **A problem on your line:** take a report on the PON Logger page while the problem is happening, and add a short description of
  what you expected and what you saw. `omng agent issue` drafts the text.
- **Never send personal data:** no serial number, PLOAM password, LOID or MAC. The logger's default report already leaves them out.
- **A code change:** say which rule above it follows and what its evidence is, and how you tested it: the package build (from the
  OpenWrt tree, `make package/gpon/omci-utils-ng/compile V=s`) and what you ran on a module. A test that fails without the change
  and passes with it is welcome. Each new source file starts
  with the line `SPDX-License-Identifier: GPL-2.0-only`. Third-party code keeps its own licence and is listed in
  `LICENSES/README.md`.

This tree is GPL-2.0-only (`LICENSE`).
