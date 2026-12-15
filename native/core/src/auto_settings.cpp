#include "rudra/core/auto_settings.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <vector>

namespace rudra {

ClipShape clip_shape(const std::uint8_t* rgb8, int width, int height, int code) {
    ClipShape s;
    if (!rgb8 || width <= 0 || height <= 0) return s;
    const std::size_t n = std::size_t(width) * std::size_t(height);
    std::vector<std::uint8_t> state(n, 0);   // 0 not clipped, 1 clipped, 2 counted
    std::size_t full = 0;
    for (std::size_t i = 0; i < n; ++i) {
        const std::uint8_t* p = rgb8 + 3 * i;
        if (p[0] >= code || p[1] >= code || p[2] >= code) {
            state[i] = 1;
            ++full;
        }
    }
    std::size_t largest = 0;
    std::vector<std::size_t> stack;
    for (std::size_t i = 0; i < n; ++i) {
        if (state[i] != 1) continue;
        std::size_t size = 0;
        stack.assign(1, i);
        state[i] = 2;
        while (!stack.empty()) {
            const std::size_t k = stack.back();
            stack.pop_back();
            ++size;
            const int x = int(k % std::size_t(width)), y = int(k / std::size_t(width));
            auto visit = [&](int xx, int yy) {
                if (xx < 0 || yy < 0 || xx >= width || yy >= height) return;
                const std::size_t j = std::size_t(yy) * std::size_t(width) + std::size_t(xx);
                if (state[j] == 1) {
                    state[j] = 2;
                    stack.push_back(j);
                }
            };
            visit(x - 1, y);
            visit(x + 1, y);
            visit(x, y - 1);
            visit(x, y + 1);
        }
        largest = std::max(largest, size);
        if (size >= std::size_t(kClipShapeMinPx)) ++s.areas;
    }
    s.full_pct = 100.0 * double(full) / double(n);
    s.largest_pct = 100.0 * double(largest) / double(n);
    return s;
}

namespace {
std::string pct(double v) {
    char b[32];
    std::snprintf(b, sizeof b, v < 0.1 ? "%.3f" : v < 10 ? "%.2f" : "%.1f", v);
    return b;
}
std::string lower(std::string s) {
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
}  // namespace

AutoChoice auto_choose(const AutoInput& in) {
    AutoChoice c;
    const SourceCurveSuggestion sug = suggest_source_curve(in.movie, in.transfer, in.still_tag, in.still_profile, in.cicp_transfer);
    if (sug.hdr) {
        c.hdr_source = true;
        c.curve = in.current.value_or(sug.curve);
        c.preset = "nothing changed";
        c.reason = "Auto: this source is tagged HDR (" + (in.transfer.empty() ? std::string("PQ / HLG") : in.transfer) +
                   "), not an SDR to reconstruct; nothing was changed.";
        return c;
    }
    // The curve: the tags' suggestion; ACES, when it was chosen, is kept.
    std::string why;
    if (in.current == SourceCurve::Aces) {
        c.curve = SourceCurve::Aces;
        why = "kept: set as an ACES 2.0 grade";
    } else {
        c.curve = sug.curve;
        if (in.movie) why = in.transfer.empty() ? "the movie has no transfer tag" : "tagged " + lower(in.transfer);
        else if (!in.still_tag.empty() || !in.still_profile.empty())
            why = "profile " + (in.still_profile.empty() ? in.still_tag : in.still_profile);
        else why = "no colour tag";
        // 1.5 row 72 (9 Dec 2026; configs/experiments/row72_auto_source_softroll_1_5.json, gate passed): where the
        // tags can only say video, how the shot's highlights end chooses between the shoulder and Reinhard.
        if (sug.curve == kSuggestedVideoCurve && in.picture_rule) {
            if (in.highlights && in.highlights->frames > 0) {
                const PictureSource ps = source_from_highlights(*in.highlights);
                c.curve = ps.curve;
                c.from_picture = ps.soft;
                // The reason without its bracket: the Deliver note drops bracketed text, and brackets do not nest.
                why += "; " + ps.reason.substr(0, ps.reason.find(" ("));
            } else {
                why += "; the shot's highlights are not read yet";
            }
        }
    }
    // The route.
    std::string route_why;
    if (c.curve == SourceCurve::Aces && in.learned_ready) {
        c.route = "aces";
        route_why = "learned ACES 2.0 (an ACES 2.0 SDR, model loaded)";
    } else {
        c.route = "analytic";
        route_why = c.curve == SourceCurve::Aces ? "analytic (the learned model is not loaded)"
                                                 : "analytic (not an ACES 2.0 grade)";
    }
    // The AI fill, by its own check.
    std::string fill_why;
    if (!in.clip_measured) {
        fill_why = "AI fill off (this frame is not measured yet)";
    } else if (in.clip.full_pct <= 0.0) {
        fill_why = "AI fill off (nothing is clipped on this frame)";
    } else if (in.clip.largest_pct < kAutoAiLargestPct) {
        fill_why = "AI fill off (" + pct(in.clip.full_pct) + " % clipped in " + std::to_string(std::max(in.clip.areas, 1)) +
                   " small area(s): Fill clipped highlights rebuilds them)";
    } else if (c.route == "aces") {
        // 1.5 final (7 Dec 2026): the AI fill (v5) is checked on the analytic route; on the learned ACES 2.0 route one of
        // the ten check shots flickered past the limit (02V, 0.118 stop) and its held-out fill was further from the truth.
        fill_why = "AI fill off (the learned ACES 2.0 route; AI fill is checked on the analytic route)";
    } else if (c.from_picture) {
        // 1.5 row 72: AI fill v5 was checked with the BT.1886 shoulder only, so Auto does not pair it with Reinhard.
        fill_why = "AI fill off (Reinhard from the shot's highlights; AI fill is checked with the BT.1886 shoulder)";
    } else if (!in.ai_available) {
        fill_why = "AI fill would help (one clipped area of " + pct(in.clip.largest_pct) +
                   " % of the frame) but AI generation is off or not set up";
    } else {
        c.ai_fill = true;
        fill_why = "AI fill on (one clipped area of " + pct(in.clip.largest_pct) + " % of the frame)";
    }
    // The output: a grading master.
    c.output = in.movie || in.sequence ? "sequence" : "still";
    c.image = c.route == "aces" ? "exr16" : "exr32";
    c.preset = std::string("ACES 2065-1 EXR, ") + (c.image == "exr16" ? "half" : "float") +
               (c.output == "sequence" ? ", every frame" : ", this frame");
    const auto label = source_curve_label(c.curve);
    c.reason = "Auto: " + std::string(label) + " (" + why + ") \xc2\xb7 " + route_why + " \xc2\xb7 " + fill_why + " \xc2\xb7 " + c.preset;
    return c;
}

}  // namespace rudra
