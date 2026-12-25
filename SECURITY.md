# Security

## Reporting a vulnerability

Please do not open a public issue for a security problem.

Report it privately through GitHub: on the repository page, **Security › Report a vulnerability**
(https://github.com/FXTD-Studios/RUDRA/security/advisories/new). Say which version of RUDRA you
used, on which system, and how to reproduce it; a file that triggers the problem helps most.

We aim to answer within 7 days and to ship a fix, or say why not, within 30.

## Supported versions

Fixes go into the newest release. Older releases are not patched: update to the newest one.

## What RUDRA downloads and runs

- **Model packages** (File › Model packages) come over HTTPS and every file is checked against a
  SHA-256 before it is put in place.
- **AI fill's "Set up automatically"** downloads one fixed release of `uv` (checked by SHA-256),
  a private Python, and Python packages at the fixed versions in `scripts/genfill_constraints.txt`.
- **ffmpeg** in the Windows, macOS and Linux packages is one pinned build each, checked by SHA-256 when the package is made.
- The Windows and macOS packages are not yet signed with a paid certificate. Download RUDRA only
  from the project's GitHub releases page and compare the SHA-256 listed there.

## Pillow 13.0.0 in optional model tools

[CVE-2026-137940](https://github.com/advisories/GHSA-rr9w-vmjp-9cg9) can crash
a Python process performing certain integer operations in ImageMath. The setup,
prompt and fill commands block both ImageMath and its native extension before
processing requests. Plugins needing ImageMath cannot run in those commands.
The installed library remains affected in other processes, including Python
programs that import RUDRA directly.

CI reports this finding as a warning only for Pillow 13.0.0 until January 7,
2027 UTC. A newer PyPI release or a listed fix triggers review sooner. Update
the constraints and dependency floor, remove the temporary audit policy and
guard, and retest the model commands when the upstream fix ships.
