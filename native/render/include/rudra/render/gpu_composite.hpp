#pragma once
// The composite on the GPU, through QRhi (Direct3D 12/11, Metal, Vulkan,
// OpenGL). The same function as rudra/core/composite.hpp, rendered offscreen
// and read back, so the viewer's pixels can be held to the C++ reference
// (NATIVE_ARCHITECTURE.md section 12, day 8; docs/composite.spec.md).
//
// Qt-free on purpose: QRhi stays inside render/src. A QGuiApplication must
// exist before create() is called.

#include <memory>
#include <string>
#include <vector>

#include "rudra/core/composite.hpp"
#include "rudra/core/fields.hpp"
#include "rudra/core/image.hpp"
#include "rudra/core/view.hpp"
#include "rudra/platform/result.hpp"

namespace rudra {

enum class GpuApi { Auto, D3D12, D3D11, Metal, Vulkan, OpenGL };
// The render target format: Fp32 for parity, Fp16 for what the viewer shows.
enum class GpuPrecision { Fp32, Fp16 };

const char* to_string(GpuApi a) noexcept;

struct GpuCompositorInfo {
    std::string backend;   // QRhi backend name
    std::string device;    // driver's device name
};

// One composite pass, timed: fields resident on the GPU, one pass into the
// viewer's RGBA16F target, median over the iterations.
struct GpuTiming {
    double gpu_ms = 0.0;         // QRhi GPU timestamps; 0 when the backend has none
    double wall_ms = 0.0;        // submit to completion, CPU clock
    bool has_gpu_timestamps = false;
};

class GpuCompositor {
public:
    // Auto: D3D12 on Windows, Metal on macOS, Vulkan (then OpenGL) elsewhere. timestamps false: the device is made
    // without GPU timestamps, as the app's viewer makes its own (7 Dec 2026, row 53: rudra-gpu-parity --no-timestamps).
    // debug_layer (9 Dec 2026, row 69): Direct3D's debug layer on D3D12 and D3D11 (needs the Graphics Tools feature
    // on Windows); ignored elsewhere. For rudra-gpu-parity --debug-layer, never the app.
    static Result<std::unique_ptr<GpuCompositor>> create(GpuApi api, bool timestamps = true, bool debug_layer = false);
    virtual ~GpuCompositor() = default;
    virtual GpuCompositorInfo info() const = 0;
    virtual bool supports(GpuPrecision p) const = 0;
    // 3 x h x w in the network convention, widened to float from Fp16.
    virtual Result<PlanarBuffer> composite(const SdrImage& sdr, const Fields& fields, const FrameScalars& scalars,
                                           const ModelConstants& model, const CompositeParams& params,
                                           GpuPrecision precision) = 0;
    virtual Result<GpuTiming> benchmark(int width, int height, int iterations) = 0;
    // A slider move as the viewer pays for it: the composite pass into RGBA32F
    // and the display pass into the RGBA16F picture, one frame, median.
    virtual Result<GpuTiming> benchmark_view(int width, int height, int iterations) = 0;
    // The display pass (docs/view.spec.md section 2) on two composite targets,
    // into an RGBA8 target read back in image order: the parity path for
    // core/view.cpp.
    // `sdr`, for the Invented layer, as core/view.cpp render_view takes it.
    virtual Result<Rgb8Image> view(const NetworkLinearImage& model, const NetworkLinearImage& baseline,
                                   const ViewParams& params, const SdrImage* sdr = nullptr) = 0;
    // The display pass for any output path (params.target), into an RGBA32F
    // or RGBA16F target: the values the swapchain would be written with.
    // The exact reduction ladder (docs/view.spec.md section 4) over a
    // composite target: peak and fp32 sum of max(R, G, B), network units.
    virtual Result<Reductions> reduce(const NetworkLinearImage& image) = 0;
    // The static hold while playing (shaders/hold.frag) over a run of frames
    // of one shot, as the viewer plays them: the first frame starts the
    // state, each later one is held with `retention` (one frame apart).
    // `hdr[i]`: frame i's composite, 3 x h x w network units; `sdr[i]` its
    // SDR. Returns the held frames, read back from RGBA32F: the parity path
    // for core ShadowSmoother::hold_pixels. `bright_still`: its
    // bright_still_hold (1.5 row 20).
    virtual Result<std::vector<PlanarBuffer>> hold_sequence(const std::vector<SdrImage>& sdr,
                                                            const std::vector<PlanarBuffer>& hdr, double retention,
                                                            bool bright_still = false, bool adaptive = false) = 0;
    virtual Result<PlanarBuffer> view_values(const NetworkLinearImage& model, const NetworkLinearImage& baseline,
                                             const ViewParams& params, GpuPrecision precision,
                                             const SdrImage* sdr = nullptr) = 0;
};

}  // namespace rudra
