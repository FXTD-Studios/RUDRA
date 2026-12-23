// RUDRA.aex in a stand-in for After Effects and Premiere Pro (23 Dec 2026): the built plug-in loaded and called through the
// SDK's entry points, with the suites and callbacks it uses, one frame and one press at a time. AI fill end to end in both
// hosts' ways: SmartFX with ARGB in layer time, and RENDER with BGRA in clip time; and its real windows, which a thread of
// the test finds and presses. Not a check of the hosts themselves: docs/ADOBE_PLUGIN.md lists what to try there.
// Windows, with Adobe's SDK (RUDRA_BUILD_ADOBE).
#include <gtest/gtest.h>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "AEConfig.h"
#include "entry.h"
#include "AE_Effect.h"
#include "AE_EffectCB.h"
#include "AE_EffectCBSuites.h"
#include "AE_EffectSuites.h"
#include "AE_GeneralPlug.h"
#include "AE_Macros.h"
#include "PrSDKAESupport.h"

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <string>
#include <thread>
#include <vector>

#include "adobe_fill.hpp"

namespace fs = std::filesystem;

namespace {

constexpr int kW = 24, kH = 12;
constexpr A_long kStep = 1001;
constexpr A_u_long kScale = 24000;
using Entry = PF_Err (*)(PF_Cmd, PF_InData*, PF_OutData*, PF_ParamDef**, PF_LayerDef*, void*);

// ---- the host's side, one at a time ----

struct Handle {
    void* data;   // first: a PF_Handle points at a pointer to its data
    std::size_t size;
    int locks;
};
struct Host {
    std::vector<PF_ParamDef> params;
    std::string mixed;              // GuidMixInPtr's bytes, the last frame's
    std::vector<float> in, out;
    PF_EffectWorld src{}, dst{};
    A_long now = 0;                 // frame, in the effect's time
    int handles = 0, checked_out = 0;
    // After Effects: the layer enters the composition at its frame 2 with its own frame 5, is 10 frames long, and the
    // composition ends after 5: frames 5, 6 and 7 of the layer are shown.
    A_long layer_in = 5, comp_in = 2, length = 10, comp_length = 5;
    // Premiere: the clip starts at the sequence's frame 40; `sequence` is the playhead's; the effect's time starts at 7.
    A_long clip_frames = 3, track_start = 40, sequence = 40;
    bool new_suite = true;
    std::vector<PrPixelFormat> formats;
} g;

PF_Handle new_handle(A_u_longlong n) {
    auto* h = new Handle{std::calloc(1, std::size_t(n)), std::size_t(n), 0};
    ++g.handles;
    return reinterpret_cast<PF_Handle>(h);
}
void* lock_handle(PF_Handle h) {
    ++reinterpret_cast<Handle*>(h)->locks;
    return reinterpret_cast<Handle*>(h)->data;
}
void unlock_handle(PF_Handle h) { --reinterpret_cast<Handle*>(h)->locks; }
void dispose_handle(PF_Handle h) {
    auto* x = reinterpret_cast<Handle*>(h);
    EXPECT_EQ(x->locks, 0);
    std::free(x->data);
    delete x;
    --g.handles;
}
A_u_longlong handle_size(PF_Handle h) { return reinterpret_cast<Handle*>(h)->size; }
PF_Err platform_data(PF_ProgPtr, PF_PlatDataID, void* out) {
    *static_cast<void**>(out) = nullptr;
    return PF_Err_NONE;
}
PF_Err add_param(PF_ProgPtr, PF_ParamIndex, PF_ParamDefPtr def) {
    g.params.push_back(*def);
    return PF_Err_NONE;
}
PF_Err checkout_param(PF_ProgPtr, PF_ParamIndex i, A_long, A_long, A_u_long, PF_ParamDef* to) {
    const PF_ParamType t = g.params.at(std::size_t(i)).param_type;
    EXPECT_NE(t, PF_Param_BUTTON);
    EXPECT_NE(t, PF_Param_GROUP_START);
    EXPECT_NE(t, PF_Param_GROUP_END);
    EXPECT_NE(i, 0) << "no layer is checked out this way";
    *to = g.params[std::size_t(i)];
    ++g.checked_out;
    return PF_Err_NONE;
}
PF_Err checkin_param(PF_ProgPtr, PF_ParamDef*) {
    --g.checked_out;
    return PF_Err_NONE;
}

A_Time frames(A_long n) { return {n * kStep, kScale}; }
PF_WorldSuite2 world_suite{nullptr, nullptr, [](const PF_EffectWorld*, PF_PixelFormat* f) -> PF_Err {
                               *f = PF_PixelFormat_ARGB128;
                               return PF_Err_NONE;
                           }};
PF_PixelFormatSuite1 pixel_suite{};
PF_UtilitySuite utility_suite{};
PF_UtilitySuite4 old_utility_suite{};
AEGP_PFInterfaceSuite1 pf_suite{};
AEGP_LayerSuite8 layer_suite{};
AEGP_CompSuite10 comp_suite{};
AEGP_ItemSuite9 item_suite{};
SPBasicSuite basic{};
std::map<std::string, int> held;
bool premiere = false;

SPErr acquire(const char* name, int32 version, const void** suite) {
    const std::string n = name;
    *suite = nullptr;
    if (n == kPFWorldSuite && version == kPFWorldSuiteVersion2) *suite = &world_suite;
    if (premiere && n == kPFPixelFormatSuite && version == kPFPixelFormatSuiteVersion1) *suite = &pixel_suite;
    if (premiere && n == kPFUtilitySuite && version == kPFUtilitySuiteVersion9 && g.new_suite) *suite = &utility_suite;
    if (premiere && n == kPFUtilitySuite && version == kPFUtilitySuiteVersion4) *suite = &old_utility_suite;
    if (!premiere && n == kAEGPPFInterfaceSuite && version == kAEGPPFInterfaceSuiteVersion1) *suite = &pf_suite;
    if (!premiere && n == kAEGPLayerSuite && version == kAEGPLayerSuiteVersion8) *suite = &layer_suite;
    if (!premiere && n == kAEGPCompSuite && version == kAEGPCompSuiteVersion10) *suite = &comp_suite;
    if (!premiere && n == kAEGPItemSuite && version == kAEGPItemSuiteVersion9) *suite = &item_suite;
    if (!*suite) return 1;
    ++held[n];
    return kSPNoError;
}
SPErr release(const char* name, int32) {
    --held[name];
    return kSPNoError;
}

void fill_suites() {
    basic.AcquireSuite = acquire, basic.ReleaseSuite = release;
    pf_suite.AEGP_GetEffectLayer = [](PF_ProgPtr, AEGP_LayerH* l) -> A_Err { return *l = reinterpret_cast<AEGP_LayerH>(&g), 0; };
    layer_suite.AEGP_GetLayerParentComp = [](AEGP_LayerH, AEGP_CompH* c) -> A_Err { return *c = reinterpret_cast<AEGP_CompH>(&g), 0; };
    layer_suite.AEGP_GetLayerInPoint = [](AEGP_LayerH, AEGP_LTimeMode m, A_Time* t) -> A_Err {
        return *t = frames(m == AEGP_LTimeMode_CompTime ? g.comp_in : g.layer_in), 0;
    };
    layer_suite.AEGP_GetLayerDuration = [](AEGP_LayerH, AEGP_LTimeMode, A_Time* t) -> A_Err { return *t = frames(g.length), 0; };
    layer_suite.AEGP_GetLayerCurrentTime = [](AEGP_LayerH, AEGP_LTimeMode, A_Time* t) -> A_Err { return *t = frames(g.now), 0; };
    layer_suite.AEGP_ConvertCompToLayerTime = [](AEGP_LayerH, const A_Time* c, A_Time* l) -> A_Err {
        return *l = {c->value + (g.layer_in - g.comp_in) * kStep, c->scale}, 0;
    };
    comp_suite.AEGP_GetItemFromComp = [](AEGP_CompH, AEGP_ItemH* i) -> A_Err { return *i = reinterpret_cast<AEGP_ItemH>(&g), 0; };
    item_suite.AEGP_GetItemDuration = [](AEGP_ItemH, A_Time* t) -> A_Err { return *t = frames(g.comp_length), 0; };
    pixel_suite.AddSupportedPixelFormat = [](PF_ProgPtr, PrPixelFormat f) -> PF_Err { return g.formats.push_back(f), PF_Err_NONE; };
    pixel_suite.ClearSupportedPixelFormats = [](PF_ProgPtr) -> PF_Err { return g.formats.clear(), PF_Err_NONE; };
    pixel_suite.GetPixelFormat = [](PF_EffectWorld*, PrPixelFormat* f) -> PF_Err { return *f = PrPixelFormat_BGRA_4444_32f, PF_Err_NONE; };
    utility_suite.GetClipDuration = [](PF_ProgPtr, A_long* n) -> PF_Err { return *n = g.clip_frames, PF_Err_NONE; };
    utility_suite.GetTrackItemStart = [](PF_ProgPtr, A_long* n) -> PF_Err { return *n = g.track_start, PF_Err_NONE; };
    utility_suite.GetSequenceTime = [](PF_ProgPtr, PrTime* t) -> PF_Err {
        return *t = PrTime(std::llround(double(g.sequence) * kStep / kScale * 254016000000.0)), PF_Err_NONE;
    };
    old_utility_suite.GetClipDuration = utility_suite.GetClipDuration;
}

class AdobeHost : public ::testing::TestWithParam<bool> {
protected:
    static void SetUpTestSuite() {
        fill_suites();
        aex_ = LoadLibraryW(fs::path(RUDRA_AEX).wstring().c_str());
        ASSERT_NE(aex_, nullptr) << GetLastError();
        entry_ = reinterpret_cast<Entry>(reinterpret_cast<void*>(GetProcAddress(aex_, "EffectMain")));
        ASSERT_NE(entry_, nullptr);
    }
    static void TearDownTestSuite() {
        if (aex_) FreeLibrary(aex_);
    }
    void SetUp() override {
        root_ = fs::temp_directory_path() / "rudra_adobe_host_test";
        std::error_code ec;
        fs::remove_all(root_, ec);
        fs::create_directories(root_ / "repo" / "rudra" / "genfill");
        fs::create_directories(root_ / "base" / "transformer");
        fs::create_directories(root_ / "log");
        std::ofstream(root_ / "repo" / "rudra" / "genfill" / "ofx_job.py") << "#";
        std::ofstream(root_ / "base" / "transformer" / "config.json") << "{}";
        std::ofstream(root_ / "lora.safetensors") << "x";
        const auto q = [](const fs::path& p) { return "\"" + p.generic_string() + "\""; };
        std::ofstream(root_ / "ofx_engine.json") << "{\"genfill\": {\"python\": " << q(RUDRA_OFX_FAKE_ENGINE) << ", \"repo\": " << q(root_ / "repo")
                                                 << ", \"base\": " << q(root_ / "base") << ", \"lora\": " << q(root_ / "lora.safetensors") << "}}";
        SetEnvironmentVariableW(L"RUDRA_OFX_FAKE_JOB", nullptr);
        // Both: the plug-in may have another C runtime than the test's, with an environment of its own.
        for (const auto& [name, value] : std::map<std::string, fs::path>{{"RUDRA_OFX_FILL_ROOT", root_ / "store"},
                                                                       {"RUDRA_OFX_ENGINE_CONFIG", root_ / "ofx_engine.json"},
                                                                       {"RUDRA_OFX_LOG_DIR", root_ / "log"}}) {
            SetEnvironmentVariableA(name.c_str(), value.string().c_str());
            _putenv_s(name.c_str(), value.string().c_str());
        }
        premiere = GetParam();
        g = Host{};
        held.clear();
        g.params.resize(1);
        in_ = PF_InData{};
        in_.inter.add_param = add_param, in_.inter.checkout_param = checkout_param, in_.inter.checkin_param = checkin_param;
        utils_ = _PF_UtilCallbacks{};
        utils_.host_new_handle = new_handle, utils_.host_lock_handle = lock_handle, utils_.host_unlock_handle = unlock_handle;
        utils_.host_dispose_handle = dispose_handle, utils_.host_get_handle_size = handle_size, utils_.get_platform_data = platform_data;
        in_.utils = &utils_;
        in_.effect_ref = reinterpret_cast<PF_ProgPtr>(&g);
        in_.pica_basicP = &basic;
        in_.appl_id = premiere ? 'PrMr' : 'FXTC';
        in_.time_step = kStep, in_.local_time_step = kStep, in_.time_scale = kScale, in_.total_time = 100 * kStep;
        in_.width = kW, in_.height = kH;
        in_.downsample_x = in_.downsample_y = {1, 1};
        in_.field = PF_Field_FRAME;
        g.now = premiere ? 7 : 5;
        PF_OutData out{};
        ASSERT_EQ(call(PF_Cmd_GLOBAL_SETUP, out), PF_Err_NONE);
        flags2_ = out.out_flags2;
        out = PF_OutData{};
        ASSERT_EQ(call(PF_Cmd_PARAMS_SETUP, out), PF_Err_NONE);
        ASSERT_EQ(std::size_t(out.num_params), g.params.size());
        for (std::size_t i = 1; i < g.params.size(); ++i) {
            PF_ParamDef& p = g.params[i];
            names_[p.PF_DEF_NAME] = int(i);
            if (p.param_type == PF_Param_ARBITRARY_DATA) state_ = int(i), p.u.arb_d.value = copy(p.u.arb_d.dephault);
        }
        ASSERT_GT(state_, 0);
        // The output Premiere and After Effects can hold in this test: PQ, so 1.0 is not passed.
        g.params[std::size_t(names_["Output"])].u.pd.value = 3;
    }
    void TearDown() override {
        PF_OutData out{};
        EXPECT_EQ(call(PF_Cmd_GLOBAL_SETDOWN, out), PF_Err_NONE);
        for (const auto& [name, n] : held) EXPECT_EQ(n, 0) << name << " not released";
        EXPECT_EQ(g.checked_out, 0);
        arb(PF_Arbitrary_DISPOSE_FUNC, [&](PF_ArbParamsExtra& x) { x.u.dispose_func_params.arbH = g.params[std::size_t(state_)].u.arb_d.value; });
        arb(PF_Arbitrary_DISPOSE_FUNC, [&](PF_ArbParamsExtra& x) { x.u.dispose_func_params.arbH = g.params[std::size_t(state_)].u.arb_d.dephault; });
        EXPECT_EQ(g.handles, 0);
    }

