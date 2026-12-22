#include "rudra/render/viewer_window.hpp"
#include "rudra/render/gl_format.hpp"

#include <QDropEvent>
#include <QFile>
#include <QMimeData>
#include <QUrl>
#include <QExposeEvent>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QOffscreenSurface>
#include <QPlatformSurfaceEvent>
#include <QWheelEvent>
#include <rhi/qrhi.h>
#include <rhi/qshaderbaker.h>

#include "rudra/render/qt_vulkan.hpp"
#if RUDRA_QT_VULKAN
#include <QVulkanInstance>
#endif
#include <QScreen>

#ifdef Q_OS_WIN
#include <dxgi1_6.h>
#endif

#include <algorithm>
#include <cmath>
#include <cstring>
#include <optional>

#include "passes.hpp"
#include "scope_pass.hpp"
#include <QTimer>
#include <utility>
#include "rudra/core/baseline.hpp"
#include "rudra/core/hdr10.hpp"
#include "rudra/core/video_predict.hpp"   // kBrightStillHoldDefault (1.5 row 20)

namespace rudra {
namespace {

using detail::load_shader;

// The Blit block of shaders/blit.vert.
struct BlitUbo {
    float clip_corr[16];
    float rect[4];
    float window[4];   // width, height, y-up, SDR white encoded
    float guides[4];   // action, title, centre, aspect
    float dither[4];   // 10 Dec 2026: x one output code (shaders/blit.frag), 0 off; y 1: scRGB, dither in sRGB codes
};
static_assert(sizeof(BlitUbo) == 32 * sizeof(float));

// The surround: neutral grey #121212, a graphic at the SDR white.
constexpr float kSurroundCode = 0x12 / 255.0f;

float code_to_linear(float c) {
    return c > 0.04045f ? std::pow((c + 0.055f) / 1.055f, 2.4f) : c / 12.92f;
}

QSurface::SurfaceType surface_for(GpuApi api) {
    switch (api) {
        case GpuApi::D3D12:
        case GpuApi::D3D11: return QSurface::Direct3DSurface;
        case GpuApi::Metal: return QSurface::MetalSurface;
        case GpuApi::Vulkan: return QSurface::VulkanSurface;
        default: return QSurface::OpenGLSurface;
    }
}

// 1.3.2 (28 Nov 2026, the macOS app tests of the v1.3.2 release run): Qt's offscreen and minimal platforms (the
// headless tests) give a window no native view: its winId is only a counter. Qt's Metal backend takes it for an NSView
// (swap chain, HDR queries), and the macOS app tests crashed in objc_msgSend at address 0x2. init() starts no Metal
// RHI for such a window: the viewer stays without a GPU there, as on a computer whose GPU did not start.
bool no_native_windows() {
    const QString platform = QGuiApplication::platformName();
    return platform == QLatin1String("offscreen") || platform == QLatin1String("minimal");
}

GpuApi resolve(GpuApi api) {
    if (api != GpuApi::Auto) return api;
#if defined(Q_OS_WIN)
#if RUDRA_QT_VULKAN
    // Optional scRGB preview for HDR desktops where Direct3D offers only SDR.
    if (qEnvironmentVariable("RUDRA_VIEW_API") == QLatin1String("vulkan")) return GpuApi::Vulkan;
#endif
    return GpuApi::D3D12;
#elif defined(Q_OS_MACOS)
    return GpuApi::Metal;
#elif RUDRA_QT_VULKAN
    return GpuApi::Vulkan;
#else
    return GpuApi::OpenGL;
#endif
}

const char* swapchain_name(QRhiSwapChain::Format f, bool display_referred) {
    switch (f) {
        case QRhiSwapChain::HDRExtendedSrgbLinear: return display_referred ? "EDR" : "scRGB";
        case QRhiSwapChain::HDR10: return "HDR10";
        case QRhiSwapChain::HDRExtendedDisplayP3Linear: return "EDR";
        default: return "SDR";
    }
}

#ifdef Q_OS_WIN
// An scRGB surface can be offered on a Windows SDR desktop. Match the
// actual monitor handle, even when adjacent screens have different DPI.
std::optional<DXGI_OUTPUT_DESC1> dxgi_output(QWindow* window) {
    const auto monitor = MonitorFromWindow(reinterpret_cast<HWND>(window->winId()), MONITOR_DEFAULTTONULL);
    if (!monitor) return std::nullopt;
    std::optional<DXGI_OUTPUT_DESC1> result;
    IDXGIFactory1* factory = nullptr;
    if (FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), reinterpret_cast<void**>(&factory)))) return result;
    IDXGIAdapter1* adapter = nullptr;
    for (UINT a = 0; !result && factory->EnumAdapters1(a, &adapter) == S_OK; ++a) {
        IDXGIOutput* output = nullptr;
        for (UINT o = 0; !result && adapter->EnumOutputs(o, &output) == S_OK; ++o) {
            IDXGIOutput6* output6 = nullptr;
            if (SUCCEEDED(output->QueryInterface(__uuidof(IDXGIOutput6), reinterpret_cast<void**>(&output6)))) {
                DXGI_OUTPUT_DESC1 d{};
                if (SUCCEEDED(output6->GetDesc1(&d)) && d.Monitor == monitor) result = d;
                output6->Release();
            }
            output->Release();
        }
        adapter->Release();
    }
    factory->Release();
    return result;
}
#endif

}  // namespace

struct ViewerWindow::Impl {
    ViewerWindow* w = nullptr;
    GpuApi api = GpuApi::OpenGL;
    bool prefer_hdr = true;

#if RUDRA_QT_VULKAN
    std::unique_ptr<QVulkanInstance> vk;
#endif
    std::unique_ptr<QOffscreenSurface> fallback;
    std::unique_ptr<QRhi> rhi;
    std::unique_ptr<QRhiSwapChain> sc;
    std::unique_ptr<QRhiRenderPassDescriptor> sc_rp;
    QRhiSwapChain::Format format = QRhiSwapChain::SDR;
    // 10 Dec 2026: shaders/blit.frag's display dither. RUDRA_VIEW_DITHER unset: on, but off in grabs (bit-exact
    // with the reference); 0: off (an A/B look); grab: on in grabs too (to check the dither in a lossless grab).
    bool display_dither = qEnvironmentVariable("RUDRA_VIEW_DITHER") != QLatin1String("0");
    bool dither_in_grabs = qEnvironmentVariable("RUDRA_VIEW_DITHER") == QLatin1String("grab");
    bool initialized = false, has_swapchain = false;

    QShader vert, composite_frag, display_frag, blit_vert, blit_frag, hold_frag;
    std::unique_ptr<QRhiSampler> nearest, trilinear, fetch, linear;
    std::unique_ptr<QRhiBuffer> composite_ubo, view_ubo, blit_ubo;

    // Frame-sized resources, rebuilt when the frame size changes.
    QSize frame_size;
    std::unique_ptr<QRhiTexture> in_a, in_b, model_t, base_t, picture, mask_t;
    std::unique_ptr<QRhiTexture> light_t;   // revision 6: the SDR as light and its clamp flags (binding 4)
    std::unique_ptr<QRhiTexture> region_t;  // RUDRA 1.1: the region overlay's weights (binding 5)
    ReconstructionRegion uploaded_region;   // what region_t holds (enabled false: nothing yet)
    RegionOverlayGate uploaded_gate;        // ... and with which gate (7 Nov 2026)
    bool region_dirty = true;
    bool light_dirty = true, light_bound = false;
    std::vector<float> light_knots;         // the anchor knots light_t was made with
    std::string light_original;             // ... and the input transform (revision 7; "" the Source picker's reading)
    std::array<SdrReading, 2> light_readings{};
    std::array<std::vector<float>, 2> wipe_light;
    int light_column = 0;
    bool light_graded = false;              // ... and the SDR as graded (1.5 Step 18)
    float light_graded_nits = 100.0f;       // ... at its white (1.5, 10 Dec 2026: 100 or 203)
    std::shared_ptr<const MaskSet> uploaded_masks;   // what mask_t holds (3.3); null for none
    bool masks_dirty = false;
    std::unique_ptr<QRhiTextureRenderTarget> model_rt, picture_rt;
    std::unique_ptr<QRhiRenderPassDescriptor> model_rp, picture_rp;
    std::unique_ptr<QRhiShaderResourceBindings> composite_srb, display_srb, blit_srb_nearest, blit_srb_trilinear;
    std::unique_ptr<QRhiGraphicsPipeline> composite_pipe, display_pipe, blit_pipe;

    // The static hold while playing (ViewerHold, shaders/hold.frag): made the
    // first time a held frame is shown, at the frame's size. Holding, the
    // composite renders into raw_t and the hold pass writes model_t and the
    // state; the state ping-pongs, hold_rt[k] writing history slot k and reading
    // slot 1 - k.
    std::unique_ptr<QRhiBuffer> hold_ubo;
    std::unique_ptr<QRhiTexture> raw_t;
    detail::HoldHistory history;
    const bool adaptive = qEnvironmentVariable("RUDRA_VIEW_HOLD") == QLatin1String("adaptive709");
    std::unique_ptr<QRhiTextureRenderTarget> raw_rt, hold_rt[2];
    std::unique_ptr<QRhiRenderPassDescriptor> raw_rp, hold_rp[2];
    std::unique_ptr<QRhiShaderResourceBindings> hold_srb[2];
    std::unique_ptr<QRhiGraphicsPipeline> raw_pipe, hold_pipe[2];
    bool adaptive_reported = false;
    bool hold_failed = false;     // the resources could not be made: frames show their own composite
    int hold_last = -1;           // the state texture the last held frame wrote; -1: none to read
    bool hold_pending = true;     // a new held frame: choose its state textures when it is composited
    int hold_write = 0;           // this frame's: the state it writes ...
    bool hold_read = false;       // ... and whether it reads the one before (false: the shot's first frame)
    long long hold_frame = -1;    // ViewerHold::frame of the frame shown

