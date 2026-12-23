// RUDRA.aex's PiPL (the After Effects SDK's Skeleton_PiPL.r, filled in). Built by adobe/CMakeLists.txt with the SDK's
// PiPLtool. The version and both out-flag words must equal what GLOBAL_SETUP writes (plugin.cpp), or the host warns.
#include "AEConfig.h"
#include "AE_EffectVers.h"
#include "rudra_version.h"
#ifndef AE_OS_WIN
	#include <AE_General.r>
#endif

resource 'PiPL' (16000) {
	{
		Kind { AEEffect },
		Name { "RUDRA SDR to HDR" },
		Category { "FXTD Studios" },
#ifdef AE_OS_WIN
	#ifdef AE_PROC_INTELx64
		CodeWin64X86 { "EffectMain" },
	#elif defined(AE_PROC_ARM64)
		CodeWinARM64 { "EffectMain" },
	#endif
#elif defined(AE_OS_MAC)
		CodeMacIntel64 { "EffectMain" },
		CodeMacARM64 { "EffectMain" },
#endif
		AE_PiPL_Version { 2, 0 },
		AE_Effect_Spec_Version { PF_PLUG_IN_VERSION, PF_PLUG_IN_SUBVERS },
		AE_Effect_Version { RUDRA_AE_PIPL_VERSION },
		AE_Effect_Info_Flags { 0 },
		/* PF_OutFlag_DEEP_COLOR_AWARE */
		AE_Effect_Global_OutFlags { 0x02000000 },
		/* PF_OutFlag2_FLOAT_COLOR_AWARE | PF_OutFlag2_SUPPORTS_SMART_RENDER | PF_OutFlag2_I_MIX_GUID_DEPENDENCIES |
		   PF_OutFlag2_SUPPORTS_THREADED_RENDERING */
		AE_Effect_Global_OutFlags_2 { 0x08201400 },
		AE_Effect_Match_Name { "FXTD RUDRA SDR to HDR" },
		AE_Reserved_Info { 0 },
		AE_Effect_Support_URL { "https://www.fxtdstudios.com" }
	}
};
