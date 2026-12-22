#include "rudra/engine/master_job.hpp"
#include "rudra/deliver/exr.hpp"
#include "rudra/core/color.hpp"
#include <stdexcept>

namespace rudra {
namespace {
void observe_saved_frame(qa::ReportMeter& meter, const std::filesystem::path& file, int index) {
    auto image = read_exr(file);
    if (!image) throw std::runtime_error(image.error().message);
    const auto& p = image->pixels;
    if (p.channels() < 3) throw std::runtime_error("Saved master has no RGB channels");
    std::vector<float> rgb(3*p.plane_size());
    for (std::size_t i = 0; i < p.plane_size(); ++i)
        for (int c = 0; c < 3; ++c) rgb[3*i+c] = p.plane(c)[i];
    qa::ReportFrame f;
    f.number = index;
    f.width = p.width();
    f.height = p.height();
    f.rgb = rgb;
    if (image->reconstruction_mask) f.reconstructed = image->reconstruction_mask->span();
    meter.add(f);
}
}  // namespace

MasterJob::MasterJob(ModelConstants model, MasterRequest request, std::vector<std::filesystem::path> targets,
                     PrepareMasterFrame prepare)
    : model_(model), request_(std::move(request)), targets_(std::move(targets)), prepare_(std::move(prepare)) {}

MasterJob::~MasterJob() {
    cancel_ = true;
    if (thread_.joinable()) thread_.join();
}

void MasterJob::start(std::function<void(std::size_t)> on_begin, std::function<void(const MasterProgress&)> on_frame,
                      std::function<void(const MasterOutcome&)> on_done) {
    if (running_ || thread_.joinable()) return;
    running_ = true;
    thread_ = std::thread([this, on_begin = std::move(on_begin), on_frame = std::move(on_frame),
                           on_done = std::move(on_done)] {
        MasterOutcome out;
        out.total = targets_.size();
        std::optional<qa::ReportMeter> meter;
        if (measure_qa_ && !targets_.empty()) {
            try {
                qa::ReportOptions opt;
                opt.primaries = request_.container == "aces" ? "ap0" : request_.container == "acescg" ? "ap1" :
                                request_.container == "rec709" ? "rec709" : "rec2020";
                opt.unit_nits = kDiffuseWhite.v;
                opt.referred = "scene";
                opt.render_path = targets_.front().parent_path().string();
                opt.first_file = targets_.front().filename().string();
                opt.last_file = targets_.back().filename().string();
                meter.emplace(opt);
            } catch (const std::exception& e) {
                out.qa_error = make_error(ErrorCode::InvalidArgument, e.what());
            }
        }
        auto history = request_.reflection.enabled && request_.reflection.full_removal
            ? std::make_shared<ReflectionHistory>() : nullptr;
        for (std::size_t i = 0; i < targets_.size(); ++i) {
            if (cancel_) {
                out.cancelled = true;
                break;
            }
            if (on_begin) on_begin(i);
            auto frame = prepare_(i);
            if (!frame) {
                out.error = frame.error();
                break;
            }
            MasterRequest q = request_;   // this frame's provenance
            q.reflection_history = history;
            if (history && !reflection_seed_from_) q.reflection.frame = int(i);
            q.source_file = frame->source;
            q.tiled = frame->tiled;
            if (!frame->source_space.empty() && q.source_space == "rec709") q.source_space = frame->source_space;
            q.alpha = std::move(frame->alpha);
            if (reflection_seed_from_) {   // review row 55; 1.5 (10 Dec 2026): the Reflection keys' frame too
                q.reflection.seed = *reflection_seed_from_ + std::uint32_t(i);
                q.reflection.frame = int(q.reflection.seed);
            }
            auto r = publish_master(frame->sdr, frame->source_bits, frame->fields, frame->scalars, model_, q,
                                    targets_[i]);
            if (!r) {
                out.error = r.error();
                break;
            }
            ++out.completed;
            if (meter) {
                try { observe_saved_frame(*meter, r->exr, int(i)); }
                catch (const std::exception& e) {
                    out.qa_error = make_error(ErrorCode::IoError, e.what(), r->exr.string());
                    meter.reset();
                }
            }
            if (on_frame) on_frame(MasterProgress{out.completed, out.total, *r,
                                                   meter ? meter->running_light() : std::nullopt});
        }
        if (meter && !out.cancelled && !out.error && out.completed == out.total) {
            try { out.qa_report = meter->report(); }
            catch (const std::exception& e) {
                out.qa_error = make_error(ErrorCode::IoError, e.what());
            }
        }
        running_ = false;
        if (on_done) on_done(out);
    });
}

}  // namespace rudra
