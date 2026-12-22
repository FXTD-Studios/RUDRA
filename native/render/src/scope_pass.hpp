#pragma once
#include "passes.hpp"
#include "rudra/render/viewer_window.hpp"
#include <bit>
#include <cmath>
#include "rudra/core/scopes.hpp"
#include <rhi/qrhi.h>
#include <algorithm>
#include <array>
#include <functional>
#include <memory>
#include <utility>

namespace rudra::detail {

// Viewer thread only. Keep a bounded ring for backends with multiple frames in flight.
// The result object must outlive QRhi, including a device-loss teardown.
class ScopePass {
    static constexpr int columns = 230, rows = 81;
    std::unique_ptr<QRhiTexture> output_;
    std::unique_ptr<QRhiShaderResourceBindings> bindings_, resolve_bindings_, parade_bindings_;
    std::unique_ptr<QRhiComputePipeline> pipeline_, resolve_, parade_;
    std::unique_ptr<QRhiBuffer> density_;
    bool clear_ = true;
    static constexpr int side = kVectorSize, cells = side * side;
    using Callback = ViewerWindow::ScopeCallback;
    static constexpr int extra = 186;
    struct Slot {
        QRhiReadbackResult result;
        Callback callback;
        bool busy = false, stream = false, parade = false;
    };
    std::array<Slot, 3> slots_;
    bool disabled_ = false, stream_ = false, want_parade_ = false;
    Callback requested_;

    bool create(QRhi& rhi, QRhiTexture* model, QRhiSampler* sampler) {
        if (!rhi.isFeatureSupported(QRhi::Compute) ||
            !rhi.isTextureFormatSupported(QRhiTexture::RGBA8, QRhiTexture::UsedWithLoadStore)) return false;
        auto shader = load_shader(":/rudra/shaders/scopes.comp.qsb");
        auto resolve = load_shader(":/rudra/shaders/scope_density.comp.qsb");
        if (!shader.isValid() || !resolve.isValid()) return false;
        density_.reset(rhi.newBuffer(QRhiBuffer::Static, QRhiBuffer::StorageBuffer, cells * 4));
        if (!density_->create()) return false;
        clear_ = true;
        output_.reset(rhi.newTexture(QRhiTexture::RGBA8, {side, rows + side + (want_parade_ ? extra : 0)}, 1,
                                     QRhiTexture::UsedWithLoadStore | QRhiTexture::UsedAsTransferSource));
        if (!output_->create()) return false;
        using B = QRhiShaderResourceBinding;
        bindings_.reset(rhi.newShaderResourceBindings());
        bindings_->setBindings({B::sampledTexture(0, B::ComputeStage, model, sampler),
                                B::imageStore(1, B::ComputeStage, output_.get(), 0),
                                B::bufferLoadStore(2, B::ComputeStage, density_.get())});
        resolve_bindings_.reset(rhi.newShaderResourceBindings());
        resolve_bindings_->setBindings({B::imageStore(1, B::ComputeStage, output_.get(), 0),
                                        B::bufferLoadStore(2, B::ComputeStage, density_.get())});
        if (!bindings_->create() || !resolve_bindings_->create()) return false;
        pipeline_.reset(rhi.newComputePipeline());
        pipeline_->setShaderStage({QRhiShaderStage::Compute, shader});
        pipeline_->setShaderResourceBindings(bindings_.get());
        resolve_.reset(rhi.newComputePipeline());
        resolve_->setShaderStage({QRhiShaderStage::Compute, resolve});
        resolve_->setShaderResourceBindings(resolve_bindings_.get());
        if (want_parade_) {
            auto shader_pq = load_shader(":/rudra/shaders/scope_parade.comp.qsb");
            if (!shader_pq.isValid()) return false;
            parade_bindings_.reset(rhi.newShaderResourceBindings());
            parade_bindings_->setBindings({B::sampledTexture(0, B::ComputeStage, model, sampler),
                                           B::imageStore(1, B::ComputeStage, output_.get(), 0)});
            if (!parade_bindings_->create()) return false;
            parade_.reset(rhi.newComputePipeline());
            parade_->setShaderStage({QRhiShaderStage::Compute, shader_pq});
            parade_->setShaderResourceBindings(parade_bindings_.get());
            if (!parade_->create()) return false;
        }
        return pipeline_->create() && resolve_->create();
    }

