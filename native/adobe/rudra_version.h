#pragma once
// RUDRA.aex's version, as After Effects reads it twice: from the PiPL (RUDRA_PiPL.r, AE_Effect_Version) and from
// GLOBAL_SETUP (out_data->my_version). The two must be equal or After Effects warns at every load. 1.5.1, release
// (25 Dec 2026). A new version whenever the parameters change, so a host does not keep the old ones in its plug-in cache.
#define RUDRA_AE_MAJOR 1
#define RUDRA_AE_MINOR 5
#define RUDRA_AE_BUG 1
#define RUDRA_AE_STAGE PF_Stage_RELEASE
#define RUDRA_AE_BUILD 1
// PF_VERSION(1, 5, 1, PF_Stage_RELEASE = 3, 1) worked out, for the PiPL (Rez cannot call the macro):
// (1 << 19) | (5 << 15) | (1 << 11) | (3 << 9) | 1 = 524288 + 163840 + 2048 + 1536 + 1
#define RUDRA_AE_PIPL_VERSION 691713