    // What is shown, kept on the host so a lost device is rebuilt from it.
    bool has_frame = false;
    bool precomposited = false;   // set_composited: model_t is uploaded, not rendered
    std::vector<float> pre_codes; // its SDR's largest code per pixel, when given (the Invented layer)
    std::optional<SdrImage> pre_sdr;   // revision 6: its SDR, when given (the Sdr source, zebras, Range)
    NetworkLinearImage precomposite;
    ViewerFrame frame;
    NetworkLinearImage baseline;
    bool deferred_baseline = false;
    CompositeParams composite;
    ViewParams view;
    ViewportState viewport;
    GuideOptions guides;
    bool upload_dirty = false, composite_dirty = false, view_dirty = true;

    // Interaction.
    bool input = true;
    bool wipe_dragging = false, flip_held_key = false, flip_held_mouse = false;
    bool panning = false;
    QPointF pan_from;
    double pan_x0 = 0, pan_y0 = 0;

    bool display_referred = false;
    std::string peak_from = "swapchain";   // swapchain, DXGI, or placeholder (unknown)

    // Revision 7 (17 Nov 2026): the display pass made again for an OpenColorIO view:
    // display.frag with RUDRA_OCIO and OpenColorIO's GLSL put in (QShaderBaker, for
    // whichever API this is), the textures that GLSL samples, and its pipeline. Made
    // when the view changes; its bindings again when the frame's textures are.
    QByteArray display_source;     // display.frag as written (resource :/rudra/src/display.frag)
    std::string ocio_id;           // the view the shader was made for; "" none
    std::string ocio_error;        // why that view could not be shown; "" it is shown
    QShader ocio_frag;
    std::vector<std::unique_ptr<QRhiTexture>> ocio_tex;
    std::vector<std::unique_ptr<QRhiSampler>> ocio_samp;
    std::vector<int> ocio_binding;
    std::unique_ptr<QRhiShaderResourceBindings> ocio_srb;
    std::unique_ptr<QRhiGraphicsPipeline> ocio_pipe;
    bool ocio_shown = false;       // the last picture went through the OCIO pipeline
    bool notify_soon = false;      // tell on_status after this frame

    std::function<void(const ViewerStatus&)> status_cb;
    std::function<void(const ViewerWindow::Hover&)> hover_cb;
    std::function<void(const QStringList&)> drop_cb;
    std::function<void(double, double)> pick_cb;
    bool pick_mode = false;
    std::function<void(double, double, double, double, bool)> paint_cb;
    std::function<void()> paint_end_cb;
    std::function<void(double)> brush_cb;
    bool paint_mode = false, painting = false;
    double paint_x = 0.0, paint_y = 0.0;
    // The frame pixel under a window position, or nullopt off the picture.
    std::optional<std::pair<double, double>> frame_pixel(const QPointF& at) const {
        const PlacedRect r = placed();
        const ViewSize f = frame_view_size();
        if (!(has_frame && r.width > 0 && r.height > 0 && at.x() >= r.left && at.y() >= r.top &&
              at.x() < r.left + r.width && at.y() < r.top + r.height))
            return std::nullopt;
        return std::pair{(at.x() - r.left) / r.width * f.width, (at.y() - r.top) / r.height * f.height};
    }
    void hover(const QPointF& at, bool alt) {
        if (!hover_cb) return;
        ViewerWindow::Hover h;
        h.window = at;
        h.alt = alt;
        const PlacedRect r = placed();
        const ViewSize f = frame_view_size();
        if (has_frame && r.width > 0 && r.height > 0 && at.x() >= r.left && at.y() >= r.top &&
            at.x() < r.left + r.width && at.y() < r.top + r.height) {
            h.x = (at.x() - r.left) / r.width * f.width;
            h.y = (at.y() - r.top) / r.height * f.height;
        }
        hover_cb(h);
    }
    std::function<void(const Grab&)> grab_cb;
    QRhiReadbackResult grab_rb;
    detail::ScopePass scopes;
    bool grab_pending = false, grab_y_up = false;
    // Small playback textures share the same source. Reuse their storage
    // instead of starting two thread groups and allocating on every draw.
    std::vector<float> proxy_base, proxy_a, proxy_b;
    void pack_proxy() {
        const auto& rgb = frame.source().buffer();
        const auto n = rgb.plane_size();
        proxy_base.resize(n * 4);
        proxy_a.resize(n * 4);
        proxy_b.resize(n * 4);
        const auto& f = frame.inputs();
        const auto* r = rgb.plane(0);
        const auto* g = rgb.plane(1);
        const auto* b = rgb.plane(2);
        const auto* dr = f.residual.plane(0);
        const auto* dg = f.residual.plane(1);
        const auto* db = f.residual.plane(2);
        const auto* shadow = f.shadow.plane(0);
        const auto* highlight = f.highlight.plane(0);
        for (std::size_t i = 0; i < n; ++i) {
            const auto j = i * 4;
            proxy_base[j] = proxy_a[j] = r[i];
            proxy_base[j+1] = proxy_a[j+1] = g[i];
            proxy_base[j+2] = proxy_a[j+2] = b[i];
            proxy_base[j+3] = std::max(std::max(r[i], g[i]), b[i]);
            proxy_a[j+3] = shadow[i];
            proxy_b[j] = dr[i];
            proxy_b[j+1] = dg[i];
            proxy_b[j+2] = db[i];
            proxy_b[j+3] = highlight[i];
        }
    }

    bool submitted_inline = false;
    long long playback_submissions = 0;
    long long updates = 0, frames = 0, begin_failures = 0;
    int last_begin = 0;

    ViewSize viewer_size() const { return {double(w->width()), double(w->height())}; }
    ViewSize frame_view_size() const {
        if (!has_frame) return {};
        if (deferred_baseline) return {double(frame.source().width()), double(frame.source().height())};
        return {double(baseline.width()), double(baseline.height())};
    }
    PlacedRect placed() const { return place(viewport, viewer_size(), frame_view_size()); }

    ViewParams effective_view() const {
        ViewParams v = view;
        v.masks = composite.masks;   // the display pass reads the composite's mask texture (3.3)
        if (flip_held_key || flip_held_mouse) v.show = ViewSource::Baseline;
        if (precomposited) v.anchor = false;   // a card has no SDR behind it to anchor to
        return v;
    }

    bool init() {
        if (api == GpuApi::Metal && no_native_windows()) return false;   // no NSView behind the window (no_native_windows)
        switch (api) {
            case GpuApi::OpenGL: {
                fallback.reset(QRhiGles2InitParams::newFallbackSurface(rhi_gl_format()));
                QRhiGles2InitParams p;
                p.format = rhi_gl_format();
                p.fallbackSurface = fallback.get();
                p.window = w;
                rhi.reset(QRhi::create(QRhi::OpenGLES2, &p));
                break;
            }
            case GpuApi::Vulkan: {
#if RUDRA_QT_VULKAN
                QRhiVulkanInitParams p;
                p.inst = w->vulkanInstance();
                p.window = w;
                rhi.reset(QRhi::create(QRhi::Vulkan, &p));
#endif
                break;
            }
            case GpuApi::D3D11: {
#ifdef Q_OS_WIN
                QRhiD3D11InitParams p;
                rhi.reset(QRhi::create(QRhi::D3D11, &p));
#endif
                break;
            }
            case GpuApi::D3D12: {
#ifdef Q_OS_WIN
                QRhiD3D12InitParams p;
                rhi.reset(QRhi::create(QRhi::D3D12, &p));
#endif
                break;
            }
            case GpuApi::Metal: {
#if QT_CONFIG(metal)
                QRhiMetalInitParams p;
                rhi.reset(QRhi::create(QRhi::Metal, &p));
#endif
                break;
            }
            case GpuApi::Auto: break;
        }
        if (!rhi) return false;
        vert = load_shader(":/rudra/shaders/fullscreen.vert.qsb");
        composite_frag = load_shader(":/rudra/shaders/composite.frag.qsb");
        display_frag = load_shader(":/rudra/shaders/display.frag.qsb");
        blit_vert = load_shader(":/rudra/shaders/blit.vert.qsb");
        blit_frag = load_shader(":/rudra/shaders/blit.frag.qsb");
        hold_frag = load_shader(adaptive ? ":/rudra/shaders/hold_adaptive.frag.qsb" : ":/rudra/shaders/hold.frag.qsb");   // optional: no hold without it
        hold_failed = !hold_frag.isValid();
        if (!vert.isValid() || !composite_frag.isValid() || !display_frag.isValid() || !blit_vert.isValid() ||
            !blit_frag.isValid())
            return false;
        fetch.reset(rhi->newSampler(QRhiSampler::Nearest, QRhiSampler::Nearest, QRhiSampler::None,
                                    QRhiSampler::ClampToEdge, QRhiSampler::ClampToEdge));
        nearest.reset(rhi->newSampler(QRhiSampler::Nearest, QRhiSampler::Nearest, QRhiSampler::None,
                                      QRhiSampler::ClampToEdge, QRhiSampler::ClampToEdge));
        trilinear.reset(rhi->newSampler(QRhiSampler::Linear, QRhiSampler::Linear, QRhiSampler::Linear,
                                        QRhiSampler::ClampToEdge, QRhiSampler::ClampToEdge));
        linear.reset(rhi->newSampler(QRhiSampler::Linear, QRhiSampler::Linear, QRhiSampler::None,
                                     QRhiSampler::ClampToEdge, QRhiSampler::ClampToEdge));
        composite_ubo.reset(rhi->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::UniformBuffer, sizeof(detail::CompositeUbo)));
        view_ubo.reset(rhi->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::UniformBuffer, sizeof(detail::ViewUbo)));
        blit_ubo.reset(rhi->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::UniformBuffer, sizeof(BlitUbo)));
        hold_ubo.reset(rhi->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::UniformBuffer, sizeof(detail::HoldUbo)));
        if (!fetch->create() || !nearest->create() || !trilinear->create() || !linear->create() || !composite_ubo->create() ||
            !view_ubo->create() || !blit_ubo->create() || !hold_ubo->create())
            return false;

        return build_output();
    }

    bool build_output() {
        sc.reset(rhi->newSwapChain());
        sc->setWindow(w);
        choose_format();
        sc_rp.reset(sc->newCompatibleRenderPassDescriptor());
        sc->setRenderPassDescriptor(sc_rp.get());
        return build_blit_pipeline();
    }

#ifdef Q_OS_WIN
    HMONITOR output_monitor = nullptr;
    HMONITOR current_monitor() const {
        return MonitorFromWindow(reinterpret_cast<HWND>(w->winId()), MONITOR_DEFAULTTONULL);
    }