    PF_Err call(PF_Cmd cmd, PF_OutData& out, void* extra = nullptr) {
        in_.current_time = g.now * kStep;
        std::vector<PF_ParamDef*> ptrs;
        for (auto& p : g.params) ptrs.push_back(&p);
        g.params[0].u.ld = g.src;
        return entry_(cmd, &in_, &out, ptrs.data(), &g.dst, extra);
    }
    void arb(PF_FunctionSelector what, const std::function<void(PF_ArbParamsExtra&)>& set) {
        PF_ArbParamsExtra x{};
        x.which_function = what;
        set(x);
        PF_OutData out{};
        ASSERT_EQ(call(PF_Cmd_ARBITRARY_CALLBACK, out, &x), PF_Err_NONE);
    }
    PF_ArbitraryH copy(PF_ArbitraryH from) {
        PF_ArbitraryH to = nullptr;
        arb(PF_Arbitrary_COPY_FUNC, [&](PF_ArbParamsExtra& x) { x.u.copy_func_params.src_arbH = from, x.u.copy_func_params.dst_arbPH = &to; });
        return to;
    }
    rudra_adobe::FillState state() {
        PF_Handle h = reinterpret_cast<PF_Handle>(g.params[std::size_t(state_)].u.arb_d.value);
        return rudra_adobe::unpack(reinterpret_cast<Handle*>(h)->data, reinterpret_cast<Handle*>(h)->size);
    }
    // A press as the host sends it; true when the plug-in changed the hidden parameter (so the host renders again).
    bool press(const std::string& button) {
        std::this_thread::sleep_for(std::chrono::milliseconds(200));   // a person's
        return message(button);
    }
    bool message(const std::string& button) {
        PF_UserChangedParamExtra x{names_.at(button)};
        PF_OutData out{};
        EXPECT_EQ(call(PF_Cmd_USER_CHANGED_PARAM, out, &x), PF_Err_NONE);
        PF_ChangeFlags& f = g.params[std::size_t(state_)].uu.change_flags;
        const bool changed = (f & PF_ChangeFlag_CHANGED_VALUE) != 0;
        f = 0;
        return changed;
    }
    // One frame, as each host asks for it.
    std::string draw(A_long frame, float shift = 0.0f, bool full = true) {
        g.now = frame;
        in_.downsample_x = in_.downsample_y = {1, A_u_long(full ? 1 : 2)};
        const int r = premiere ? 2 : 1, gr = premiere ? 1 : 2, b = premiere ? 0 : 3, al = premiere ? 3 : 0;
        g.in.assign(std::size_t(kW) * kH * 4, 0.0f), g.out.assign(g.in.size(), -1.0f);
        for (int y = 0; y < kH; ++y)
            for (int x = 0; x < kW; ++x) {
                float* q = &g.in[(std::size_t(y) * kW + std::size_t(x)) * 4];
                const bool clipped = x > 16 && y < 5;
                q[r] = clipped ? 1.0f : 0.8f * float(x) / kW + shift, q[gr] = clipped ? 1.0f : 0.8f * float(y) / kH + shift;
                q[b] = clipped ? 1.0f : 0.3f, q[al] = 1.0f;
            }
        for (auto* w : {&g.src, &g.dst}) {
            *w = PF_EffectWorld{};
            w->width = kW, w->height = kH, w->rowbytes = kW * 16;
        }
        g.src.data = reinterpret_cast<PF_PixelPtr>(g.in.data()), g.dst.data = reinterpret_cast<PF_PixelPtr>(g.out.data());
        PF_OutData out{};
        if (premiere) {
            EXPECT_EQ(call(PF_Cmd_RENDER, out), PF_Err_NONE);
        } else {
            PF_PreRenderInput pi{};
            PF_PreRenderOutput po{};
            PF_PreRenderCallbacks pc{};
            pc.checkout_layer = [](PF_ProgPtr, PF_ParamIndex, A_long, const PF_RenderRequest*, A_long, A_long, A_u_long, PF_CheckoutResult* res) -> PF_Err {
                *res = PF_CheckoutResult{};
                res->result_rect = res->max_result_rect = {0, 0, kW, kH};
                return PF_Err_NONE;
            };
            pc.GuidMixInPtr = [](PF_ProgPtr, A_u_long n, const void* p) -> PF_Err { return g.mixed.assign(static_cast<const char*>(p), n), PF_Err_NONE; };
            PF_PreRenderExtra pe{&pi, &po, &pc};
            g.mixed.clear();
            EXPECT_EQ(call(PF_Cmd_SMART_PRE_RENDER, out, &pe), PF_Err_NONE);
            // After Effects' own check (27.0, 23 Dec 2026): an effect with I_MIX_GUID_DEPENDENCIES mixes something in at every
            // frame, or it stops with "internal verification failure" on each.
            EXPECT_FALSE(g.mixed.empty()) << "I_MIX_GUID_DEPENDENCIES effect missing call to GuidMixInPtr during SMART_PRE_RENDER";
            PF_SmartRenderInput si{};
            PF_SmartRenderCallbacks sc{};
            sc.checkout_layer_pixels = [](PF_ProgPtr, A_long, PF_EffectWorld** w) -> PF_Err { return *w = &g.src, PF_Err_NONE; };
            sc.checkin_layer_pixels = [](PF_ProgPtr, A_long) -> PF_Err { return PF_Err_NONE; };
            sc.checkout_output = [](PF_ProgPtr, PF_EffectWorld** w) -> PF_Err { return *w = &g.dst, PF_Err_NONE; };
            PF_SmartRenderExtra se{&si, &sc};
            EXPECT_EQ(call(PF_Cmd_SMART_RENDER, out, &se), PF_Err_NONE);
        }
        EXPECT_GE(g.out[0], 0.0f) << "a picture was written";
        return out.return_msg;
    }
    // Waits for one of the plug-in's windows and does `act` with it, on a thread of its own (the press is waiting).
    static std::thread when_window(const wchar_t* cls, const wchar_t* title, std::function<void(HWND)> act) {
        return std::thread([=] {
            for (int i = 0; i < 400; ++i, std::this_thread::sleep_for(std::chrono::milliseconds(25)))
                if (HWND h = FindWindowW(cls, title); h && IsWindowVisible(h)) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(100));
                    return act(h);
                }
            ADD_FAILURE() << "no window";
        });
    }
    static std::wstring text(HWND h, int id) {
        wchar_t b[1024] = {};
        SendMessageW(GetDlgItem(h, id), WM_GETTEXT, 1024, reinterpret_cast<LPARAM>(b));
        return b;
    }
    std::string log() const {
        std::ifstream f(root_ / "log" / "rudra_adobe.log");
        return {std::istreambuf_iterator<char>(f), {}};
    }
    bool drawn() const {   // the job says done
        for (int i = 0; i < 200; ++i, std::this_thread::sleep_for(std::chrono::milliseconds(50)))
            if (fs::exists(root_ / "store"))
                for (const auto& e : fs::recursive_directory_iterator(root_ / "store"))
                    if (e.path().filename() == "status.json") {
                        std::ifstream f(e.path());
                        const std::string s{std::istreambuf_iterator<char>(f), {}};
                        if (s.find("\"done\",") != std::string::npos || s.find("\"state\":\"done\"") != std::string::npos) return true;
                    }
        return false;
    }

    static inline HMODULE aex_ = nullptr;
    static inline Entry entry_ = nullptr;
    PF_InData in_{};
    _PF_UtilCallbacks utils_{};
    std::map<std::string, int> names_;
    int state_ = 0;
    A_long flags2_ = 0;
    fs::path root_;
};

}  // namespace

