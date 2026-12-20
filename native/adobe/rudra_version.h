#pragma once
// RUDRA.aex's version, as After Effects reads it twice: from the PiPL (RUDRA_PiPL.r, AE_Effect_Version) and from
// GLOBAL_SETUP (out_data->my_version). The two must be equal or After Effects warns at every load. 1.5.0, release.
#define RUDRA_AE_MAJOR 1
#define RUDRA_AE_MINOR 5
#define RUDRA_AE_BUG 0
#define RUDRA_AE_STAGE PF_Stage_RELEASE
#define RUDRA_AE_BUILD 1
// PF_VERSION(1, 5, 0, PF_Stage_RELEASE = 3, 1) worked out, for the PiPL (Rez cannot call the macro):
// (1 << 19) | (5 << 15) | (0 << 11) | (3 << 9) | 1 = 524288 + 163840 + 0 + 1536 + 1
#define RUDRA_AE_PIPL_VERSION 689665