#endif

    void choose_format() {
        // HDR when the display offers it: scRGB (Windows, Linux Vulkan) or
        // EDR (macOS) first, then HDR10, else SDR. The status says which.
        format = QRhiSwapChain::SDR;
        bool allow_hdr = prefer_hdr;
#ifdef Q_OS_WIN
        output_monitor = current_monitor();
        if (allow_hdr) {
            if (auto output = dxgi_output(w)) {
                allow_hdr = output->ColorSpace != DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709;
            }
        }
#endif
        if (allow_hdr)
            for (auto f : {QRhiSwapChain::HDRExtendedSrgbLinear, QRhiSwapChain::HDRExtendedDisplayP3Linear,
                           QRhiSwapChain::HDR10})
                if (sc->isFormatSupported(f)) {
                    format = f;
                    break;
                }
        sc->setFormat(format);
    }

    void update_target() {
        const QRhiSwapChainHdrInfo info = sc->hdrInfo();
        display_referred = info.luminanceBehavior == QRhiSwapChainHdrInfo::DisplayReferred;
        double nits = info.limitsType == QRhiSwapChainHdrInfo::LuminanceInNits
                          ? double(info.limits.luminanceInNits.maxLuminance)
                          : double(info.limits.colorComponentValue.maxColorComponentValue) * kDiffuseWhite.v;
        peak_from = "swapchain";
        // Qt's placeholder limits (Vulkan, OpenGL): 1 000 / 0 nits, not the display's.
        const bool placeholder = info.limitsType == QRhiSwapChainHdrInfo::LuminanceInNits &&
                                 info.limits.luminanceInNits.maxLuminance == 1000.0f &&
                                 info.limits.luminanceInNits.minLuminance == 0.0f;
        if (placeholder && format != QRhiSwapChain::SDR) {
            peak_from = "placeholder";
#ifdef Q_OS_WIN
            if (auto output = dxgi_output(w); output && output->MaxLuminance > 0.0f) {
                nits = output->MaxLuminance;
                peak_from = "DXGI";
            }
#endif
        }
#ifdef Q_OS_WIN
        // A valid-looking hdrInfo() peak can belong to the primary display.
        if (format != QRhiSwapChain::SDR && api == GpuApi::D3D12) {
            if (auto output = dxgi_output(w); output && output->MaxLuminance > 0.0f &&
                output->ColorSpace == DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020) {
                nits = output->MaxLuminance;
                peak_from = "DXGI";
            }
        }
#endif
        DisplayTarget t = DisplayTarget::sdr();
        switch (format) {
            case QRhiSwapChain::HDRExtendedSrgbLinear:
                t = display_referred ? DisplayTarget::edr(nits, Primaries::Rec709) : DisplayTarget::scrgb(nits);
                break;
            case QRhiSwapChain::HDRExtendedDisplayP3Linear: t = DisplayTarget::edr(nits, Primaries::P3D65); break;
            case QRhiSwapChain::HDR10: t = DisplayTarget::hdr10(nits); break;
            default: break;
        }
        if (t.path != view.target.path || t.peak_nits != view.target.peak_nits || t.primaries != view.target.primaries) {
            view.target = t;
            view_dirty = true;
            notify();
        }
    }

    bool build_blit_pipeline() {
        blit_pipe.reset();
        if (!picture) return true;
        blit_srb_nearest.reset(rhi->newShaderResourceBindings());
        blit_srb_nearest->setBindings({
            QRhiShaderResourceBinding::uniformBuffer(0, QRhiShaderResourceBinding::VertexStage | QRhiShaderResourceBinding::FragmentStage,
                                                     blit_ubo.get()),
            QRhiShaderResourceBinding::sampledTexture(1, QRhiShaderResourceBinding::FragmentStage, picture.get(), nearest.get()),
        });
        blit_srb_trilinear.reset(rhi->newShaderResourceBindings());
        blit_srb_trilinear->setBindings({
            QRhiShaderResourceBinding::uniformBuffer(0, QRhiShaderResourceBinding::VertexStage | QRhiShaderResourceBinding::FragmentStage,
                                                     blit_ubo.get()),
            QRhiShaderResourceBinding::sampledTexture(1, QRhiShaderResourceBinding::FragmentStage, picture.get(), trilinear.get()),
        });
        if (!blit_srb_nearest->create() || !blit_srb_trilinear->create()) return false;
        blit_pipe.reset(rhi->newGraphicsPipeline());
        blit_pipe->setTopology(QRhiGraphicsPipeline::TriangleStrip);
        blit_pipe->setShaderStages({{QRhiShaderStage::Vertex, blit_vert}, {QRhiShaderStage::Fragment, blit_frag}});
        blit_pipe->setVertexInputLayout({});
        blit_pipe->setShaderResourceBindings(blit_srb_nearest.get());
        blit_pipe->setRenderPassDescriptor(sc_rp.get());
        return blit_pipe->create();
    }

    void release_hold() {
        raw_pipe.reset();
        raw_rt.reset();
        raw_rp.reset();
        raw_t.reset();
        for (int k = 0; k < 2; ++k) {
            hold_pipe[k].reset();
            hold_srb[k].reset();
            hold_rt[k].reset();
            hold_rp[k].reset();
        }
        history.clear();
        hold_last = -1;
        hold_pending = true;
    }

    // The hold's targets at the frame's size, made on first use: three (adaptive: seven)
    // RGBA32F frames the viewer does not pay for until something plays held.
    bool ensure_hold() {
        if (hold_failed) return false;
        if (hold_pipe[0] && hold_pipe[1] && raw_pipe) return true;
        release_hold();
        auto fail = [&] {
            if (adaptive) qWarning("RUDRA viewer: adaptive hold unavailable at this size");
            release_hold();
            hold_failed = true;   // until the next frame size or device
            return false;
        };
        const QRhiTexture::Flags rt_flags = QRhiTexture::RenderTarget;
        raw_t.reset(rhi->newTexture(QRhiTexture::RGBA32F, frame_size, 1, rt_flags));
        if (!raw_t->create()) return fail();
        if (!history.create(rhi.get(), frame_size, adaptive)) return fail();
        raw_rt.reset(rhi->newTextureRenderTarget({QRhiColorAttachment(raw_t.get())}));
        raw_rp.reset(raw_rt->newCompatibleRenderPassDescriptor());
        raw_rt->setRenderPassDescriptor(raw_rp.get());
        if (!raw_rt->create()) return fail();
        raw_pipe.reset(rhi->newGraphicsPipeline());
        raw_pipe->setShaderStages({{QRhiShaderStage::Vertex, vert}, {QRhiShaderStage::Fragment, composite_frag}});
        raw_pipe->setVertexInputLayout({});
        raw_pipe->setShaderResourceBindings(composite_srb.get());
        raw_pipe->setRenderPassDescriptor(raw_rp.get());
        if (!raw_pipe->create()) return fail();
        for (int k = 0; k < 2; ++k) {
            const auto desc = history.target(k, model_t.get());
            hold_rt[k].reset(rhi->newTextureRenderTarget(desc));
            hold_rp[k].reset(hold_rt[k]->newCompatibleRenderPassDescriptor());
            hold_rt[k]->setRenderPassDescriptor(hold_rp[k].get());
            if (!hold_rt[k]->create()) return fail();
            hold_srb[k].reset(rhi->newShaderResourceBindings());
            history.bind(k, hold_srb[k].get(), hold_ubo.get(), raw_t.get(), in_a.get(), fetch.get());
            if (!hold_srb[k]->create()) return fail();
            hold_pipe[k].reset(rhi->newGraphicsPipeline());
            hold_pipe[k]->setShaderStages({{QRhiShaderStage::Vertex, vert}, {QRhiShaderStage::Fragment, hold_frag}});
            hold_pipe[k]->setVertexInputLayout({});
            history.set_blends(hold_pipe[k].get());
            hold_pipe[k]->setShaderResourceBindings(hold_srb[k].get());
            hold_pipe[k]->setRenderPassDescriptor(hold_rp[k].get());
            if (!hold_pipe[k]->create()) return fail();
        }
        return true;
    }

    bool build_frame_resources(QSize size) {
        scopes.release_frame();
        release_hold();
        hold_failed = !hold_frag.isValid();
        composite_pipe.reset();
        display_pipe.reset();
        blit_pipe.reset();
        composite_srb.reset();
        display_srb.reset();
        ocio_pipe.reset();   // its bindings name the frame's textures: made again on the next view
        ocio_srb.reset();
        model_rt.reset();
        picture_rt.reset();
        model_rp.reset();
        picture_rp.reset();
        in_a.reset(rhi->newTexture(QRhiTexture::RGBA32F, size));
        in_b.reset(rhi->newTexture(QRhiTexture::RGBA32F, size));
        mask_t.reset(rhi->newTexture(QRhiTexture::RGBA8, size));
        light_t.reset(rhi->newTexture(QRhiTexture::RGBA32F, size));
        region_t.reset(rhi->newTexture(QRhiTexture::RGBA8, size));
        region_dirty = true;
        light_dirty = true;
        light_bound = false;
        uploaded_masks.reset();
        masks_dirty = true;
        base_t.reset(rhi->newTexture(QRhiTexture::RGBA32F, size));
        model_t.reset(rhi->newTexture(QRhiTexture::RGBA32F, size, 1, QRhiTexture::RenderTarget));   // uploads too (set_composited)
        picture.reset(rhi->newTexture(QRhiTexture::RGBA16F, size, 1,
                                      QRhiTexture::RenderTarget | QRhiTexture::MipMapped |
                                          QRhiTexture::UsedWithGenerateMips));
        if (!in_a->create() || !in_b->create() || !mask_t->create() || !base_t->create() || !model_t->create() ||
            !light_t->create() || !region_t->create() || !picture->create())
            return false;
        model_rt.reset(rhi->newTextureRenderTarget({QRhiColorAttachment(model_t.get())}));
        model_rp.reset(model_rt->newCompatibleRenderPassDescriptor());
        model_rt->setRenderPassDescriptor(model_rp.get());
        picture_rt.reset(rhi->newTextureRenderTarget({QRhiColorAttachment(picture.get())}));
        picture_rp.reset(picture_rt->newCompatibleRenderPassDescriptor());
        picture_rt->setRenderPassDescriptor(picture_rp.get());
        if (!model_rt->create() || !picture_rt->create()) return false;

        composite_srb.reset(rhi->newShaderResourceBindings());
        composite_srb->setBindings({
            QRhiShaderResourceBinding::uniformBuffer(0, QRhiShaderResourceBinding::FragmentStage, composite_ubo.get()),
            QRhiShaderResourceBinding::sampledTexture(1, QRhiShaderResourceBinding::FragmentStage, in_a.get(), fetch.get()),
            QRhiShaderResourceBinding::sampledTexture(2, QRhiShaderResourceBinding::FragmentStage, in_b.get(), fetch.get()),
            QRhiShaderResourceBinding::sampledTexture(3, QRhiShaderResourceBinding::FragmentStage, mask_t.get(), linear.get()),
        });
        display_srb.reset(rhi->newShaderResourceBindings());
        display_srb->setBindings({
            QRhiShaderResourceBinding::uniformBuffer(0, QRhiShaderResourceBinding::FragmentStage, view_ubo.get()),
            QRhiShaderResourceBinding::sampledTexture(1, QRhiShaderResourceBinding::FragmentStage, model_t.get(), fetch.get()),
            QRhiShaderResourceBinding::sampledTexture(2, QRhiShaderResourceBinding::FragmentStage, base_t.get(), fetch.get()),
            QRhiShaderResourceBinding::sampledTexture(3, QRhiShaderResourceBinding::FragmentStage, mask_t.get(), fetch.get()),
            QRhiShaderResourceBinding::sampledTexture(4, QRhiShaderResourceBinding::FragmentStage, light_t.get(), fetch.get()),
            QRhiShaderResourceBinding::sampledTexture(5, QRhiShaderResourceBinding::FragmentStage, region_t.get(), fetch.get()),
        });
        if (!composite_srb->create() || !display_srb->create()) return false;
        auto pipeline = [&](const QShader& frag, QRhiShaderResourceBindings* srb, QRhiRenderPassDescriptor* rp) {
            std::unique_ptr<QRhiGraphicsPipeline> p(rhi->newGraphicsPipeline());
            p->setShaderStages({{QRhiShaderStage::Vertex, vert}, {QRhiShaderStage::Fragment, frag}});
            p->setVertexInputLayout({});
            p->setShaderResourceBindings(srb);
            p->setRenderPassDescriptor(rp);
            return p->create() ? std::move(p) : nullptr;
        };
        composite_pipe = pipeline(composite_frag, composite_srb.get(), model_rp.get());
        display_pipe = pipeline(display_frag, display_srb.get(), picture_rp.get());
        if (!composite_pipe || !display_pipe) return false;
        frame_size = size;
        return build_blit_pipeline();
    }

    // ---- revision 7: the OCIO view's pass ----
    void release_ocio() {
        ocio_pipe.reset();
        ocio_srb.reset();
        ocio_samp.clear();
        ocio_tex.clear();
        ocio_binding.clear();
        ocio_frag = QShader();
        ocio_id.clear();
    }

    bool ocio_fail(std::string why) {
        ocio_error = std::move(why);
        ocio_pipe.reset();
        ocio_srb.reset();
        qWarning("RUDRA viewer: the OCIO view cannot be shown: %s", ocio_error.c_str());
        return false;
    }

    // display.frag with the view's GLSL, baked for this API, and the view's textures
    // uploaded with `u` (the batch the display pass begins with).
    bool bake_ocio(const OcioViewTransform& t, QRhiResourceUpdateBatch* u) {
        if (display_source.isEmpty()) {
            QFile f(QStringLiteral(":/rudra/src/display.frag"));
            if (f.open(QIODevice::ReadOnly)) display_source = f.readAll();
        }
        static const QByteArray marker("// @OCIO@");
        const qsizetype at = display_source.indexOf(marker);
        if (at < 0) return ocio_fail("this build has no display shader source to make the view from");
        QByteArray code = "#define RUDRA_OCIO 1\n" + QByteArray::fromStdString(t.forward.glsl) + "\n";
        code += t.decodes ? QByteArray::fromStdString(t.decode.glsl) + "\n"
                          : QByteArray("vec4 ocioDecode(vec4 c) { return c; }\n");
        QByteArray src = display_source;
        src.replace(at, marker.size(), code);
        QShaderBaker baker;
        baker.setGeneratedShaderVariants({QShader::StandardShader});
        QList<QShaderBaker::GeneratedShader> targets;
        switch (rhi->backend()) {
            case QRhi::Vulkan: targets.append(QShaderBaker::GeneratedShader(QShader::SpirvShader, QShaderVersion(100))); break;
            case QRhi::OpenGLES2:
                targets.append(QShaderBaker::GeneratedShader(QShader::GlslShader, QShaderVersion(330)));
                targets.append(QShaderBaker::GeneratedShader(QShader::GlslShader, QShaderVersion(300, QShaderVersion::GlslEs)));
                break;
            case QRhi::D3D11:
            case QRhi::D3D12: targets.append(QShaderBaker::GeneratedShader(QShader::HlslShader, QShaderVersion(50))); break;
            case QRhi::Metal: targets.append(QShaderBaker::GeneratedShader(QShader::MslShader, QShaderVersion(12))); break;
            default: targets.append(QShaderBaker::GeneratedShader(QShader::SpirvShader, QShaderVersion(100))); break;
        }
        baker.setGeneratedShaders(targets);
        baker.setSourceString(src, QShader::FragmentStage, QStringLiteral("display.frag (OCIO view)"));
        ocio_frag = baker.bake();
        if (!ocio_frag.isValid()) return ocio_fail("its shader did not compile: " + baker.errorMessage().toStdString());
        auto add = [&](const OcioTexture& tx) {
            const bool three = tx.depth > 1;
            if (three && !rhi->isFeatureSupported(QRhi::ThreeDimensionalTextures))
                return ocio_fail("the view needs 3D textures, which this graphics API does not offer here");
            const std::size_t texels = std::size_t(tx.width) * std::size_t(tx.height) * std::size_t(tx.depth);
            if (tx.width <= 0 || tx.values.size() != texels * std::size_t(tx.channels))
                return ocio_fail("OpenColorIO handed over a texture of the wrong size (" + tx.sampler + ")");
            std::unique_ptr<QRhiTexture> tex(
                three ? rhi->newTexture(QRhiTexture::RGBA32F, tx.width, tx.height, tx.depth, 1, QRhiTexture::ThreeDimensional)
                      : rhi->newTexture(QRhiTexture::RGBA32F, QSize(tx.width, tx.height)));
            if (!tex->create()) return ocio_fail("its texture could not be made (" + tx.sampler + ")");
            std::vector<float> rgba(texels * 4, 0.0f);
            for (std::size_t i = 0; i < texels; ++i) {
                for (int k = 0; k < 3; ++k)
                    rgba[i * 4 + std::size_t(k)] = tx.channels == 1 ? (k == 0 ? tx.values[i] : 0.0f)
                                                                    : tx.values[i * 3 + std::size_t(k)];
                rgba[i * 4 + 3] = 1.0f;
            }
            if (three) {
                const std::size_t slice = std::size_t(tx.width) * std::size_t(tx.height) * 4;
                QList<QRhiTextureUploadEntry> entries;
                for (int z = 0; z < tx.depth; ++z)
                    entries.append(QRhiTextureUploadEntry(z, 0, QRhiTextureSubresourceUploadDescription(
                                                                    rgba.data() + std::size_t(z) * slice,
                                                                    quint32(slice * sizeof(float)))));
                QRhiTextureUploadDescription desc;
                desc.setEntries(entries.cbegin(), entries.cend());
                u->uploadTexture(tex.get(), desc);
            } else {
                u->uploadTexture(tex.get(), QRhiTextureUploadDescription(QRhiTextureUploadEntry(
                    0, 0, QRhiTextureSubresourceUploadDescription(rgba.data(), quint32(rgba.size() * sizeof(float))))));
            }
            const QRhiSampler::Filter f = tx.linear ? QRhiSampler::Linear : QRhiSampler::Nearest;
            std::unique_ptr<QRhiSampler> samp(rhi->newSampler(f, f, QRhiSampler::None, QRhiSampler::ClampToEdge,
                                                              QRhiSampler::ClampToEdge, QRhiSampler::ClampToEdge));
            if (!samp->create()) return ocio_fail("its sampler could not be made");
            ocio_tex.push_back(std::move(tex));
            ocio_samp.push_back(std::move(samp));
            ocio_binding.push_back(tx.binding);
            return true;
        };
        for (const OcioTexture& tx : t.forward.textures)
            if (!add(tx)) return false;
        if (t.decodes)
            for (const OcioTexture& tx : t.decode.textures)
                if (!add(tx)) return false;
        return true;
    }

    // The pipeline for the view in `ev`, made when the view changes; null: the
    // revision 6 picture (no OCIO view, or one that could not be made).
    QRhiGraphicsPipeline* ocio_pipeline(const ViewParams& ev, QRhiResourceUpdateBatch* u) {
        if (!ev.ocio) return nullptr;
        if (ev.ocio->id != ocio_id) {
            release_ocio();
            ocio_id = ev.ocio->id;   // kept on failure: the same view is not tried again every frame
            ocio_error.clear();
            if (!bake_ocio(*ev.ocio, u)) return nullptr;
        }
        if (!ocio_error.empty()) return nullptr;
        if (!ocio_pipe) {
            QList<QRhiShaderResourceBinding> b{
                QRhiShaderResourceBinding::uniformBuffer(0, QRhiShaderResourceBinding::FragmentStage, view_ubo.get()),
                QRhiShaderResourceBinding::sampledTexture(1, QRhiShaderResourceBinding::FragmentStage, model_t.get(), fetch.get()),
                QRhiShaderResourceBinding::sampledTexture(2, QRhiShaderResourceBinding::FragmentStage, base_t.get(), fetch.get()),
                QRhiShaderResourceBinding::sampledTexture(3, QRhiShaderResourceBinding::FragmentStage, mask_t.get(), fetch.get()),
                QRhiShaderResourceBinding::sampledTexture(4, QRhiShaderResourceBinding::FragmentStage, light_t.get(), fetch.get()),
                QRhiShaderResourceBinding::sampledTexture(5, QRhiShaderResourceBinding::FragmentStage, region_t.get(), fetch.get()),
            };
            for (std::size_t i = 0; i < ocio_tex.size(); ++i)
                b.append(QRhiShaderResourceBinding::sampledTexture(ocio_binding[i], QRhiShaderResourceBinding::FragmentStage,
                                                                   ocio_tex[i].get(), ocio_samp[i].get()));
            ocio_srb.reset(rhi->newShaderResourceBindings());
            ocio_srb->setBindings(b.cbegin(), b.cend());
            if (!ocio_srb->create()) {
                ocio_fail("its resource bindings could not be made");
                return nullptr;
            }
            std::unique_ptr<QRhiGraphicsPipeline> p(rhi->newGraphicsPipeline());
            p->setShaderStages({{QRhiShaderStage::Vertex, vert}, {QRhiShaderStage::Fragment, ocio_frag}});
            p->setVertexInputLayout({});
            p->setShaderResourceBindings(ocio_srb.get());
            p->setRenderPassDescriptor(picture_rp.get());
            if (!p->create()) {
                ocio_fail("its pipeline could not be made (the GPU driver refused the shader)");
                return nullptr;
            }
            ocio_pipe = std::move(p);
        }
        return ocio_pipe.get();
    }

    void resize_swapchain() {
        has_swapchain = sc->createOrResize();
        if (has_swapchain) update_target();
    }

    void release_swapchain() {
        if (has_swapchain) {
            has_swapchain = false;
            sc->destroy();
        }
    }

    // White as a graphic (the SDR white) in the swapchain's encoding.
    float graphic_white() const {
        if (view.target.path == OutputPath::SdrPqSimulation) return 1.0f;
        const float nits = float(kDiffuseWhite.v);
        return view.target.path == OutputPath::Hdr10 ? pq_oetf(nits) : nits / float(view.target.unit_nits);
    }

    // The surround as the swapchain wants it: a graphic at the SDR white.
    QColor surround() const {
        if (view.target.path == OutputPath::SdrPqSimulation) return QColor::fromRgbF(kSurroundCode, kSurroundCode, kSurroundCode);
        const float nits = float(kDiffuseWhite.v) * code_to_linear(kSurroundCode);
        const float v = view.target.path == OutputPath::Hdr10 ? pq_oetf(nits) : nits / float(view.target.unit_nits);
        return QColor::fromRgbF(v, v, v);
    }

    bool screen_dirty = false;

    void render() {
#ifdef Q_OS_WIN
        // An embedded Qt window can report screenChanged before its child
        // HWND has moved. Recheck the cheap handle at submission, and only
        // enumerate DXGI outputs when the physical destination changes.
        if (prefer_hdr) {
            const auto monitor = current_monitor();
            if (monitor && monitor != output_monitor) screen_dirty = true;
        }
#endif
        if (screen_dirty && prefer_hdr) {
            screen_dirty = false;
            // Between frames, rebuild only the output and its compatible blit
            // pipeline. The frame and temporal history stay on this device.
            release_swapchain();
            blit_pipe.reset();
            if (!build_output()) {
                recover_device();
                return;
            }
            resize_swapchain();
        }
        if (!has_swapchain) return;
        if (sc->currentPixelSize() != sc->surfacePixelSize()) resize_swapchain();
        if (!has_swapchain) return;
        ++updates;
        QRhi::FrameOpResult r = rhi->beginFrame(sc.get());
        if (r == QRhi::FrameOpSwapChainOutOfDate) {
            resize_swapchain();
            if (!has_swapchain) return;
            r = rhi->beginFrame(sc.get());
        }
        last_begin = int(r);
        if (r != QRhi::FrameOpSuccess) ++begin_failures;
        if (r == QRhi::FrameOpDeviceLost) {
            recover_device();
            return;
        }
        if (r != QRhi::FrameOpSuccess) {
            w->requestUpdate();
            return;
        }
        QRhiCommandBuffer* cb = sc->currentFrameCommandBuffer();
        QRhiResourceUpdateBatch* u = rhi->nextResourceUpdateBatch();

        // The plain model view reads only the SDR max code in baseline.a.
        // Build the exact comparison RGB on demand, even for a held B key.
        if (has_frame && deferred_baseline) {
            const auto ev = effective_view();
            if (ev.show != ViewSource::Model || ev.wipe >= 0 || ev.mode != ViewMode::Image || ev.show_changes) {
                baseline = corrected_baseline(frame.source(), frame.model.corpus_ev,
                    baseline_curve_params(frame.scalars, composite, frame.model.corpus_ev), shoulder_hue_keep_of(composite));
                deferred_baseline = false;
                if (!upload_dirty) {
                    const auto data = detail::baseline_rgba(baseline.buffer(), &frame.source());
                    u->uploadTexture(base_t.get(), QRhiTextureUploadDescription(QRhiTextureUploadEntry(
                        0, 0, QRhiTextureSubresourceUploadDescription(data.data(), quint32(data.size() * sizeof(float))))));
                }
            }
        }
        if (has_frame && upload_dirty) {
            const QSize size = deferred_baseline ? QSize(frame.source().width(), frame.source().height())
                                                 : QSize(baseline.width(), baseline.height());
            if (size != frame_size && !build_frame_resources(size)) {
                has_frame = false;
            } else {
                auto upload = [&](QRhiTexture* t, const std::vector<float>& v) {
                    u->uploadTexture(t, QRhiTextureUploadDescription(QRhiTextureUploadEntry(
                        0, 0, QRhiTextureSubresourceUploadDescription(v.data(), quint32(v.size() * sizeof(float))))));
                };
                if (!precomposited && deferred_baseline && frame.playback &&
                    frame.source().width() <= 512 && frame.source().height() <= 512) {
                    pack_proxy();
                    upload(base_t.get(), proxy_base);
                    upload(in_a.get(), proxy_a);
                    upload(in_b.get(), proxy_b);
                    composite_dirty = true;
                } else {
                    upload(base_t.get(), precomposited ? detail::baseline_rgba(baseline.buffer(), pre_codes)
                                                       : detail::baseline_rgba(deferred_baseline ? frame.source().buffer() : baseline.buffer(), &frame.source()));
                    if (precomposited) {
                        upload(model_t.get(), detail::rgba_of(precomposite.buffer()));
                        composite_dirty = false;
                    } else {
                        std::vector<float> a, b;
                        detail::interleave_inputs(frame.source(), frame.inputs(), a, b);
                        upload(in_a.get(), a);
                        upload(in_b.get(), b);
                        composite_dirty = true;
                    }
                }
                view_dirty = true;
                light_dirty = true;
                region_dirty = true;   // a new frame: its own region weights
            }
            upload_dirty = false;
        }

        const QSize px = sc->currentPixelSize();
        if (has_frame && frame_size.isValid()) {
            if (masks_dirty) {
                // The painted masks (3.3): one RGBA8 texture at the frame's size,
                // read by both passes; uploaded on a stroke, not per frame.
                const std::vector<std::uint8_t> bytes = detail::masks_rgba8(composite, frame_size.width(), frame_size.height());
                u->uploadTexture(mask_t.get(), QRhiTextureUploadDescription(QRhiTextureUploadEntry(
                    0, 0, QRhiTextureSubresourceUploadDescription(bytes.data(), quint32(bytes.size())))));
                uploaded_masks = composite.masks;
                masks_dirty = false;
                composite_dirty = true;
                view_dirty = true;
            }
            if (composite_dirty && !precomposited) {
                // Playing held (ViewerHold): the composite into raw_t, then the
                // hold pass into model_t. A new frame picks its state textures
                // once; drawing the same frame again (a slider moved) reads the
                // same state, so it re-renders the frame and does not step the hold.
                const bool holding = frame.hold.on && ensure_hold();
                if (!holding) hold_last = -1;
                if (holding && hold_pending) {
                    hold_write = hold_last < 0 ? 0 : 1 - hold_last;
                    hold_read = hold_last >= 0 && !frame.hold.reset;
                    hold_last = hold_write;
                    hold_pending = false;
                }
                const detail::CompositeUbo cu = detail::composite_ubo(frame.scalars, frame.model, composite,
                                                                     frame_size.width(), frame_size.height());
                u->updateDynamicBuffer(composite_ubo.get(), 0, sizeof(cu), &cu);
                cb->beginPass(holding ? raw_rt.get() : model_rt.get(), Qt::black, {1.0f, 0}, u);
                u = nullptr;
                cb->setGraphicsPipeline(holding ? raw_pipe.get() : composite_pipe.get());
                cb->setViewport({0, 0, float(frame_size.width()), float(frame_size.height())});
                cb->setShaderResources(composite_srb.get());
                cb->draw(3);
                cb->endPass();
                if (holding) {
                    QRhiResourceUpdateBatch* hu = rhi->nextResourceUpdateBatch();
                    // 1.5 row 20: bright still pixels as the export holds them (kBrightStillHoldDefault)
                    const detail::HoldUbo hb = detail::hold_ubo(frame.hold.strength, !hold_read, kBrightStillHoldDefault);
                    hu->updateDynamicBuffer(hold_ubo.get(), 0, sizeof(hb), &hb);
                    cb->beginPass(hold_rt[hold_write].get(), Qt::black, {1.0f, 0}, hu);
                    cb->setGraphicsPipeline(hold_pipe[hold_write].get());
                    cb->setViewport({0, 0, float(frame_size.width()), float(frame_size.height())});
                    cb->setShaderResources(hold_srb[hold_write].get());
                    if (adaptive && hold_read && !adaptive_reported) {
                        qInfo("RUDRA viewer: adaptive Rec.709 hold using history at %dx%d",
                              frame_size.width(), frame_size.height());
                        adaptive_reported = true;
                    }
                    cb->draw(3);
                    cb->endPass();
                }
                composite_dirty = false;
                view_dirty = true;
            }
            if (view_dirty) {
                if (!u) u = rhi->nextResourceUpdateBatch();
                const ViewParams ev = effective_view();
                const bool needs_light = view_needs_sdr_light(ev);
                const std::string original = ev.original ? ev.original->id : std::string();
                const bool refresh_light = light_dirty || ev.sdr_readings != light_readings ||
                                    ev.anchor_knots != light_knots || original != light_original ||
                                    ev.sdr_as_graded != light_graded || ev.sdr_graded_nits != light_graded_nits;
                const int column = ev.mixed_sdr() ? wipe_column(frame_size.width(), ev.wipe) : 0;
                if (needs_light && (refresh_light || column != light_column)) {
                    // Revision 6: made on the host by core's own function, so the
                    // pass reads what render_view reads; only when a view needs it.
                    // Revision 7: through the original's input transform when one is set.
                    const SdrImage* s = precomposited ? (pre_sdr ? &*pre_sdr : nullptr) : &frame.source();
                    light_bound = s && s->width() == frame_size.width() && s->height() == frame_size.height();
                    if (refresh_light) wipe_light = {};
                    if (light_bound && ev.mixed_sdr()) {
                        // Cache both transforms while dragging. Only upload the columns that changed sides.
                        for (int side = 0; side < 2; ++side) {
                            if (refresh_light) wipe_light[side] = sdr_reading_light(s, ev, ev.sdr_readings[side]);
                            const int x0 = side == 0 ? (refresh_light ? 0 : light_column) : column;
                            const int x1 = side == 0 ? column : (refresh_light ? s->width() : light_column);
                            if (x1 <= x0) continue;
                            const int stride = (x1 - x0) * 4;
                            std::vector<float> strip(std::size_t(stride) * s->height());
                            for (int y = 0; y < s->height(); ++y)
                                std::copy_n(wipe_light[side].data() + (y * s->width() + x0) * 4,
                                            stride, strip.data() + y * stride);
                            QRhiTextureSubresourceUploadDescription data(strip.data(), quint32(strip.size() * sizeof(float)));
                            data.setSourceSize(QSize(x1 - x0, s->height()));
                            data.setDestinationTopLeft(QPoint(x0, 0));
                            u->uploadTexture(light_t.get(), QRhiTextureUploadDescription(QRhiTextureUploadEntry(0, 0, data)));
                        }
                    } else if (light_bound) {
                        const std::vector<float> l = view_sdr_light(s, ev);
                        u->uploadTexture(light_t.get(), QRhiTextureUploadDescription(QRhiTextureUploadEntry(
                            0, 0, QRhiTextureSubresourceUploadDescription(l.data(), quint32(l.size() * sizeof(float))))));
                    }
                    light_knots = ev.anchor_knots;
                    light_original = original;
                    light_readings = ev.sdr_readings;
                    light_column = column;
                    light_graded = ev.sdr_as_graded;
                    light_graded_nits = ev.sdr_graded_nits;
                    light_dirty = false;
                }
                if (ev.region_overlay && ev.overlay_region.enabled &&
                    (region_dirty || !(ev.overlay_region == uploaded_region) || !(ev.overlay_gate == uploaded_gate))) {
                    // RUDRA 1.1: the region's weights, made on the host by core (render_view reads the same bytes).
                    const SdrImage* s = precomposited ? (pre_sdr ? &*pre_sdr : nullptr) : &frame.source();
                    const std::vector<std::uint8_t> rb =
                        region_overlay_rgba8(s, ev.overlay_region, frame_size.width(), frame_size.height(), ev.overlay_gate);
                    u->uploadTexture(region_t.get(), QRhiTextureUploadDescription(QRhiTextureUploadEntry(
                        0, 0, QRhiTextureSubresourceUploadDescription(rb.data(), quint32(rb.size())))));
                    uploaded_region = ev.overlay_region;
                    uploaded_gate = ev.overlay_gate;
                    region_dirty = false;
                }
                // Revision 7: an OCIO view runs its own pipeline; without one (or when it
                // cannot be made) the picture is revision 6's and the uniforms say so.
                const std::string error_before = ocio_error;
                QRhiGraphicsPipeline* op = ocio_pipeline(ev, u);
                ViewParams uv = ev;
                if (!op) uv.ocio.reset();
                const bool shown_before = ocio_shown;
                ocio_shown = op != nullptr;
                const detail::ViewUbo vu = detail::view_ubo(uv, frame_size.width(), needs_light && light_bound);
                u->updateDynamicBuffer(view_ubo.get(), 0, sizeof(vu), &vu);
                cb->beginPass(picture_rt.get(), Qt::black, {1.0f, 0}, u);
                u = nullptr;
                cb->setGraphicsPipeline(op ? op : display_pipe.get());
                cb->setViewport({0, 0, float(frame_size.width()), float(frame_size.height())});
                cb->setShaderResources(op ? ocio_srb.get() : display_srb.get());
                if (ocio_error != error_before || ocio_shown != shown_before) notify_soon = true;
                cb->draw(3);
                QRhiResourceUpdateBatch* mips = rhi->nextResourceUpdateBatch();
                mips->generateMips(picture.get());
                cb->endPass(mips);
                view_dirty = false;
            }
        }

        if (!u) u = rhi->nextResourceUpdateBatch();
        const double dpr = w->devicePixelRatio();
        const PlacedRect rect = placed();
        BlitUbo bu{};
        const QMatrix4x4 corr = rhi->clipSpaceCorrMatrix();
        std::memcpy(bu.clip_corr, corr.constData(), sizeof(bu.clip_corr));
        bu.rect[0] = float(rect.left * dpr);
        bu.rect[1] = float(rect.top * dpr);
        bu.rect[2] = float((rect.left + rect.width) * dpr);
        bu.rect[3] = float((rect.top + rect.height) * dpr);
        bu.window[0] = float(px.width());
        bu.window[1] = float(px.height());
        bu.window[2] = rhi->isYUpInFramebuffer() ? 1.0f : 0.0f;
        bu.window[3] = graphic_white();
        bu.guides[0] = guides.action_safe ? 1.0f : 0.0f;
        bu.guides[1] = guides.title_safe ? 1.0f : 0.0f;
        bu.guides[2] = guides.centre ? 1.0f : 0.0f;
        bu.guides[3] = float(guides.aspect);
        // 10 Dec 2026: the display dither (8-bit SDR, HDR10, and scRGB, which the desktop rounds itself), never
        // on a frame being grabbed unless RUDRA_VIEW_DITHER=grab (grabs are compared with the reference bit for bit).
        if (display_dither && (!grab_cb || dither_in_grabs)) {
            if (format == QRhiSwapChain::SDR) bu.dither[0] = 1.0f / 255.0f;
            else if (format == QRhiSwapChain::HDR10) bu.dither[0] = 1.0f / 1023.0f;
            else if (format == QRhiSwapChain::HDRExtendedSrgbLinear && view.target.path == OutputPath::ScRgb) {
                // 10 Dec 2026: Windows picks scRGB even with HDR off; the desktop then rounds it to 8-bit sRGB
                // with no dither (07V's sky in steps at -3 EV). One sRGB code, in sRGB (shaders/blit.frag).
                bu.dither[0] = 1.0f / 255.0f;
                bu.dither[1] = 1.0f;
            }
        }
        u->updateDynamicBuffer(blit_ubo.get(), 0, sizeof(bu), &bu);

        cb->beginPass(sc->currentFrameRenderTarget(), surround(), {1.0f, 0}, u);
        if (has_frame && blit_pipe) {
            cb->setGraphicsPipeline(blit_pipe.get());
            cb->setViewport({0, 0, float(px.width()), float(px.height())});
            // Pixels stay pixels from 1:1 up; below it, trilinear over the mips.
            cb->setShaderResources(rect.scale * dpr >= 1.0 - 1e-9 ? blit_srb_nearest.get() : blit_srb_trilinear.get());
            cb->draw(4);
        }
        QRhiResourceUpdateBatch* after = nullptr;
        if (grab_cb && !grab_pending) {
            grab_pending = true;
            grab_rb = {};
            grab_y_up = rhi->isYUpInFramebuffer();
            grab_rb.completed = [this] { finish_grab(); };
            after = rhi->nextResourceUpdateBatch();
            after->readBackTexture(QRhiReadbackDescription(), &grab_rb);
        }
        cb->endPass(after);
        if (has_frame && model_t) scopes.record(*rhi, cb, model_t.get(), fetch.get());
        const auto submitted = rhi->endFrame(sc.get());
        if (submitted == QRhi::FrameOpSuccess && has_frame && blit_pipe && !precomposited && frame.playback) {
            ++playback_submissions;
            frame.playback = false;
        }
        ++frames;
        // With frames in flight (D3D12, Vulkan, Metal) a readback completes
        // only when its frame slot comes round again, so a grab would report
        // an older frame, or never. Wait for it here: grabs are for tests and
        // Gate B, never the interactive path. On D3D12 even that is not
        // enough: the result is handed over at a later beginFrame (Gate B,
        // 24 Sep: every window check waited two frames that nothing asked
        // for), so while a readback is out the viewer keeps drawing.
        if (grab_pending) rhi->finish();
        if (grab_pending || scopes.pending()) w->requestUpdate();
        if (notify_soon) {   // revision 7: the OCIO view came on, went off or failed
            notify_soon = false;
            notify();
        }
    }

    void finish_grab() {
        grab_pending = false;
        auto cb = std::move(grab_cb);
        grab_cb = nullptr;
        if (!cb) return;
        Grab g;
        g.width = grab_rb.pixelSize.width();
        g.height = grab_rb.pixelSize.height();
        switch (grab_rb.format) {
            case QRhiTexture::RGBA16F: g.format = "RGBA16F"; g.bytes_per_pixel = 8; break;
            case QRhiTexture::RGB10A2: g.format = "RGB10A2"; break;
            case QRhiTexture::BGRA8: g.format = "BGRA8"; break;
            default: g.format = "RGBA8"; break;
        }
        const int row = g.height > 0 ? int(grab_rb.data.size()) / g.height : 0;
        g.bytes.resize(std::size_t(g.width) * std::size_t(g.height) * std::size_t(g.bytes_per_pixel));
        const bool y_up = grab_y_up;
        for (int y = 0; y < g.height; ++y) {
            const int src = y_up ? g.height - 1 - y : y;
            std::memcpy(g.bytes.data() + std::size_t(y) * std::size_t(g.width) * std::size_t(g.bytes_per_pixel),
                        grab_rb.data.constData() + std::size_t(src) * std::size_t(row),
                        std::size_t(g.width) * std::size_t(g.bytes_per_pixel));
        }
        cb(g);
    }

    void recover_device() {
        // Everything GPU-side goes; the host copies stay, and the next frame
        // rebuilds from them.
        release_all();
        initialized = false;
        if (init()) {
            initialized = true;
            resize_swapchain();
            if (has_frame) upload_dirty = true;
            frame_size = {};
            view_dirty = true;
        }
        w->requestUpdate();
    }

    void release_all() {
        scopes.release();
        // A readback still in flight completes while the QRhi is torn down:
        // it must not call back into a half-destroyed viewer.
        grab_rb.completed = nullptr;
        grab_cb = nullptr;
        grab_pending = false;
        release_ocio();
        blit_pipe.reset();
        release_hold();
        hold_ubo.reset();
        composite_pipe.reset();
        display_pipe.reset();
        blit_srb_nearest.reset();
        blit_srb_trilinear.reset();
        composite_srb.reset();
        display_srb.reset();
        model_rt.reset();
        picture_rt.reset();
        model_rp.reset();
        picture_rp.reset();
        in_a.reset();
        in_b.reset();
        mask_t.reset();
        light_t.reset();
        region_t.reset();
        base_t.reset();
        model_t.reset();
        picture.reset();
        composite_ubo.reset();
        view_ubo.reset();
        blit_ubo.reset();
        nearest.reset();
        trilinear.reset();
        fetch.reset();
        linear.reset();
        release_swapchain();
        sc_rp.reset();
        sc.reset();
        rhi.reset();
        frame_size = {};
    }

    void notify() {
        if (status_cb) status_cb(status());
    }

    ViewerStatus status() const {
        ViewerStatus s;
        s.backend = rhi ? rhi->backendName() : "";
        // update_target() refreshes both the transfer and the luminance limits
        // on swapchain creation, resize and monitor changes. No DXGI discovery
        // belongs on the per-frame status path.
        s.swapchain = swapchain_name(format, has_swapchain && display_referred);
        s.target = view.target;
        // In device pixels: 100 % is one frame pixel per screen pixel.
        s.zoom_percent = int(std::floor(displayed_scale(viewport, viewer_size(), frame_view_size()) *
                                        w->devicePixelRatio() * 100.0 + 0.5));
        s.peak_from = peak_from;
        s.device_pixel_ratio = w->devicePixelRatio();
        s.has_frame = has_frame;
        s.wiping = view.wipe >= 0.0;
        s.updates = updates;
        s.frames = frames;
        s.playback_submissions = playback_submissions;
        s.begin_failures = begin_failures;
        s.last_begin = last_begin;
        s.grab_waiting = bool(grab_cb);
        s.grab_pending = grab_pending;
        s.colour = ocio_shown && view.ocio ? ocio_view_text(*view.ocio) : std::string("RUDRA view");
        s.colour_error = view.ocio ? ocio_error : std::string();
        return s;
    }

    void changed_view() {
        view_dirty = true;
        w->requestUpdate();
    }
    void moved() {
        submitted_inline = false;
        notify();
        w->requestUpdate();
    }
};

