#pragma once
// RUDRA.aex's version, as After Effects reads it twice: from the PiPL (RUDRA_PiPL.r, AE_Effect_Version) and from
// GLOBAL_SETUP (out_data->my_version). The two must be equal or After Effects warns at every load. 1.5.0, release;
// build 2 (23 Dec 2026) has AI fill: another version, so a host does not keep build 1's parameters in its plug-in cache.
#define RUDRA_AE_MAJOR 1
#define RUDRA_AE_MINOR 5
#define RUDRA_AE_BUG 0
#define RUDRA_AE_STAGE PF_Stage_RELEASE
#define RUDRA_AE_BUILD 2
// PF_VERSION(1, 5, 0, PF_Stage_RELEASE = 3, 2) worked out, for the PiPL (Rez cannot call the macro):
// (1 << 19) | (5 << 15) | (0 << 11) | (3 << 9) | 2 = 524288 + 163840 + 0 + 1536 + 2
#define RUDRA_AE_PIPL_VERSION 689666