TEST_P(AdobeHost, TheParametersAreDescribedAndTheOldOnesKeepTheirPlaces) {
    EXPECT_EQ(flags2_, 0x08201400);   // RUDRA_PiPL.r says the same, or After Effects warns
    EXPECT_EQ(names_["Source curve"], 1);
    EXPECT_EQ(names_["Limit softness"], 12);
    for (std::size_t i = 1; i < g.params.size(); ++i) EXPECT_EQ(g.params[i].uu.id, A_long(i)) << i;   // disk ids: never renumbered
    EXPECT_FALSE(g.params[std::size_t(names_["AI fill"])].u.bd.value);
    EXPECT_NE(g.params[std::size_t(state_)].ui_flags & PF_PUI_NO_ECW_UI, 0);
    for (const char* b : {"Prompt", "Suggest from this frame", "Draw this clip", "Stop", "Progress", "Delete from disk"}) {
        ASSERT_TRUE(names_.count(b)) << b;
        EXPECT_NE(g.params[std::size_t(names_[b])].flags & PF_ParamFlag_SUPERVISE, 0) << b;
    }
    if (premiere) EXPECT_EQ(g.formats.front(), PrPixelFormat_BGRA_4444_32f);
}

TEST_P(AdobeHost, GenerateTheFramesTheProgressWindowAndTheStoredFill) {
    const A_long first = g.now;
    EXPECT_EQ(draw(first), "");
    const std::vector<float> plain = g.out;
    EXPECT_EQ(g.mixed, premiere ? "" : "off");   // AI fill off: one value for every frame
    EXPECT_TRUE(press("Draw this clip"));
    EXPECT_TRUE(g.params[std::size_t(names_["AI fill"])].u.bd.value);   // turned on
    EXPECT_NE(g.params[std::size_t(names_["AI fill"])].uu.change_flags & PF_ChangeFlag_CHANGED_VALUE, 0);
    rudra_adobe::FillState s = state();
    EXPECT_EQ(s.origin, first);
    EXPECT_EQ(s.first, 1);
    EXPECT_EQ(s.count, 3) << log();
    HWND bar = nullptr;
    std::wstring said;
    when_window(L"FXTD.RUDRA.Progress", nullptr, [&](HWND h) { bar = h, said = text(h, 102); }).join();
    EXPECT_NE(said.find(L"collecting frames, 0 of 3"), std::wstring::npos) << std::string(said.begin(), said.end());
    EXPECT_EQ(text(bar, IDCANCEL), L"Cancel");
    draw(first);
    const std::string collecting = g.mixed;
    EXPECT_EQ(collecting, premiere ? "" : "collecting");
    EXPECT_NE(g.out, plain);   // the guide is in the picture
    draw(first + 1, 0.02f, false);   // a reduced size: not taken
    EXPECT_NE(log().find("came at a reduced size"), std::string::npos) << log();
    draw(first + 2, 0.04f);
    draw(first + 1, 0.02f);
    ASSERT_TRUE(drawn()) << log();
    std::this_thread::sleep_for(std::chrono::milliseconds(1200));   // the window asks twice a second
    EXPECT_EQ(text(bar, IDCANCEL), L"Close");
    EXPECT_NE(text(bar, 102).find(L"ready"), std::wstring::npos);
    SendMessageW(bar, WM_COMMAND, IDCANCEL, 0);
    EXPECT_FALSE(IsWindowVisible(bar));
    EXPECT_TRUE(press("Progress"));   // Refresh status: the host draws again
    draw(first);
    if (!premiere) EXPECT_EQ(g.mixed, "done");
    ASSERT_EQ(g.out.size(), plain.size());
    for (std::size_t i = 0; i < plain.size(); ++i) ASSERT_NEAR(g.out[i], plain[i], 3e-3f) << i;   // through half floats

    // Saved with the project and read again: the same fill, nothing drawn.
    std::vector<char> flat;
    A_u_long size = 0;
    PF_ArbitraryH& value = g.params[std::size_t(state_)].u.arb_d.value;
    arb(PF_Arbitrary_FLAT_SIZE_FUNC, [&](PF_ArbParamsExtra& x) { x.u.flat_size_func_params.arbH = value, x.u.flat_size_func_params.flat_data_sizePLu = &size; });
    flat.resize(size);
    arb(PF_Arbitrary_FLATTEN_FUNC, [&](PF_ArbParamsExtra& x) {
        x.u.flatten_func_params.arbH = value, x.u.flatten_func_params.buf_sizeLu = size, x.u.flatten_func_params.flat_dataPV = flat.data();
    });
    PF_ArbitraryH again = nullptr;
    arb(PF_Arbitrary_UNFLATTEN_FUNC, [&](PF_ArbParamsExtra& x) {
        x.u.unflatten_func_params.buf_sizeLu = size, x.u.unflatten_func_params.flat_dataPV = flat.data(), x.u.unflatten_func_params.arbPH = &again;
    });
    PF_ArbCompareResult same = PF_ArbCompare_NOT_EQUAL;
    arb(PF_Arbitrary_COMPARE_FUNC, [&](PF_ArbParamsExtra& x) {
        x.u.compare_func_params.a_arbH = value, x.u.compare_func_params.b_arbH = again, x.u.compare_func_params.compareP = &same;
    });
    EXPECT_EQ(same, PF_ArbCompare_EQUAL);
    dispose_handle(reinterpret_cast<PF_Handle>(value));
    value = again;
    draw(first + 1, 0.02f);
    if (!premiere) EXPECT_EQ(g.mixed, "done");
}