ViewerWindow::ViewerWindow(GpuApi api, bool prefer_hdr) : d_(std::make_unique<Impl>()) {
    d_->w = this;
    d_->api = resolve(api);
    d_->prefer_hdr = prefer_hdr;
#ifdef Q_OS_WIN
    connect(this, &QWindow::screenChanged, this, [this](QScreen*) {
        if (d_->initialized && d_->prefer_hdr) {
            d_->screen_dirty = true;
            requestUpdate();
        }
    });
#endif
#if RUDRA_QT_VULKAN
    if (d_->api == GpuApi::Vulkan) {
        d_->vk = std::make_unique<QVulkanInstance>();
        d_->vk->setExtensions(QRhiVulkanInitParams::preferredInstanceExtensions());
        d_->vk->setApiVersion(d_->vk->supportedApiVersion());   // 0 is refused by the validation layer
        if (d_->vk->create()) setVulkanInstance(d_->vk.get());
        else d_->api = GpuApi::OpenGL;   // no Vulkan here: the fallback
    }
#else
    if (d_->api == GpuApi::Vulkan) d_->api = GpuApi::OpenGL;
#endif
    setSurfaceType(surface_for(d_->api));
#ifdef __APPLE__
    if (d_->api == GpuApi::OpenGL) setFormat(rhi_gl_format());
#endif
}

