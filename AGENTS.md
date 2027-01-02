# Pi Engine — Agent Operating Rules

## `/goal` Completion Discipline
- NEVER emit `<!-- GOAL_COMPLETE -->` or stop a `/goal` early while any requested feature still has achievable implementation, build, or verification work remaining.
- Do NOT substitute a short partial edit + "known gaps" summary for actually doing the hard work. If a required feature can be written in code or cross-compiled with locally installed SDKs/NDKs, attempt and complete it first.
- For graphics backend parity requests, verify feature parity across every named backend (e.g., shadow maps, PBR, IBL, mipmaps, multi-light, fog, ACES).
- Only report a blocker when you have actually attempted the command/build and hit a concrete, unresolvable external constraint — and include the exact command and error output.

## Project Constraints
- Physics is **100% NVIDIA PhysX 5.13.0**; never reintroduce JoltPhysics.
- Never overwrite `Projects/IslakPist/islak_pist.piscene`.
- Never commit or push `Projects/`, `PiWorksLauncher/`, `Website/`, personal emails, or local paths to the public GitHub repo.
- Never bundle `nvngx_dlss.dll` or Android NDK inside GitHub Releases; keep required license files intact.
