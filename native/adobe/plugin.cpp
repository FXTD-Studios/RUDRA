// RUDRA for After Effects and Premiere Pro (1.5, 20 Dec 2026): "RUDRA SDR to HDR" as an After Effects API effect,
// which Premiere Pro runs too. The picture is the OFX plug-in's (rudra_ofx::render through adobe_pixels.hpp): the
// analytic reconstruction and RUDRA's master chain on the CPU, or the learned ACES 2.0 route through RUDRA's engine.
//
//   After Effects   SmartFX (needed for 32 bits per channel): SMART_PRE_RENDER asks for the whole layer (the anchor
//                   and grain settling look at neighbours), SMART_RENDER reads ARGB 8/16/32f
//   Premiere Pro    RENDER, with BGRA 32-bit float asked for at GLOBAL_SETUP (PF_PixelFormatSuite), 8-bit BGRA else
//
// Only the After Effects SDK's headers are used (no Util sources); its licence is Adobe's, so the SDK is not in this
// repository (adobe/CMakeLists.txt).
#include "AEConfig.h"
#include "entry.h"
#include "AE_Effect.h"
#include "AE_EffectCB.h"
#include "AE_EffectCBSuites.h"
#include "AE_EffectSuites.h"
#include "AE_Macros.h"
#include "Param_Utils.h"
#include "PrSDKAESupport.h"

#include <cstdio>
#include <cstring>
#include <exception>
#include <string>

#include "adobe_pixels.hpp"
#include "rudra_version.h"