ViewerWindow::~ViewerWindow() {
    d_->release_all();
    // The platform window's Vulkan surface is destroyed with the window; the
    // instance it was made from is ours and goes with d_, so the surface goes
    // first. Without this ~QWindow destroys it against a freed instance.
    destroy();
}

void ViewerWindow::submit_playback_frame() {
    if (!d_->initialized || !isExposed() || size().isEmpty()) return;
    const auto before = d_->playback_submissions;
    d_->render();
    d_->submitted_inline = d_->playback_submissions != before;
}

void ViewerWindow::set_frame(ViewerFrame frame) {
    d_->scopes.invalidate(true);
    d_->deferred_baseline = frame.defer_baseline;
    if (!d_->deferred_baseline)
        d_->baseline = corrected_baseline(frame.source(), frame.model.corpus_ev,
            baseline_curve_params(frame.scalars, d_->composite, frame.model.corpus_ev), shoulder_hue_keep_of(d_->composite));
    // The static hold: a frame shown unheld drops the state; a new held frame
    // steps it when it is composited; the same one again does not.
    if (!frame.hold.on) {
        d_->hold_last = -1;
        d_->hold_frame = -1;
        d_->hold_pending = true;
    } else if (frame.hold.frame != d_->hold_frame || frame.hold.frame < 0) {
        d_->hold_frame = frame.hold.frame;
        d_->hold_pending = true;
    }
    const bool same_size = d_->has_frame && !d_->precomposited &&
                           d_->frame.source().width() == frame.source().width() && d_->frame.source().height() == frame.source().height();
    d_->frame = std::move(frame);
    d_->precomposited = false;
    d_->has_frame = true;
    d_->upload_dirty = true;
    // Playback refreshes its status line on its own cadence. Identical
    // dimensions leave the viewport unchanged, so avoid a second refresh.
    if (same_size && d_->frame.playback && d_->frame.defer_baseline) {
        d_->submitted_inline = false;
        requestUpdate();
    } else {
        d_->moved();
    }
}