TEST_P(AdobeHost, ThePromptIsTypedInItsWindowAndCancelLeavesIt) {
    // Text beyond the code page: UTF-16 in the window, UTF-8 in the project.
    const std::wstring typed = L"  \u0633\u0645\u0627\u0621, ciel cl\u00E9ment ";
    auto t = when_window(L"FXTD.RUDRA.Prompt", nullptr, [&](HWND h) {
        SendMessageW(GetDlgItem(h, 101), WM_SETTEXT, 0, reinterpret_cast<LPARAM>(typed.c_str()));
        PostMessageW(h, WM_COMMAND, IDOK, 0);
    });
    EXPECT_TRUE(press("Prompt"));
    t.join();
    EXPECT_EQ(state().prompt, "\xD8\xB3\xD9\x85\xD8\xA7\xD8\xA1, ciel cl\xC3\xA9ment");
    EXPECT_FALSE(message("Prompt"));   // Premiere's second message for the same press: no second window
    std::wstring opened;
    t = when_window(L"FXTD.RUDRA.Prompt", nullptr, [&](HWND h) {
        opened = text(h, 101);
        SendMessageW(GetDlgItem(h, 101), WM_SETTEXT, 0, reinterpret_cast<LPARAM>(L"other"));
        PostMessageW(GetDlgItem(h, 101), WM_KEYDOWN, VK_ESCAPE, 1);
    });
    EXPECT_FALSE(press("Prompt"));
    t.join();
    EXPECT_EQ(opened, L"\u0633\u0645\u0627\u0621, ciel cl\u00E9ment");
    EXPECT_EQ(state().prompt, "\xD8\xB3\xD9\x85\xD8\xA7\xD8\xA1, ciel cl\xC3\xA9ment");
}

