# Contributing to Peter-Pon

Thank you for helping. This firmware stands in for the operator's own ONT, and a change that looks right can still take someone's
internet down. That is why every contribution follows the rules below, whoever sends it.

## The rules

1. **No fix without evidence.** Every change names the data it rests on: a logger report, an OMCI recording, a test that fails
   before the change, or an offset in a decoded firmware image. If the data isn't there yet, we ask for it and wait. We don't
   guess, and we don't patch on a hunch.
2. **No patching of bad designs.** If a design is wrong, the answer is a better design that replaces it, not a workaround on top.
   Fix the shared mechanism that every line runs through. Don't add a special case for one OLT or one user, or an option that
   only hides a fault.
3. **To the OLT, the module is the operator's own ONT.** It answers what the operator's device answers, including what that device
   lacks or gets wrong. We use G.988 only where we have no evidence of what the device does. A shipped profile (the library of
   original devices) holds only facts backed by evidence. An owner who wants something different makes his own profile: copy a
   shipped one and change it. Never add a switch to a shipped profile.
4. **Every service the OLT provides (internet, TV, voice) goes to the router.** None of them ends on the module.
5. **No rate limit on the module's own paths by default.** If an owner wants a limit, he sets it himself.
6. **One way to do one thing.** Code that a change leaves unused is removed in the same change.
7. **The GPON drivers behave as the vendor's last driver release does**, except where a difference has a stated reason. A change
   to driver behaviour needs that reason.
8. **Plain words in anything a user reads** (log lines, command output, web pages): say what happened and the values that matter.
9. **The maintainer decides releases.** An accepted change may wait for the next one.

## Reporting a problem

- One issue per problem. Say which module, which firmware revision (the About page shows it), what you expected and what
  happened.
- Take a report while the problem is happening: in LuCI, GPON › PON Logger › Download report. It says more than a description.
  `omng agent issue` drafts the text.
- **Never send personal data:** no serial number, PLOAM password, LOID, MAC or IP address. The logger's default report already
  leaves them out; look at what a file holds before you attach it.
- **A security problem** is reported privately: this repository's Security tab, Report a vulnerability. Not a public issue.
- A model that works on your line is worth telling us too: GPON › ONT Profile, "Help improve this model".

## Proposing a change

- One change per pull request, as small as the cause allows.
- Say which rule above it follows and what its evidence is.
- Say what you checked and what you did not: the package build (from the OpenWrt tree,
  `make package/gpon/omci-utils-ng/compile V=s`), what you ran on a module. "Not run on a module" is a fine thing to write.
  Leaving it out is not.
- A test that fails without the change and passes with it is welcome. Most of our own tests are not published yet, so we add
  the case to ours.
- Each new source file starts with its licence line (`SPDX-License-Identifier: …`). Third-party code keeps its own licence and
  is listed in `LICENSES/README.md`.

## How a pull request lands

This repository is generated from our working tree. So:

- When your change is exactly what we would write, we merge it as it is.
- When we do it differently, we commit our version, name you in it, and close the pull request with the reason.

Either way you are credited for the work.

## What we cannot take

- Vendor firmware files, or code copied from vendor software.
- Logs or captures with personal data left in.

## Licence

A contribution is under the licence of the file it changes (see `LICENSES/`).