namespace {

enum ParamIndex {
    kInput = 0,
    kSource, kExposure, kStrength, kRecovery, kClipFill, kAnchor, kOutput, kRoute, kLimit, kHighlightsFrom,
    kShadowsBelow, kSoftness,
    kParamCount
};
// Disk ids: stored in projects, so never reused or renumbered.
enum DiskId {
    kIdSource = 1, kIdExposure, kIdStrength, kIdRecovery, kIdClipFill, kIdAnchor, kIdOutput, kIdRoute, kIdLimit,
    kIdHighlightsFrom, kIdShadowsBelow, kIdSoftness
};

constexpr A_long kOutFlags = PF_OutFlag_DEEP_COLOR_AWARE;   // = the PiPL's AE_Effect_Global_OutFlags
constexpr A_long kOutFlags2 = PF_OutFlag2_FLOAT_COLOR_AWARE | PF_OutFlag2_SUPPORTS_SMART_RENDER |
                              PF_OutFlag2_SUPPORTS_THREADED_RENDERING;   // = AE_Effect_Global_OutFlags_2

bool is_premiere(const PF_InData* in_data) { return in_data->appl_id == 'PrMr'; }
std::string host(const PF_InData* in_data) { return is_premiere(in_data) ? "Premiere Pro" : "After Effects"; }

// AcquireSuite hands back a const void*; the suites themselves are tables of function pointers.
template <class Suite>
Suite* acquire_suite(const PF_InData* in_data, const char* name, int32 version) {
    const void* raw = nullptr;
    if (in_data->pica_basicP->AcquireSuite(name, version, &raw) != kSPNoError) return nullptr;
    return static_cast<Suite*>(const_cast<void*>(raw));
}

int count_choices(const std::string& menu) {
    int n = 1;
    for (char c : menu) n += c == '|';
    return n;
}

PF_Err report(PF_OutData* out_data, const std::string& message) {
    std::snprintf(out_data->return_msg, sizeof(out_data->return_msg), "%s", message.c_str());
    out_data->out_flags |= PF_OutFlag_DISPLAY_ERROR_MESSAGE;
    return PF_Err_NONE;
}

PF_Err about(PF_InData* in_data, PF_OutData* out_data) {
    PF_SPRINTF(out_data->return_msg,
               "RUDRA SDR to HDR %s\rFXTD Studios, https://www.fxtdstudios.com\r"
               "SDR Rec.709 in; linear Rec.2020, linear ACEScg or PQ Rec.2020 out.",
               RUDRA_VERSION_LABEL);
    return PF_Err_NONE;
}

PF_Err global_setup(PF_InData* in_data, PF_OutData* out_data) {
    out_data->my_version = PF_VERSION(RUDRA_AE_MAJOR, RUDRA_AE_MINOR, RUDRA_AE_BUG, RUDRA_AE_STAGE, RUDRA_AE_BUILD);
    out_data->out_flags = kOutFlags;
    out_data->out_flags2 = kOutFlags2;
    if (is_premiere(in_data)) {
        // Premiere hands BGRA; ask for 32-bit float first so HDR survives, 8-bit as the fallback.
        PF_PixelFormatSuite1* pf =
            acquire_suite<PF_PixelFormatSuite1>(in_data, kPFPixelFormatSuite, kPFPixelFormatSuiteVersion1);
        if (pf) {
            pf->ClearSupportedPixelFormats(in_data->effect_ref);
            pf->AddSupportedPixelFormat(in_data->effect_ref, PrPixelFormat_BGRA_4444_32f);
            pf->AddSupportedPixelFormat(in_data->effect_ref, PrPixelFormat_BGRA_4444_8u);
            in_data->pica_basicP->ReleaseSuite(kPFPixelFormatSuite, kPFPixelFormatSuiteVersion1);
        }
    }
    return PF_Err_NONE;
}

PF_Err params_setup(PF_InData* in_data, PF_OutData* out_data) {
    PF_Err err = PF_Err_NONE;
    PF_ParamDef def;
    const std::string sources = rudra_adobe::source_menu();
    AEFX_CLR_STRUCT(def);
    PF_ADD_POPUP("Source curve", count_choices(sources), rudra_ofx::default_source() + 1, sources.c_str(), kIdSource);
    AEFX_CLR_STRUCT(def);
    PF_ADD_FLOAT_SLIDERX("Exposure", -3, 3, -3, 3, 0, PF_Precision_HUNDREDTHS, 0, 0, kIdExposure);
    AEFX_CLR_STRUCT(def);
    PF_ADD_FLOAT_SLIDERX("Strength", 0, 1, 0, 1, 1, PF_Precision_HUNDREDTHS, 0, 0, kIdStrength);
    const std::string recovery = rudra_adobe::recovery_menu();
    AEFX_CLR_STRUCT(def);
    PF_ADD_POPUP("Recovery", count_choices(recovery), 1, recovery.c_str(), kIdRecovery);
    AEFX_CLR_STRUCT(def);
    PF_ADD_CHECKBOXX("Fill clipped highlights", TRUE, 0, kIdClipFill);
    AEFX_CLR_STRUCT(def);
    PF_ADD_CHECKBOXX("Anchor", TRUE, 0, kIdAnchor);
    const std::string output = rudra_adobe::output_menu();
    AEFX_CLR_STRUCT(def);
    PF_ADD_POPUP("Output", count_choices(output), 1, output.c_str(), kIdOutput);
    const std::string route = rudra_adobe::route_menu();
    AEFX_CLR_STRUCT(def);
    PF_ADD_POPUP("Route", count_choices(route), 1, route.c_str(), kIdRoute);
    const std::string limit = rudra_adobe::limit_menu();
    AEFX_CLR_STRUCT(def);
    PF_ADD_POPUP("Luminance limit", count_choices(limit), 1, limit.c_str(), kIdLimit);
    AEFX_CLR_STRUCT(def);
    PF_ADD_FLOAT_SLIDERX("Highlights from", 0, 1, 0, 1, 0.75, PF_Precision_HUNDREDTHS, 0, 0, kIdHighlightsFrom);
    AEFX_CLR_STRUCT(def);
    PF_ADD_FLOAT_SLIDERX("Shadows below", 0, 1, 0, 1, 0.15, PF_Precision_HUNDREDTHS, 0, 0, kIdShadowsBelow);
    AEFX_CLR_STRUCT(def);
    PF_ADD_FLOAT_SLIDERX("Limit softness", 0, 0.5, 0, 0.5, 0.10, PF_Precision_HUNDREDTHS, 0, 0, kIdSoftness);
    out_data->num_params = kParamCount;
    return err;
}

// The parameters from RENDER's params[] (Premiere) or checked out at the current time (SmartFX).
rudra_adobe::Params read_params(PF_ParamDef* const* params) {
    rudra_adobe::Params p;
    p.source = params[kSource]->u.pd.value;
    p.exposure_ev = params[kExposure]->u.fs_d.value;
    p.strength = params[kStrength]->u.fs_d.value;
    p.recovery = params[kRecovery]->u.pd.value;
    p.clip_fill = params[kClipFill]->u.bd.value != 0;
    p.anchor = params[kAnchor]->u.bd.value != 0;
    p.output = params[kOutput]->u.pd.value;
    p.route = params[kRoute]->u.pd.value;
    p.limit = params[kLimit]->u.pd.value;
    p.highlights_from = params[kHighlightsFrom]->u.fs_d.value;
    p.shadows_below = params[kShadowsBelow]->u.fs_d.value;
    p.softness = params[kSoftness]->u.fs_d.value;
    return p;
}

PF_Err checked_out_params(PF_InData* in_data, rudra_adobe::Params& out) {
    PF_ParamDef defs[kParamCount];
    PF_ParamDef* ptrs[kParamCount] = {};
    PF_Err err = PF_Err_NONE;
    int got = 1;
    for (int i = 1; i < kParamCount && !err; ++i, ++got) {
        AEFX_CLR_STRUCT(defs[i]);
        err = PF_CHECKOUT_PARAM(in_data, i, in_data->current_time, in_data->time_step, in_data->time_scale, &defs[i]);
        ptrs[i] = &defs[i];
    }
    if (!err) out = read_params(ptrs);
    for (int i = 1; i < got; ++i) PF_CHECKIN_PARAM(in_data, &defs[i]);
    return err;
}

rudra_adobe::Image image(PF_EffectWorld* w, rudra_adobe::Layout layout) {
    return {layout, w->data, w->rowbytes, w->width, w->height};
}

PF_Err run(PF_InData* in_data, PF_OutData* out_data, const rudra_adobe::Params& p, const rudra_adobe::Image& in,
           const rudra_adobe::Image& out) {
    try {
        const rudra_ofx::Outcome o = rudra_adobe::render(p, host(in_data), in, out);
        if (!o.error.empty()) return report(out_data, o.error);
    } catch (const std::exception& e) {
        return report(out_data, std::string("RUDRA: ") + e.what());
    }
    return PF_Err_NONE;
}

// SmartFX: the whole layer, whatever part of the output is asked for, so the anchor sees the frame it always sees.
PF_Err smart_pre_render(PF_InData* in_data, PF_OutData* out_data, PF_PreRenderExtra* extra) {
    PF_RenderRequest req = extra->input->output_request;
    req.preserve_rgb_of_zero_alpha = TRUE;
    req.channel_mask = PF_ChannelMask_ARGB;
    PF_CheckoutResult in_result;
    PF_Err err = extra->cb->checkout_layer(in_data->effect_ref, kInput, kInput, &req, in_data->current_time,
                                           in_data->time_step, in_data->time_scale, &in_result);
    if (!err && std::memcmp(&in_result.result_rect, &in_result.max_result_rect, sizeof(PF_LRect)) != 0) {
        req.rect = in_result.max_result_rect;
        err = extra->cb->checkout_layer(in_data->effect_ref, kInput, kInput, &req, in_data->current_time,
                                        in_data->time_step, in_data->time_scale, &in_result);
    }
    if (!err) {
        extra->output->result_rect = in_result.result_rect;
        extra->output->max_result_rect = in_result.max_result_rect;
        extra->output->solid = FALSE;
    }
    return err;
}

PF_Err smart_render(PF_InData* in_data, PF_OutData* out_data, PF_SmartRenderExtra* extra) {
    PF_EffectWorld *src = nullptr, *dst = nullptr;
    PF_Err err = extra->cb->checkout_layer_pixels(in_data->effect_ref, kInput, &src);
    if (!err) err = extra->cb->checkout_output(in_data->effect_ref, &dst);
    if (err || !src || !dst) return err;
    rudra_adobe::Params p;
    if ((err = checked_out_params(in_data, p))) {
        extra->cb->checkin_layer_pixels(in_data->effect_ref, kInput);
        return err;
    }
    PF_WorldSuite2* ws = acquire_suite<PF_WorldSuite2>(in_data, kPFWorldSuite, kPFWorldSuiteVersion2);
    PF_PixelFormat format = PF_PixelFormat_INVALID;
    if (ws) {
        ws->PF_GetPixelFormat(dst, &format);
        in_data->pica_basicP->ReleaseSuite(kPFWorldSuite, kPFWorldSuiteVersion2);
    }
    rudra_adobe::Layout layout;
    switch (format) {
        case PF_PixelFormat_ARGB32: layout = rudra_adobe::Layout::argb8; break;
        case PF_PixelFormat_ARGB64: layout = rudra_adobe::Layout::argb16; break;
        case PF_PixelFormat_ARGB128: layout = rudra_adobe::Layout::argb32f; break;
        default:
            extra->cb->checkin_layer_pixels(in_data->effect_ref, kInput);
            return report(out_data, "RUDRA: unsupported pixel format");
    }
    err = run(in_data, out_data, p, image(src, layout), image(dst, layout));
    extra->cb->checkin_layer_pixels(in_data->effect_ref, kInput);
    return err;
}

// Premiere Pro (and any host without SmartFX): the classic render, BGRA as asked for at GLOBAL_SETUP.
PF_Err render(PF_InData* in_data, PF_OutData* out_data, PF_ParamDef* params[], PF_LayerDef* output) {
    PF_EffectWorld* src = &params[kInput]->u.ld;
    rudra_adobe::Layout layout = rudra_adobe::Layout::argb8;
    if (is_premiere(in_data)) {
        PF_PixelFormatSuite1* pf =
            acquire_suite<PF_PixelFormatSuite1>(in_data, kPFPixelFormatSuite, kPFPixelFormatSuiteVersion1);
        PrPixelFormat format = PrPixelFormat_BGRA_4444_8u;
        if (pf) {
            pf->GetPixelFormat(output, &format);
            in_data->pica_basicP->ReleaseSuite(kPFPixelFormatSuite, kPFPixelFormatSuiteVersion1);
        }
        if (format == PrPixelFormat_BGRA_4444_32f) layout = rudra_adobe::Layout::bgra32f;
        else if (format == PrPixelFormat_BGRA_4444_8u) layout = rudra_adobe::Layout::bgra8;
        else return report(out_data, "RUDRA: Premiere handed a pixel format RUDRA did not ask for");
    } else if (PF_WORLD_IS_DEEP(output)) {
        layout = rudra_adobe::Layout::argb16;
    }
    return run(in_data, out_data, read_params(params), image(src, layout), image(output, layout));
}

}  // namespace