TEST_P(AdobeHost, CancelInTheProgressWindowStopsCollecting) {
    const A_long first = g.now;
    draw(first);
    press("Draw this clip");
    HWND bar = nullptr;
    when_window(L"FXTD.RUDRA.Progress", nullptr, [&](HWND h) { bar = h; }).join();
    draw(first);
    SendMessageW(bar, WM_COMMAND, IDCANCEL, 0);
    EXPECT_EQ(text(bar, IDCANCEL), L"Close");
    draw(first + 1, 0.02f);
    draw(first + 2, 0.04f);
    int stored = 0;
    for (const auto& e : fs::recursive_directory_iterator(root_ / "store")) stored += e.path().extension() == ".tif";
    EXPECT_EQ(stored, 1);
}

TEST_P(AdobeHost, AResetPressesNothing) {
    press("AI fill");
    for (const char* b : {"Prompt", "Suggest from this frame", "Draw this clip", "Stop", "Progress", "Delete from disk"}) message(b);
    EXPECT_EQ(state().count, 0);
    EXPECT_EQ(FindWindowW(L"FXTD.RUDRA.Prompt", nullptr), nullptr);
    EXPECT_FALSE(fs::exists(root_ / "store"));
}

TEST_P(AdobeHost, SuggestPromptOffersItsTextForEditing) {
    press("AI fill");   // the checkbox: from here on frames are kept
    draw(g.now);
    auto t = when_window(L"FXTD.RUDRA.Prompt", nullptr, [&](HWND h) {
        EXPECT_NE(text(h, 102).find(L"From this shot"), std::wstring::npos);
        PostMessageW(h, WM_COMMAND, IDOK, 0);
    });
    EXPECT_TRUE(press("Suggest from this frame"));
    t.join();
    EXPECT_EQ(state().prompt, "bright hazy sky, stand-in");
}

TEST_P(AdobeHost, TheWholeClipIsTakenWhereverThePlayheadIs) {
    if (premiere) g.sequence = 42;   // the clip's third frame
    g.now += 2;
    const A_long first = g.now - 2;
    draw(g.now);
    press("Draw this clip");
    EXPECT_EQ(state().origin, first) << log();
    EXPECT_EQ(state().count, 3);
    if (!premiere) return;
    g.new_suite = false;             // an older Premiere does not say: from the playhead on
    press("Draw this clip");
    EXPECT_EQ(state().origin, g.now) << log();
    EXPECT_EQ(state().count, 3);
}

INSTANTIATE_TEST_SUITE_P(Hosts, AdobeHost, ::testing::Values(false, true), [](const auto& i) { return i.param ? "PremierePro" : "AfterEffects"; });