void ViewerWindow::set_composited(NetworkLinearImage model, NetworkLinearImage baseline) {
    set_composited(std::move(model), std::move(baseline), {});
}

void ViewerWindow::set_composited(NetworkLinearImage model, NetworkLinearImage baseline, std::vector<float> sdr_max_codes) {
    d_->pre_codes = std::move(sdr_max_codes);
    d_->scopes.invalidate(true);
    d_->pre_sdr.reset();   // set_source_sdr after this gives it again
    d_->hold_last = -1;   // a card or a master: nothing held across it
    d_->hold_frame = -1;
    d_->hold_pending = true;
    d_->precomposite = std::move(model);
    d_->deferred_baseline = false;
    d_->baseline = std::move(baseline);
    d_->precomposited = true;
    d_->has_frame = true;
    d_->upload_dirty = true;
    d_->moved();
}

void ViewerWindow::set_source_sdr(SdrImage sdr) {
    d_->pre_sdr = std::move(sdr);
    d_->light_dirty = true;
    d_->region_dirty = true;
    d_->changed_view();
}

void ViewerWindow::request_scopes(ScopeCallback done, bool stream, bool parade) {
    if (!d_->has_frame) return;
    d_->submitted_inline = false;
    d_->scopes.request(std::move(done), stream, parade);
    requestUpdate();
}

