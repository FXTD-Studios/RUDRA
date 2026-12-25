// RUDRA for After Effects and Premiere Pro (1.5, 20 Dec 2026): "RUDRA SDR to HDR" as an After Effects API effect,
// which Premiere Pro runs too. The picture is the OFX plug-in's (rudra_ofx::render through adobe_pixels.hpp): the
// analytic reconstruction and RUDRA's master chain on the CPU, or the learned ACES 2.0 route through RUDRA's engine.
//
//   After Effects   SmartFX (needed for 32 bits per channel): SMART_PRE_RENDER asks for the whole layer (the anchor
//                   and grain settling look at neighbours), SMART_RENDER reads ARGB 8/16/32f
//   Premiere Pro    RENDER, with BGRA 32-bit float asked for at GLOBAL_SETUP (PF_PixelFormatSuite), 8-bit BGRA else
//
// AI fill (23 Dec 2026): the OFX plug-in's, through adobe_fill.hpp. Its buttons are supervised parameters
// (PF_Cmd_USER_CHANGED_PARAM); the prompt, the shot id and the frames Generate took are one hidden arbitrary-data
// parameter, so they are saved, copied and undone with the effect; the frames are collected in the renders. What a frame
// shows depends on the fill's files besides the parameters: After Effects is told so at SMART_PRE_RENDER (GuidMixInPtr),
// and each press that may change the picture changes the hidden parameter, which makes either host render again.
//
// Only the After Effects SDK's headers are used (no Util sources); its licence is Adobe's, so the SDK is not in this
// repository (adobe/CMakeLists.txt).
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifdef __APPLE__
#include <MacTypes.h>   // Fixed and Handle, which the SDK takes from its projects' prefix header
#endif
#include "AEConfig.h"
#include "entry.h"
#include "AE_Effect.h"
#include "AE_EffectCB.h"
#include "AE_EffectCBSuites.h"
#include "AE_EffectSuites.h"
#include "AE_GeneralPlug.h"
#include "AE_Macros.h"
#include "Param_Utils.h"
#include "PrSDKAESupport.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <string>
#include <utility>
#include <vector>

#include "adobe_fill.hpp"
#include "adobe_pixels.hpp"
#include "adobe_ui_win.hpp"
#include "rudra_version.h"