    void complete(Slot& slot) {
        slot.busy = false;
        auto callback = std::exchange(slot.callback, {});
        if (!callback) return;
        if (slot.result.data.size() != side * (rows + side + (slot.parade ? extra : 0)) * 4) {
            disabled_ = true;
            return;
        }
        ScopeData data;
        auto read = [&slot](int x, int y) {
            const auto* bytes = reinterpret_cast<const unsigned char*>(slot.result.data.constData()) +
                                (y * side + x) * 4;
            return double(bytes[0] + 256 * bytes[1]);
        };
        int row = 0;
        for (auto line : {&data.lo, &data.q1, &data.mid, &data.q3, &data.hi}) {
            line->reserve(columns);
            for (int x = 0; x < columns; ++x) line->push_back(read(x, row) / 1024.0);
            ++row;
        }
        double peak = 0;
        for (; row < rows; ++row) {
            double sum = 0;
            for (int x = 0; x < columns; ++x) sum += read(x, row);
            data.histogram.push_back(sum);
            peak = std::max(peak, sum);
        }
        if (!(peak > 0)) {
            disabled_ = true;
            return;
        }
        for (auto& value : data.histogram) value /= peak;
        std::vector<std::uint32_t> counts(cells);
        const auto* pixel = reinterpret_cast<const unsigned char*>(slot.result.data.constData()) + rows * side * 4;
        for (auto& value : counts) {
            value = pixel[0] + 256u * pixel[1] + 65536u * pixel[2];
            pixel += 4;
        }
        ViewerParade parade;
        if (slot.parade) {
            auto word = [pixel](int x, int y) {
                const auto* b = pixel + (y * side + x) * 4;
                return std::uint32_t(b[0] + 256u * b[1] + 65536u * b[2] + 16777216u * b[3]);
            };
            std::uint64_t total = 0, hits = 0;
            parade.bins.resize(36000);
            for (int x = 0; x < 100; ++x) {
                for (int k = 0; k < 360; ++k) {
                    auto n = word(x + 100 * (k % 2), k / 2);
                    parade.bins[k * 100 + x] = n;
                    hits += n;
                }
                total += word(x, 180);
                parade.out_p3 += word(x, 181);
                parade.out_2020 += word(x, 182);
                parade.above_white += word(x, 183);
                parade.avg_nits += std::bit_cast<float>(word(x, 184));
                parade.peak_nits = std::max(parade.peak_nits, double(std::bit_cast<float>(word(x, 185))));
            }
            if (!total || hits != total * 3 || !std::isfinite(parade.avg_nits)) return;
            parade.out_p3 /= double(total);
            parade.out_2020 /= double(total);
            parade.above_white /= double(total);
            parade.avg_nits /= double(total);
        }
        callback(std::move(data), vector_density_rgba(counts), std::move(parade));
    }

public:
    void request(Callback cb, bool stream, bool parade) {
        want_parade_ = parade;
        requested_ = std::move(cb);
        stream_ = stream;
    }
    void invalidate(bool advance = false) {
        requested_ = {};
        for (auto& slot : slots_)
            if (!advance || !slot.stream) slot.callback = {};
    }
    void release_frame() {
        parade_.reset();
        resolve_.reset();
        pipeline_.reset();
        parade_bindings_.reset();
        resolve_bindings_.reset();
        bindings_.reset();
        density_.reset();
        output_.reset();
    }
    void release() {
        invalidate();
        for (auto& slot : slots_) {
            slot.result.completed = nullptr;
            slot.busy = false;
        }
        disabled_ = false;
        release_frame();
    }
    bool pending() const {
        return std::any_of(slots_.begin(), slots_.end(), [](const auto& s) { return s.busy; });
    }

    void record(QRhi& rhi, QRhiCommandBuffer* cb, QRhiTexture* model, QRhiSampler* sampler) {
        if (disabled_ || !requested_) return;
        auto it = std::find_if(slots_.begin(), slots_.end(), [](const auto& s) { return !s.busy; });
        if (it == slots_.end()) return;
        if (bool(parade_) != want_parade_) release_frame();
        if (!pipeline_ && !create(rhi, model, sampler)) {
            disabled_ = true;
            release_frame();
            return;
        }
        it->callback = std::exchange(requested_, {});
        it->busy = true;
        it->stream = stream_;
        it->parade = want_parade_;
        it->result.completed = [this, slot = &*it] { complete(*slot); };
        QRhiResourceUpdateBatch* initial = nullptr;
        if (clear_) {
            initial = rhi.nextResourceUpdateBatch();
            initial->uploadStaticBuffer(density_.get(), QByteArray(cells * 4, char(0)).constData());
            clear_ = false;
        }
        cb->beginComputePass(initial);
        cb->setComputePipeline(pipeline_.get());
        cb->setShaderResources(bindings_.get());
        cb->dispatch(columns, 1, 1);
        // Keep both dispatches in one compute pass. QRhi orders writes to
        // the shared storage buffer before the density read on Vulkan.
        cb->setComputePipeline(resolve_.get());
        cb->setShaderResources(resolve_bindings_.get());
        cb->dispatch(cells / 128, 1, 1);
        if (parade_) {
            cb->setComputePipeline(parade_.get());
            cb->setShaderResources(parade_bindings_.get());
            cb->dispatch(100, 1, 1);
        }
        auto* after = rhi.nextResourceUpdateBatch();
        after->readBackTexture(QRhiReadbackDescription(output_.get()), &it->result);
        cb->endComputePass(after);
    }
};

} // namespace rudra::detail