extern "C" DllExport PF_Err PluginDataEntryFunction2(PF_PluginDataPtr inPtr, PF_PluginDataCB2 inPluginDataCallBackPtr,
                                                     SPBasicSuite* inSPBasicSuitePtr, const char* inHostName,
                                                     const char* inHostVersion) {
    PF_Err result = PF_Err_INVALID_CALLBACK;   // the SDK macro assigns to a local named result
    result = PF_REGISTER_EFFECT_EXT2(inPtr, inPluginDataCallBackPtr, "RUDRA SDR to HDR", "FXTD RUDRA SDR to HDR",
                                     "FXTD Studios", AE_RESERVED_INFO, "EffectMain", "https://www.fxtdstudios.com");
    return result;
}

extern "C" DllExport PF_Err EffectMain(PF_Cmd cmd, PF_InData* in_data, PF_OutData* out_data, PF_ParamDef* params[],
                                       PF_LayerDef* output, void* extra) {
    try {
        switch (cmd) {
            case PF_Cmd_ABOUT: return about(in_data, out_data);
            case PF_Cmd_GLOBAL_SETUP: return global_setup(in_data, out_data);
            case PF_Cmd_PARAMS_SETUP: return params_setup(in_data, out_data);
            case PF_Cmd_SMART_PRE_RENDER:
                return smart_pre_render(in_data, out_data, static_cast<PF_PreRenderExtra*>(extra));
            case PF_Cmd_SMART_RENDER: return smart_render(in_data, out_data, static_cast<PF_SmartRenderExtra*>(extra));
            case PF_Cmd_RENDER: return render(in_data, out_data, params, output);
            default: return PF_Err_NONE;
        }
    } catch (...) {
        return PF_Err_INTERNAL_STRUCT_DAMAGED;
    }
}