namespace {

static_assert(PF_VERSION(RUDRA_AE_MAJOR, RUDRA_AE_MINOR, RUDRA_AE_BUG, RUDRA_AE_STAGE, RUDRA_AE_BUILD) == RUDRA_AE_PIPL_VERSION,
              "the PiPL's version is GLOBAL_SETUP's");

enum ParamIndex {
    kInput = 0,
    kSource, kExposure, kStrength, kRecovery, kClipFill, kAnchor, kOutput, kRoute, kLimit, kHighlightsFrom,
    kShadowsBelow, kSoftness,
    // AI fill (23 Dec 2026). New parameters go last: Premiere finds a saved project's by their place.
    kAiGroup, kAiFill, kAiPrompt, kAiSuggest, kAiStrength, kAiFrom, kAiTo, kAiSteps, kAiSeed, kAiGenerate, kAiCancel,
    kAiRefresh, kAiClear, kAiAlpha, kAiState, kAiGroupEnd,
    kParamCount
};
// Disk ids: stored in projects, so never reused or renumbered.
enum DiskId {
    kIdSource = 1, kIdExposure, kIdStrength, kIdRecovery, kIdClipFill, kIdAnchor, kIdOutput, kIdRoute, kIdLimit,
    kIdHighlightsFrom, kIdShadowsBelow, kIdSoftness,
    kIdAiGroup, kIdAiFill, kIdAiPrompt, kIdAiSuggest, kIdAiStrength, kIdAiFrom, kIdAiTo, kIdAiSteps, kIdAiSeed, kIdAiGenerate,
    kIdAiCancel, kIdAiRefresh, kIdAiClear, kIdAiAlpha, kIdAiState, kIdAiGroupEnd
};

constexpr A_long kOutFlags = PF_OutFlag_DEEP_COLOR_AWARE;   // = the PiPL's AE_Effect_Global_OutFlags
constexpr A_long kOutFlags2 = PF_OutFlag2_FLOAT_COLOR_AWARE | PF_OutFlag2_SUPPORTS_SMART_RENDER |
                              PF_OutFlag2_I_MIX_GUID_DEPENDENCIES |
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

// Parameters with a value to check out (a group's ends and a button have none).
bool has_value(int i) {
    switch (i) {
        case kAiGroup: case kAiGroupEnd: case kAiPrompt: case kAiSuggest: case kAiGenerate: case kAiCancel: case kAiRefresh:
        case kAiClear: return false;
        default: return true;
    }
}

// ---- the hidden parameter (rudra_adobe::FillState), as a handle of the host's ----

PF_ArbitraryH new_state(PF_InData* in_data, const std::vector<unsigned char>& bytes) {
    PF_Handle h = PF_NEW_HANDLE(rudra_adobe::kStateBytes);
    if (!h) return nullptr;
    void* p = PF_LOCK_HANDLE(h);
    if (p) std::memcpy(p, bytes.data(), rudra_adobe::kStateBytes);
    PF_UNLOCK_HANDLE(h);
    if (!p) {
        PF_DISPOSE_HANDLE(h);
        return nullptr;
    }
    return reinterpret_cast<PF_ArbitraryH>(h);
}

std::vector<unsigned char> state_bytes(PF_InData* in_data, PF_ArbitraryH arb) {
    std::vector<unsigned char> b;
    PF_Handle h = reinterpret_cast<PF_Handle>(arb);
    if (h && PF_GET_HANDLE_SIZE(h) >= rudra_adobe::kStateBytes) {
        if (const void* p = PF_LOCK_HANDLE(h)) {
            b.resize(rudra_adobe::kStateBytes);
            std::memcpy(b.data(), p, b.size());
        }
        PF_UNLOCK_HANDLE(h);
    }
    return b.empty() ? rudra_adobe::pack({}) : b;
}

rudra_adobe::FillState state_of(PF_InData* in_data, const PF_ParamDef* def) {
    const std::vector<unsigned char> b = state_bytes(in_data, def->u.arb_d.value);
    return rudra_adobe::unpack(b.data(), b.size());
}

PF_Err arbitrary(PF_InData* in_data, PF_ArbParamsExtra* extra) {
    const auto give = [&](PF_ArbitraryH* to, const std::vector<unsigned char>& bytes) -> PF_Err {
        *to = new_state(in_data, bytes);
        return *to ? PF_Err_NONE : PF_Err_OUT_OF_MEMORY;
    };
    auto& u = extra->u;
    switch (extra->which_function) {
        case PF_Arbitrary_NEW_FUNC: return give(u.new_func_params.arbPH, rudra_adobe::pack({}));
        case PF_Arbitrary_DISPOSE_FUNC:
            if (u.dispose_func_params.arbH) PF_DISPOSE_HANDLE(u.dispose_func_params.arbH);
            return PF_Err_NONE;
        case PF_Arbitrary_COPY_FUNC: return give(u.copy_func_params.dst_arbPH, state_bytes(in_data, u.copy_func_params.src_arbH));
        case PF_Arbitrary_FLAT_SIZE_FUNC:
            *u.flat_size_func_params.flat_data_sizePLu = A_u_long(rudra_adobe::kStateBytes);
            return PF_Err_NONE;
        case PF_Arbitrary_FLATTEN_FUNC: {
            if (u.flatten_func_params.buf_sizeLu < rudra_adobe::kStateBytes) return PF_Err_INTERNAL_STRUCT_DAMAGED;
            const std::vector<unsigned char> b = state_bytes(in_data, u.flatten_func_params.arbH);
            std::memcpy(u.flatten_func_params.flat_dataPV, b.data(), b.size());
            return PF_Err_NONE;
        }
        case PF_Arbitrary_UNFLATTEN_FUNC:
            return give(u.unflatten_func_params.arbPH,
                        rudra_adobe::pack(rudra_adobe::unpack(u.unflatten_func_params.flat_dataPV, u.unflatten_func_params.buf_sizeLu)));
        case PF_Arbitrary_INTERP_FUNC:   // it cannot be keyframed; a host that asks all the same gets the earlier one
            return give(u.interp_func_params.interpPH, state_bytes(in_data, u.interp_func_params.left_arbH));
        case PF_Arbitrary_COMPARE_FUNC:
            *u.compare_func_params.compareP = state_bytes(in_data, u.compare_func_params.a_arbH) == state_bytes(in_data, u.compare_func_params.b_arbH)
                                                  ? PF_ArbCompare_EQUAL
                                                  : PF_ArbCompare_NOT_EQUAL;
            return PF_Err_NONE;
        case PF_Arbitrary_PRINT_SIZE_FUNC: *u.print_size_func_params.print_sizePLu = 1; return PF_Err_NONE;
        case PF_Arbitrary_PRINT_FUNC:
            if (u.print_func_params.print_sizeLu && u.print_func_params.print_bufferPC) u.print_func_params.print_bufferPC[0] = 0;
            return PF_Err_NONE;
        case PF_Arbitrary_SCAN_FUNC: return give(u.scan_func_params.arbPH, rudra_adobe::pack({}));
        default: return PF_Err_NONE;
    }
}

// ---- which frame, and the clip ----

// One frame's length in in_data's time. The layer's own step is the same for every frame in After Effects, where
// time_step may change with the source (time remapping).
A_long frame_step(const PF_InData* in_data) {
    const A_long local = is_premiere(in_data) ? 0 : in_data->local_time_step;
    return std::abs(local ? local : in_data->time_step);
}
int current_frame(const PF_InData* in_data) { return rudra_adobe::frame_at(in_data->current_time, frame_step(in_data)); }

// Rendered at full resolution? Premiere hands an interlaced sequence's fields as pictures of half the height: not that.
bool full_size(const PF_InData* in_data, const PF_EffectWorld* world) {
    const auto whole = [](const PF_RationalScale& r) { return r.den == 0 || std::uint64_t(r.num) == std::uint64_t(r.den); };
    if (!whole(in_data->downsample_x) || !whole(in_data->downsample_y)) return false;
    return !(is_premiere(in_data) && in_data->field != PF_Field_FRAME && in_data->height > 2 && world->height <= in_data->height / 2 + 1);
}

double seconds(const A_Time& t) { return t.scale ? double(t.value) / double(t.scale) : 0.0; }

// After Effects: the frames of the layer the composition shows, from its in and out points (layer time) and the
// composition's length: the part of a long layer past the end is never rendered, and waiting for it would never end.
rudra_adobe::Clip after_effects_clip(const PF_InData* in_data) {
    const A_long step = frame_step(in_data);
    const double frame_s = in_data->time_scale ? double(step) / double(in_data->time_scale) : 0.0;
    int now = current_frame(in_data);
    double in_s = 0.0, out_s = in_data->time_scale ? double(in_data->total_time) / double(in_data->time_scale) : 0.0;
    auto* pf = acquire_suite<AEGP_PFInterfaceSuite1>(in_data, kAEGPPFInterfaceSuite, kAEGPPFInterfaceSuiteVersion1);
    auto* layers = acquire_suite<AEGP_LayerSuite8>(in_data, kAEGPLayerSuite, kAEGPLayerSuiteVersion8);
    auto* comps = acquire_suite<AEGP_CompSuite10>(in_data, kAEGPCompSuite, kAEGPCompSuiteVersion10);
    auto* items = acquire_suite<AEGP_ItemSuite9>(in_data, kAEGPItemSuite, kAEGPItemSuiteVersion9);
    AEGP_LayerH layer = nullptr;
    A_Time in{}, length{}, at{};
    if (pf && layers && !pf->AEGP_GetEffectLayer(in_data->effect_ref, &layer) && layer &&
        !layers->AEGP_GetLayerInPoint(layer, AEGP_LTimeMode_CompTime, &in) &&
        !layers->AEGP_GetLayerDuration(layer, AEGP_LTimeMode_CompTime, &length)) {
        double from = seconds(in), to = from + seconds(length);
        if (to < from) std::swap(from, to);   // a reversed layer
        AEGP_CompH comp = nullptr;
        AEGP_ItemH item = nullptr;
        A_Time comp_length{};
        if (comps && items && !layers->AEGP_GetLayerParentComp(layer, &comp) && comp && !comps->AEGP_GetItemFromComp(comp, &item) &&
            item && !items->AEGP_GetItemDuration(item, &comp_length) && seconds(comp_length) > 0.0) {
            from = std::max(from, 0.0);
            to = std::min(to, seconds(comp_length));
        }
        const A_u_long scale = in.scale ? in.scale : 1;
        const A_Time a{A_long(std::lround(from * scale)), scale}, b{A_long(std::lround(to * scale)), scale};
        A_Time la{}, lb{};
        if (to > from && !layers->AEGP_ConvertCompToLayerTime(layer, &a, &la) && !layers->AEGP_ConvertCompToLayerTime(layer, &b, &lb))
            in_s = seconds(la), out_s = seconds(lb);
        if (!layers->AEGP_GetLayerCurrentTime(layer, AEGP_LTimeMode_LayerTime, &at) && at.scale && frame_s > 0.0)
            now = int(std::floor(seconds(at) / frame_s + 0.5));
    }
    if (items) in_data->pica_basicP->ReleaseSuite(kAEGPItemSuite, kAEGPItemSuiteVersion9);
    if (comps) in_data->pica_basicP->ReleaseSuite(kAEGPCompSuite, kAEGPCompSuiteVersion10);
    if (layers) in_data->pica_basicP->ReleaseSuite(kAEGPLayerSuite, kAEGPLayerSuiteVersion8);
    if (pf) in_data->pica_basicP->ReleaseSuite(kAEGPPFInterfaceSuite, kAEGPPFInterfaceSuiteVersion1);
    return rudra_adobe::layer_clip(in_s, out_s, frame_s, now);
}

// Premiere Pro: the clip's length from its utility suite, and how far into it the playhead is from the sequence's time
// and the clip's start there (the suite's 9th version has the first). Without that the clip counts from the playhead.
rudra_adobe::Clip premiere_clip(const PF_InData* in_data) {
    constexpr double kTicks = 254016000000.0;   // Premiere's ticks a second
    const A_long step = frame_step(in_data);
    int duration = step ? int(in_data->total_time / step) : 1, into = -1;
    A_long n = 0, start = 0;
    PrTime at = 0;
    if (auto* u = acquire_suite<PF_UtilitySuite>(in_data, kPFUtilitySuite, kPFUtilitySuiteVersion9)) {
        if (!u->GetClipDuration(in_data->effect_ref, &n) && n > 0) duration = n;
        if (step && in_data->time_scale && !u->GetSequenceTime(in_data->effect_ref, &at) && !u->GetTrackItemStart(in_data->effect_ref, &start))
            into = int(std::floor(double(at) / kTicks * double(in_data->time_scale) / double(step) + 0.5)) - int(start);
        in_data->pica_basicP->ReleaseSuite(kPFUtilitySuite, kPFUtilitySuiteVersion9);
    } else if (auto* old = acquire_suite<PF_UtilitySuite4>(in_data, kPFUtilitySuite, kPFUtilitySuiteVersion4)) {
        if (!old->GetClipDuration(in_data->effect_ref, &n) && n > 0) duration = n;
        in_data->pica_basicP->ReleaseSuite(kPFUtilitySuite, kPFUtilitySuiteVersion4);
    }
    const rudra_adobe::Clip c = rudra_adobe::timeline_clip(current_frame(in_data), duration, into);
    rudra_adobe::log("Premiere: frame " + std::to_string(c.current) + " of the effect's time, " + std::to_string(into) +
                     " into the clip (-1: not known), " + std::to_string(duration) + " frames long");
    return c;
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

    // AI fill. None of it is keyframed: one fill for the clip.
    const PF_ParamFlags still = PF_ParamFlag_CANNOT_TIME_VARY, pressed = PF_ParamFlag_CANNOT_TIME_VARY | PF_ParamFlag_SUPERVISE;
    PF_ADD_TOPICX("AI fill (experimental)", 0, kIdAiGroup);
    PF_ADD_CHECKBOXX("AI fill", FALSE, pressed, kIdAiFill);
    PF_ADD_BUTTON("Prompt", "Edit prompt...", 0, pressed, kIdAiPrompt);
    PF_ADD_BUTTON("Suggest from this frame", "Suggest prompt", 0, pressed, kIdAiSuggest);
    PF_ADD_FLOAT_SLIDERX("Prompt strength", 0, 2, 0, 2, 1, PF_Precision_HUNDREDTHS, 0, still, kIdAiStrength);
    AEFX_CLR_STRUCT(def);
    def.flags = still;
    PF_ADD_SLIDER("From frame (0: first)", 0, 1000000, 0, 1000, 0, kIdAiFrom);
    AEFX_CLR_STRUCT(def);
    def.flags = still;
    PF_ADD_SLIDER("To frame (0: last)", 0, 1000000, 0, 1000, 0, kIdAiTo);
    AEFX_CLR_STRUCT(def);
    def.flags = still;
    PF_ADD_SLIDER("Steps", 10, 50, 10, 50, 30, kIdAiSteps);
    AEFX_CLR_STRUCT(def);
    def.flags = still;
    PF_ADD_SLIDER("Seed", 0, 999999, 0, 100, 0, kIdAiSeed);
    PF_ADD_BUTTON("Draw this clip", "Generate", 0, pressed, kIdAiGenerate);
    PF_ADD_BUTTON("Stop", "Cancel", 0, pressed, kIdAiCancel);
    PF_ADD_BUTTON("Progress", "Refresh status", 0, pressed, kIdAiRefresh);
    PF_ADD_BUTTON("Delete from disk", "Clear stored fill", 0, pressed, kIdAiClear);
    const std::string alpha = rudra_adobe::alpha_menu();
    PF_ADD_POPUPX("Alpha", count_choices(alpha), 1, alpha.c_str(), 0, kIdAiAlpha);
    AEFX_CLR_STRUCT(def);
    const PF_ArbitraryH none = new_state(in_data, rudra_adobe::pack({}));
    if (!none) return PF_Err_OUT_OF_MEMORY;
    PF_ADD_ARBITRARY2("AI fill data", 0, 0, still, PF_PUI_NO_ECW_UI | PF_PUI_INVISIBLE, none, kIdAiState, nullptr);
    AEFX_CLR_STRUCT(def);
    PF_END_TOPIC(kIdAiGroupEnd);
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
    p.ai_fill = params[kAiFill]->u.bd.value != 0;
    p.prompt_strength = params[kAiStrength]->u.fs_d.value;
    p.from = params[kAiFrom]->u.sd.value;
    p.to = params[kAiTo]->u.sd.value;
    p.steps = params[kAiSteps]->u.sd.value;
    p.seed = params[kAiSeed]->u.sd.value;
    p.alpha = params[kAiAlpha]->u.pd.value;
    return p;
}

PF_Err checked_out_params(PF_InData* in_data, rudra_adobe::Params& out, rudra_adobe::FillState& state) {
    PF_ParamDef defs[kParamCount];
    PF_ParamDef* ptrs[kParamCount] = {};
    bool have[kParamCount] = {};
    PF_Err err = PF_Err_NONE;
    for (int i = 1; i < kParamCount && !err; ++i) {
        AEFX_CLR_STRUCT(defs[i]);
        ptrs[i] = &defs[i];
        if (!has_value(i)) continue;
        err = PF_CHECKOUT_PARAM(in_data, i, in_data->current_time, in_data->time_step, in_data->time_scale, &defs[i]);
        have[i] = !err;
    }
    if (!err) {
        out = read_params(ptrs);
        state = state_of(in_data, ptrs[kAiState]);
    }
    for (int i = 1; i < kParamCount; ++i)
        if (have[i]) PF_CHECKIN_PARAM(in_data, &defs[i]);
    return err;
}

rudra_adobe::Image image(PF_EffectWorld* w, rudra_adobe::Layout layout) {
    return {layout, w->data, w->rowbytes, w->width, w->height};
}

PF_Err run(PF_InData* in_data, PF_OutData* out_data, const rudra_adobe::Params& p, const rudra_adobe::FillState& state, bool full,
           const rudra_adobe::Image& in, const rudra_adobe::Image& out) {
    try {
        const rudra_ofx::Outcome o = rudra_adobe::render_fill(p, state, host(in_data), current_frame(in_data), full, in, out);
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
        // The fill's state on the disk: a frame cached while it was collected or drawn is not the finished one's.
        // At every frame, AI fill off too: After Effects stops with "internal verification failure" on a frame where an
        // I_MIX_GUID_DEPENDENCIES effect mixed nothing in.
        rudra_adobe::Params p;
        rudra_adobe::FillState state;
        if (!(err = checked_out_params(in_data, p, state)) && extra->cb->GuidMixInPtr) {
            std::string token = "unknown";
            try {
                token = rudra_adobe::cache_token(rudra_adobe::fill_settings(p, state, host(in_data), current_frame(in_data), true));
            } catch (const std::exception& e) {
                rudra_adobe::log(std::string("The fill's state could not be read: ") + e.what());
            }
            err = extra->cb->GuidMixInPtr(in_data->effect_ref, A_u_long(token.size()), token.data());
        }
    }
    return err;
}

PF_Err smart_render(PF_InData* in_data, PF_OutData* out_data, PF_SmartRenderExtra* extra) {
    PF_EffectWorld *src = nullptr, *dst = nullptr;
    PF_Err err = extra->cb->checkout_layer_pixels(in_data->effect_ref, kInput, &src);
    if (!err) err = extra->cb->checkout_output(in_data->effect_ref, &dst);
    if (err || !src || !dst) return err;
    rudra_adobe::Params p;
    rudra_adobe::FillState state;
    if ((err = checked_out_params(in_data, p, state))) {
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
    err = run(in_data, out_data, p, state, full_size(in_data, dst), image(src, layout), image(dst, layout));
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
    return run(in_data, out_data, read_params(params), state_of(in_data, params[kAiState]), full_size(in_data, output), image(src, layout),
               image(output, layout));
}

// AI fill's checkbox and buttons (the host's main thread).
PF_Err user_changed_param(PF_InData* in_data, PF_ParamDef* params[], const PF_UserChangedParamExtra* which) {
    rudra_adobe::Press what;
    switch (which->param_index) {
        case kAiFill: what = rudra_adobe::Press::ai_fill; break;
        case kAiPrompt: what = rudra_adobe::Press::prompt; break;
        case kAiSuggest: what = rudra_adobe::Press::suggest; break;
        case kAiGenerate: what = rudra_adobe::Press::generate; break;
        case kAiCancel: what = rudra_adobe::Press::cancel; break;
        case kAiRefresh: what = rudra_adobe::Press::refresh; break;
        case kAiClear: what = rudra_adobe::Press::clear; break;
        default: return PF_Err_NONE;
    }
    static rudra_adobe::PressFilter filter;   // presses come on one thread, whichever effect they are for
    const auto now = [] { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); };
    if (!filter.accept(now())) {
        filter.done(now());
        return PF_Err_NONE;
    }
    void* window = nullptr;
#ifdef AE_OS_WIN   // the SDK has no such window on a Mac
    if (in_data->utils->get_platform_data) PF_GET_PLATFORM_DATA(PF_PlatData_MAIN_WND, &window);
#endif
    const rudra_adobe::Ui ui = rudra_adobe::windows_ui(window);
    try {
        rudra_adobe::FillState state = state_of(in_data, params[kAiState]);
        const rudra_adobe::Clip clip = is_premiere(in_data) ? premiere_clip(in_data) : after_effects_clip(in_data);
        const rudra_adobe::Pressed r = rudra_adobe::press(what, read_params(params), state, host(in_data), clip, ui);
        if (r.state) {
            const std::vector<unsigned char> b = rudra_adobe::pack(state);
            PF_Handle h = reinterpret_cast<PF_Handle>(params[kAiState]->u.arb_d.value);
            if (h && PF_GET_HANDLE_SIZE(h) >= b.size()) {
                if (void* p = PF_LOCK_HANDLE(h)) std::memcpy(p, b.data(), b.size());
                PF_UNLOCK_HANDLE(h);
            } else {
                params[kAiState]->u.arb_d.value = new_state(in_data, b);
            }
            params[kAiState]->uu.change_flags |= PF_ChangeFlag_CHANGED_VALUE;
        }
        if (r.turn_on) {
            params[kAiFill]->u.bd.value = TRUE;
            params[kAiFill]->uu.change_flags |= PF_ChangeFlag_CHANGED_VALUE;
        }
    } catch (const std::exception& e) {
        ui.message(std::string("RUDRA: ") + e.what());
    }
    filter.done(now());
    return PF_Err_NONE;
}

PF_Err global_setdown() {
    rudra_adobe::close_windows();
    rudra_adobe::shut_down();
    return PF_Err_NONE;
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
            case PF_Cmd_GLOBAL_SETDOWN: return global_setdown();
            case PF_Cmd_PARAMS_SETUP: return params_setup(in_data, out_data);
            case PF_Cmd_ARBITRARY_CALLBACK: return arbitrary(in_data, static_cast<PF_ArbParamsExtra*>(extra));
            case PF_Cmd_USER_CHANGED_PARAM:
                return user_changed_param(in_data, params, static_cast<const PF_UserChangedParamExtra*>(extra));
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