void ViewerWindow::clear_frame() {
    d_->scopes.invalidate();
    d_->has_frame = false;
    d_->moved();
}

void ViewerWindow::set_composite(const CompositeParams& params) {
    d_->scopes.invalidate(true);
    // The source curve (3.1) is part of the baseline, so the baseline texture
    // the Baseline view and the Changes tint read follows it; the composite
    // shader recomputes its own from the uniforms either way.
    const bool rebase = (params.source != d_->composite.source || params.own_codes != d_->composite.own_codes ||
                         params.shoulder_hue_keep != d_->composite.shoulder_hue_keep ||
                         params.calibration != d_->composite.calibration || params.reference != d_->composite.reference) &&
                        d_->has_frame && !d_->precomposited;
    if (params.masks != d_->composite.masks && !(params.masks && d_->composite.masks && *params.masks == *d_->composite.masks))
        d_->masks_dirty = true;
    d_->composite = params;
    if (rebase) {
        d_->deferred_baseline = false;
        d_->baseline = corrected_baseline(d_->frame.source(), d_->frame.model.corpus_ev,
                                          baseline_curve_params(d_->frame.scalars, params, d_->frame.model.corpus_ev),
                                          shoulder_hue_keep_of(params));
        d_->upload_dirty = true;
    }
    d_->composite_dirty = true;
    requestUpdate();
}

void ViewerWindow::set_view(const ViewParams& params) {
    const DisplayTarget target = d_->view.target;
    d_->view = params;
    d_->view.target = target;
    d_->changed_view();
    d_->notify();
}

ViewParams ViewerWindow::view() const { return d_->view; }
const ViewportState& ViewerWindow::viewport() const { return d_->viewport; }

void ViewerWindow::set_viewport(const ViewportState& v) {
    d_->viewport = v;
    d_->moved();
}

void ViewerWindow::set_guides(const GuideOptions& g) {
    d_->submitted_inline = false;
    d_->guides = g;
    requestUpdate();
}

GuideOptions ViewerWindow::guides() const { return d_->guides; }

void ViewerWindow::zoom_fit() {
    rudra::zoom_fit(d_->viewport);
    d_->moved();
}

void ViewerWindow::zoom_actual() {
    // Actual pixels are the screen's: one frame pixel per device pixel, so a
    // 150 % display scale does not turn 1:1 into 1.5:1.
    d_->viewport = {1.0 / devicePixelRatio(), 0.0, 0.0};
    d_->moved();
}

ViewerStatus ViewerWindow::status() const { return d_->status(); }
void ViewerWindow::on_status(std::function<void(const ViewerStatus&)> cb) { d_->status_cb = std::move(cb); }

void ViewerWindow::set_input_enabled(bool on) {
    d_->input = on;
    if (!on) d_->wipe_dragging = d_->panning = d_->flip_held_key = d_->flip_held_mouse = false;
}

void ViewerWindow::grab(std::function<void(const Grab&)> done) {
    d_->grab_cb = std::move(done);
    requestUpdate();
}

void ViewerWindow::exposeEvent(QExposeEvent*) {
    if (isExposed() && !d_->initialized) {
        if (!d_->init()) return;
        d_->initialized = true;
        d_->resize_swapchain();
    }
    if (d_->initialized && isExposed() && !size().isEmpty()) d_->render();
}

bool ViewerWindow::event(QEvent* e) {
    switch (e->type()) {
        case QEvent::UpdateRequest:
            // The synchronous proxy presentation already satisfied this update.
            // Retire streaming readbacks on subsequent frames or after a stall.
            // A view-only change (such as an updated overlay) also rides
            // the next high-rate submission. Keep an explicit fallback so
            // the last change and pending readbacks survive a pause.
            if (std::exchange(d_->submitted_inline, false) && !d_->screen_dirty && !d_->upload_dirty &&
                (!d_->view_dirty || d_->deferred_baseline) && !d_->composite_dirty && !d_->grab_cb && !d_->grab_pending) {
                if (d_->scopes.pending() || d_->view_dirty)
                    QTimer::singleShot(34, this, [this, frame = d_->frames] {
                        if (frame == d_->frames && (d_->scopes.pending() || d_->view_dirty)) requestUpdate();
                    });
                break;
            }
            if (d_->initialized && isExposed()) d_->render();
            break;
        case QEvent::PlatformSurface:
            if (static_cast<QPlatformSurfaceEvent*>(e)->surfaceEventType() ==
                QPlatformSurfaceEvent::SurfaceAboutToBeDestroyed)
                d_->release_swapchain();
            break;
        case QEvent::Leave:
            if (d_->hover_cb) d_->hover_cb(Hover{});
            break;
        case QEvent::DragEnter:
        case QEvent::DragMove: {
            auto* de = static_cast<QDragMoveEvent*>(e);
            if (d_->drop_cb && de->mimeData()->hasUrls()) {
                de->acceptProposedAction();
                return true;
            }
            break;
        }
        case QEvent::Drop: {
            auto* de = static_cast<QDropEvent*>(e);
            if (!d_->drop_cb) break;
            QStringList paths;
            for (const auto& u : de->mimeData()->urls())
                if (u.isLocalFile()) paths << u.toLocalFile();
            de->acceptProposedAction();
            if (!paths.isEmpty()) d_->drop_cb(paths);
            return true;
        }
        case QEvent::Resize:
            // Fit follows the window; a zoom keeps its scale and pan.
            d_->notify();
            requestUpdate();
            break;
        default: break;
    }
    return QWindow::event(e);
}

void ViewerWindow::wheelEvent(QWheelEvent* e) {
    if (!d_->input) return;
    if (!d_->has_frame) return;
    const double notches = e->angleDelta().y() / 120.0;
    if (notches == 0.0) return;
    if (d_->paint_mode) {
        if (d_->brush_cb) d_->brush_cb(notches);
        return;
    }
    // One wheel notch is the Studio's step; a trackpad's fractions scale it.
    zoom_about(d_->viewport, d_->viewer_size(), d_->frame_view_size(), e->position().x(), e->position().y(),
               std::pow(kWheelStep, notches));
    d_->moved();
}

void ViewerWindow::mousePressEvent(QMouseEvent* e) {
    if (!d_->input) return;
    if (e->button() == Qt::MiddleButton && d_->has_frame) {
        d_->panning = true;
        d_->pan_from = e->position();
        if (!d_->viewport.scale) pan_by(d_->viewport, d_->viewer_size(), d_->frame_view_size(), 0, 0);
        d_->pan_x0 = d_->viewport.pan_x;
        d_->pan_y0 = d_->viewport.pan_y;
        return;
    }
    if (e->button() != Qt::LeftButton || !d_->has_frame) return;
    if (d_->paint_mode) {
        if (const auto px = d_->frame_pixel(e->position())) {
            d_->painting = true;
            d_->paint_x = px->first;
            d_->paint_y = px->second;
            if (d_->paint_cb) d_->paint_cb(px->first, px->second, px->first, px->second, e->modifiers() & Qt::AltModifier);
        }
        return;
    }
    if (d_->pick_mode) {
        if (const auto px = d_->frame_pixel(e->position())) {
            d_->pick_mode = false;
            setCursor(Qt::ArrowCursor);
            if (d_->pick_cb) d_->pick_cb(px->first, px->second);
        }
        return;
    }
    // While the wipe is up, left drag moves the seam; otherwise holding shows
    // the baseline. One gesture, one meaning (ui/app.js).
    if (d_->view.wipe >= 0.0) {
        d_->wipe_dragging = true;
        d_->view.wipe = wipe_at(d_->placed(), e->position().x());
        d_->changed_view();
        d_->notify();   // the session keeps the seam, so a peak or exposure change does not reset it
        return;
    }
    d_->flip_held_mouse = true;
    d_->changed_view();
}

void ViewerWindow::on_hover(std::function<void(const Hover&)> cb) { d_->hover_cb = std::move(cb); }

void ViewerWindow::set_pick_mode(bool on) {
    d_->pick_mode = on;
    setCursor(on ? Qt::CrossCursor : Qt::ArrowCursor);
}

bool ViewerWindow::pick_mode() const { return d_->pick_mode; }

void ViewerWindow::set_paint_mode(bool on) {
    d_->paint_mode = on;
    if (!on) d_->painting = false;
    setCursor(on ? Qt::CrossCursor : (d_->pick_mode ? Qt::CrossCursor : Qt::ArrowCursor));
}

bool ViewerWindow::paint_mode() const { return d_->paint_mode; }

void ViewerWindow::on_paint(std::function<void(double, double, double, double, bool)> cb) { d_->paint_cb = std::move(cb); }
void ViewerWindow::on_paint_end(std::function<void()> cb) { d_->paint_end_cb = std::move(cb); }
void ViewerWindow::on_brush_wheel(std::function<void(double)> cb) { d_->brush_cb = std::move(cb); }

void ViewerWindow::on_pick(std::function<void(double, double)> cb) { d_->pick_cb = std::move(cb); }

void ViewerWindow::on_drop(std::function<void(const QStringList&)> cb) { d_->drop_cb = std::move(cb); }

void ViewerWindow::mouseMoveEvent(QMouseEvent* e) {
    if (!d_->input) return;
    if (!d_->panning && !d_->wipe_dragging) d_->hover(e->position(), e->modifiers() & Qt::AltModifier);
    if (d_->painting) {
        // Off the picture the stroke clamps to the edge, like a brush dragged past the frame.
        const PlacedRect r = d_->placed();
        const ViewSize f = d_->frame_view_size();
        if (r.width > 0 && r.height > 0) {
            const double x = std::clamp((e->position().x() - r.left) / r.width, 0.0, 1.0) * f.width;
            const double y = std::clamp((e->position().y() - r.top) / r.height, 0.0, 1.0) * f.height;
            if (d_->paint_cb) d_->paint_cb(d_->paint_x, d_->paint_y, x, y, e->modifiers() & Qt::AltModifier);
            d_->paint_x = x;
            d_->paint_y = y;
        }
        return;
    }
    if (d_->panning) {
        d_->viewport.pan_x = d_->pan_x0 + (e->position().x() - d_->pan_from.x());
        d_->viewport.pan_y = d_->pan_y0 + (e->position().y() - d_->pan_from.y());
        d_->moved();
        return;
    }
    if (d_->wipe_dragging) {
        d_->view.wipe = wipe_at(d_->placed(), e->position().x());
        d_->changed_view();
    }
}

void ViewerWindow::mouseReleaseEvent(QMouseEvent* e) {
    if (!d_->input) return;
    if (e->button() == Qt::MiddleButton) d_->panning = false;
    if (e->button() == Qt::LeftButton && d_->painting) {
        d_->painting = false;
        if (d_->paint_end_cb) d_->paint_end_cb();
        return;
    }
    if (e->button() == Qt::LeftButton) {
        if (d_->wipe_dragging) d_->notify();   // where the seam was let go
        d_->wipe_dragging = false;
        if (d_->flip_held_mouse) {
            d_->flip_held_mouse = false;
            d_->changed_view();
        }
    }
}

void ViewerWindow::mouseDoubleClickEvent(QMouseEvent* e) {
    if (!d_->input) return;
    if (e->button() == Qt::LeftButton) zoom_fit();
}

void ViewerWindow::keyPressEvent(QKeyEvent* e) {
    if (!d_->input) return;
    switch (e->key()) {
        case Qt::Key_B:
            if (!e->isAutoRepeat()) {
                d_->flip_held_key = true;
                d_->changed_view();
            }
            return;
        case Qt::Key_W:
            d_->view.wipe = d_->view.wipe >= 0.0 ? -1.0 : 0.5;
            d_->flip_held_key = d_->flip_held_mouse = false;
            d_->changed_view();
            d_->notify();
            return;
        case Qt::Key_Left:
        case Qt::Key_Right:
            if (d_->view.wipe >= 0.0) {
                const double step = (e->modifiers() & Qt::ShiftModifier) ? 0.01 : 0.05;
                d_->view.wipe = std::clamp(d_->view.wipe + (e->key() == Qt::Key_Right ? step : -step), 0.0, 1.0);
                d_->changed_view();
                d_->notify();
                return;
            }
            break;
        case Qt::Key_Escape:
            if (d_->view.wipe >= 0.0) {
                d_->view.wipe = -1.0;
                d_->changed_view();
                d_->notify();
                return;
            }
            break;
        default: break;
    }
    QWindow::keyPressEvent(e);
}

void ViewerWindow::keyReleaseEvent(QKeyEvent* e) {
    if (!d_->input) return;
    if (e->key() == Qt::Key_B && !e->isAutoRepeat()) {
        d_->flip_held_key = false;
        d_->changed_view();
        return;
    }
    QWindow::keyReleaseEvent(e);
}

}  // namespace rudra
