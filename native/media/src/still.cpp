#include "rudra/media/still.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <limits>
#include <cstdio>
#include <vector>

#include "rudra/platform/process.hpp"

#include <opencv2/core.hpp>
#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>

#if RUDRA_MEDIA_HAVE_OPENEXR
#include <ImathBox.h>
#include <ImfChannelList.h>
#include <ImfFrameBuffer.h>
#include <ImfHeader.h>
#include <ImfInputFile.h>
#include <ImfStandardAttributes.h>
#endif

namespace rudra {
namespace {

// 1.3.3: a path as UTF-8 (std::filesystem's string() is the ANSI code page on Windows and throws for a name it cannot
// spell); for run_process and messages.
std::string utf8_of(const std::filesystem::path& p) {
    const auto u = p.u8string();
    return std::string(u.begin(), u.end());
}

std::string strip_ws(const std::string& s) {
    const auto b = s.find_first_not_of(" \t\r\n");
    if (b == std::string::npos) return {};
    return s.substr(b, s.find_last_not_of(" \t\r\n") - b + 1);
}

template <class T>
std::size_t distinct_green(const cv::Mat& m) {
    std::vector<T> g;
    g.reserve(m.total());
    const int ch = m.channels();
    const int gi = ch >= 3 ? 1 : 0;   // BGR: green is channel 1 either way
    for (int y = 0; y < m.rows; ++y) {
        const T* row = m.ptr<T>(y);
        for (int x = 0; x < m.cols; ++x) g.push_back(row[x * ch + gi]);
    }
    std::sort(g.begin(), g.end());
    return static_cast<std::size_t>(std::unique(g.begin(), g.end()) - g.begin());
}

// Every stored value on the 8-bit lattice of a 16-bit container, either
// scaled (n * 257) or shifted (n * 256): an 8-bit frame padded up.
bool padded_8bit(const cv::Mat& m) {
    const int ch = std::min(m.channels(), 3);
    for (const unsigned step : {65535u / 255u, 65536u / 256u}) {
        bool all = true;
        for (int y = 0; y < m.rows && all; ++y) {
            const std::uint16_t* row = m.ptr<std::uint16_t>(y);
            for (int x = 0; x < m.cols && all; ++x)
                for (int c = 0; c < ch; ++c)
                    if (row[x * m.channels() + c] % step) { all = false; break; }
        }
        if (all) return true;
    }
    return false;
}

}  // namespace

// OpenCV reads EXR only when asked to (OPENCV_IO_ENABLE_OPENEXR, read once, at its first EXR).
static void enable_openexr() {
    static const bool once = [] {
#ifdef _WIN32
        _putenv_s("OPENCV_IO_ENABLE_OPENEXR", "1");
#else
        setenv("OPENCV_IO_ENABLE_OPENEXR", "1", 0);
#endif
        return true;
    }();
    (void)once;
}

Result<DecodedStill> decode_sdr(std::span<const std::uint8_t> bytes, ExrInput exr_input) {
    if (bytes.empty()) return make_error(ErrorCode::ParseError, "The image file is empty.");
    // 1.3.2: an EXR frame (by its magic number) holds linear light. It is read as Rec.709 SDR, clipped at 1.0 and
    // encoded with BT.1886 (code = L^(1/2.4)): the display codes RUDRA reads. Values above 1.0 are what the SDR clipped.
    const bool exr = bytes.size() >= 4 && bytes[0] == 0x76 && bytes[1] == 0x2f && bytes[2] == 0x31 && bytes[3] == 0x01;
    if (exr) enable_openexr();
    const cv::Mat buf(1, static_cast<int>(bytes.size()), CV_8UC1, const_cast<std::uint8_t*>(bytes.data()));
    cv::Mat m;
    try {
        m = cv::imdecode(buf, cv::IMREAD_UNCHANGED);
    } catch (const cv::Exception& e) {
        return make_error(ErrorCode::ParseError, "The image could not be decoded.", e.what());
    }
    if (m.empty())
        return make_error(ErrorCode::Unsupported, exr ? "This EXR could not be read: this build's OpenCV reads no EXR."
                                                      : "This image format is not readable by this build.");
    const int depth = m.depth(), ch = m.channels();
    if (depth != CV_8U && depth != CV_16U && depth != CV_32F)
        return make_error(ErrorCode::Unsupported, "Only 8-bit, 16-bit and float images are read.");
    if (ch != 1 && ch != 3 && ch != 4)
        return make_error(ErrorCode::Unsupported, "Only grey, RGB and RGBA images are read.");

    const int h = m.rows, w = m.cols;
    DecodedStill out;
    out.source = exr ? "opencv (EXR: " + std::string(exr_input_label(exr_input)) + ", as BT.1886 codes)" : "opencv";
    PlanarBuffer rgb(3, h, w);
    // BGR(A) -> RGB planes; grey replicated.
    auto channel_of = [&](int c) { return ch == 1 ? 0 : 2 - c; };

    if (depth == CV_32F) {
        float top = -std::numeric_limits<float>::infinity();
        for (int y = 0; y < h; ++y) {
            const float* row = m.ptr<float>(y);
            for (int x = 0; x < w; ++x)
                for (int c = 0; c < std::min(ch, 3); ++c)
                    if (!std::isnan(row[x * ch + c])) top = std::max(top, row[x * ch + c]);
        }
        if (!exr && top > 1.0f + 1e-4f) {
            char msg[256];
            std::snprintf(msg, sizeof msg,
                          "float input peaks at %.3f: this is scene-linear HDR, not an SDR frame. RUDRA "
                          "reconstructs display-encoded SDR; an HDR file does not need reconstructing.",
                          double(top));
            return make_error(ErrorCode::Unsupported, msg);
        }
        for (int y = 0; y < h; ++y) {
            const float* row = m.ptr<float>(y);
            for (int x = 0; x < w; ++x) {
                float v[3] = {row[x * ch + channel_of(0)], row[x * ch + channel_of(1)], row[x * ch + channel_of(2)]};
                if (exr) exr_to_linear_rec709(exr_input, v[0], v[1], v[2]);   // 29 Nov 2026: the file's colourspace
                for (int c = 0; c < 3; ++c) rgb.at(c, y, x) = !exr ? std::clamp(v[c], 0.0f, 1.0f) : exr_code(exr_input, v[c]);
            }
        }
        out.bits = 32;
        out.distinct_codes = static_cast<int>(distinct_green<float>(m));
        if (ch == 4) {
            PlanarBuffer a(1, h, w);
            for (int y = 0; y < h; ++y) {
                const float* row = m.ptr<float>(y);
                for (int x = 0; x < w; ++x) a.at(0, y, x) = std::clamp(row[x * ch + 3], 0.0f, 1.0f);
            }
            out.alpha = std::move(a);
        }
    } else if (depth == CV_16U) {
        for (int c = 0; c < 3; ++c)
            for (int y = 0; y < h; ++y) {
                const std::uint16_t* row = m.ptr<std::uint16_t>(y);
                for (int x = 0; x < w; ++x) rgb.at(c, y, x) = float(row[x * ch + channel_of(c)]) / 65535.0f;
            }
        out.bits = padded_8bit(m) ? 8 : 16;
        out.distinct_codes = static_cast<int>(distinct_green<std::uint16_t>(m));
        if (ch == 4) {
            PlanarBuffer a(1, h, w);
            for (int y = 0; y < h; ++y) {
                const std::uint16_t* row = m.ptr<std::uint16_t>(y);
                for (int x = 0; x < w; ++x) a.at(0, y, x) = float(row[x * ch + 3]) / 65535.0f;
            }
            out.alpha = std::move(a);
        }
    } else {
        for (int c = 0; c < 3; ++c)
            for (int y = 0; y < h; ++y) {
                const std::uint8_t* row = m.ptr<std::uint8_t>(y);
                for (int x = 0; x < w; ++x) rgb.at(c, y, x) = float(row[x * ch + channel_of(c)]) / 255.0f;
            }
        out.bits = 8;
        if (ch == 4) {
            PlanarBuffer a(1, h, w);
            for (int y = 0; y < h; ++y) {
                const std::uint8_t* row = m.ptr<std::uint8_t>(y);
                for (int x = 0; x < w; ++x) a.at(0, y, x) = float(row[x * ch + 3]) / 255.0f;
            }
            out.alpha = std::move(a);
        }
        out.distinct_codes = static_cast<int>(distinct_green<std::uint8_t>(m));
    }
    out.colour = read_still_colour(bytes);
    if (out.colour.orientation != 1) {
        const Oriented o = apply_orientation(rgb.span(), 3, w, h, out.colour.orientation);
        PlanarBuffer turned(3, o.height, o.width);
        std::copy(o.data.begin(), o.data.end(), turned.span().begin());
        rgb = std::move(turned);
    }
    out.rgb = SdrImage(std::move(rgb));
    return out;
}

#if RUDRA_MEDIA_HAVE_OPENEXR
// 1.3.2 (28 Nov 2026, PR #105's Windows CI): an EXR is read with the OpenEXR library RUDRA builds with, not through
// OpenCV. OpenCV's EXR decoder is off unless OPENCV_IO_ENABLE_OPENEXR reaches it, and whether the variable set here
// reaches it depends on how that OpenCV was built: the Windows runner's refused it ("The image could not be decoded").
// Every compression; half and float both read as float. The same picture as the OpenCV path: linear Rec.709 SDR,
// clipped at 1.0, as BT.1886 codes; a grey (Y) file is replicated.
static Result<DecodedStill> decode_exr_openexr(const std::filesystem::path& path, ExrInput exr_input) {
    try {
        const std::u8string u8 = path.u8string();   // OpenEXR takes UTF-8 names, also on Windows
        Imf::InputFile file(std::string(u8.begin(), u8.end()).c_str());
        const Imath::Box2i dw = file.header().dataWindow();
        const long long w64 = static_cast<long long>(dw.max.x) - dw.min.x + 1, h64 = static_cast<long long>(dw.max.y) - dw.min.y + 1;
        if (w64 <= 0 || h64 <= 0 || w64 > 65536 || h64 > 65536)
            return make_error(ErrorCode::Unsupported, "This EXR's picture is empty or larger than 65536 pixels a side.");
        int w = static_cast<int>(w64), h = static_cast<int>(h64);
        const Imf::ChannelList& channels = file.header().channels();
        const bool rgb = channels.findChannel("R") && channels.findChannel("G") && channels.findChannel("B");
        const bool grey = !rgb && channels.findChannel("Y");
        if (!rgb && !grey) return make_error(ErrorCode::Unsupported, "Only RGB, RGBA and grey (Y) EXRs are read.");
        const bool has_alpha = channels.findChannel("A") != nullptr;
        std::size_t n = static_cast<std::size_t>(w) * static_cast<std::size_t>(h);
        std::vector<float> r(n), g(rgb ? n : 0), b(rgb ? n : 0), a(has_alpha ? n : 0);
        Imf::FrameBuffer fb;
        // OpenEXR addresses a slice by the data window's own coordinates: the base is moved back by its origin.
        const std::ptrdiff_t origin = static_cast<std::ptrdiff_t>(dw.min.x) + static_cast<std::ptrdiff_t>(dw.min.y) * w;
        auto slice = [&](const char* name, std::vector<float>& v, double fill) {
            char* base = reinterpret_cast<char*>(v.data()) - origin * static_cast<std::ptrdiff_t>(sizeof(float));
            fb.insert(name, Imf::Slice(Imf::FLOAT, base, sizeof(float), sizeof(float) * static_cast<std::size_t>(w), 1, 1, fill));
        };
        if (rgb) {
            slice("R", r, 0.0), slice("G", g, 0.0), slice("B", b, 0.0);
        } else {
            slice("Y", r, 0.0);
        }
        if (has_alpha) slice("A", a, 1.0);
        file.setFrameBuffer(fb);
        file.readPixels(dw.min.y, dw.max.y);

        // 30 Nov 2026 (Nuke renders): the picture is the display window, as Nuke's format is. A render with a
        // bounding box (a data window smaller than the format, or moved) is placed where it belongs, black around it
        // (and transparent, when the file has alpha; an RGB file gets none); overscan past the format is cropped.
        // Every frame of a sequence is then one size.
        const Imath::Box2i disp = file.header().displayWindow();
        const long long dw64 = static_cast<long long>(disp.max.x) - disp.min.x + 1,
                        dh64 = static_cast<long long>(disp.max.y) - disp.min.y + 1;
        if (dw64 > 0 && dh64 > 0 && dw64 <= 65536 && dh64 <= 65536 && !(disp == dw)) {
            const int W = static_cast<int>(dw64), H = static_cast<int>(dh64);
            const std::size_t N = static_cast<std::size_t>(W) * static_cast<std::size_t>(H);
            std::vector<float> R(N, 0.0f), G(rgb ? N : 0, 0.0f), B(rgb ? N : 0, 0.0f), A(has_alpha ? N : 0, 0.0f);
            const int y0 = std::max(dw.min.y, disp.min.y), y1 = std::min(dw.max.y, disp.max.y);
            const int x0 = std::max(dw.min.x, disp.min.x), x1 = std::min(dw.max.x, disp.max.x);
            for (int y = y0; y <= y1; ++y)
                for (int x = x0; x <= x1; ++x) {
                    const std::size_t from = static_cast<std::size_t>(y - dw.min.y) * static_cast<std::size_t>(w) +
                                             static_cast<std::size_t>(x - dw.min.x);
                    const std::size_t to = static_cast<std::size_t>(y - disp.min.y) * static_cast<std::size_t>(W) +
                                           static_cast<std::size_t>(x - disp.min.x);
                    R[to] = r[from];
                    if (rgb) G[to] = g[from], B[to] = b[from];
                    if (has_alpha) A[to] = a[from];
                }
            r.swap(R), g.swap(G), b.swap(B), a.swap(A);
            w = W, h = H, n = N;
        }

        PlanarBuffer rgb_codes(3, h, w);
        const std::vector<float>* src[3] = {&r, rgb ? &g : &r, rgb ? &b : &r};
        // 29 Nov 2026: the file's colourspace (a Read's colorspace) to linear Rec.709, then the codes RUDRA reads.
        float* dst[3] = {rgb_codes.plane(0), rgb_codes.plane(1), rgb_codes.plane(2)};
        for (std::size_t i = 0; i < n; ++i) {
            float v[3] = {(*src[0])[i], (*src[1])[i], (*src[2])[i]};
            exr_to_linear_rec709(exr_input, v[0], v[1], v[2]);
            for (int c = 0; c < 3; ++c) dst[c][i] = exr_code(exr_input, v[c]);
        }
        DecodedStill out;
        out.source = "openexr (EXR: " + std::string(exr_input_label(exr_input)) + ", as BT.1886 codes)";
        out.bits = 32;
        std::vector<float> green(src[1]->begin(), src[1]->end());
        std::sort(green.begin(), green.end());
        out.distinct_codes = static_cast<int>(std::unique(green.begin(), green.end()) - green.begin());
        if (has_alpha) {
            PlanarBuffer alpha(1, h, w);
            float* dst = alpha.plane(0);
            for (std::size_t i = 0; i < n; ++i) dst[i] = std::isfinite(a[i]) ? std::clamp(a[i], 0.0f, 1.0f) : 0.0f;
            out.alpha = std::move(alpha);
        }
        out.rgb = SdrImage(std::move(rgb_codes));
        return out;
    } catch (const std::exception& e) {
        return make_error(ErrorCode::ParseError, "This EXR could not be read.", e.what());
    }
}
#endif

// 30 Nov 2026 (Nuke and Resolve renders): DPX, which OpenCV does not read, through the bundled ffmpeg as a 16-bit
// PNG on a pipe (no file written), then read as a PNG is: 8, 10, 12 and 16-bit DPX keep their codes, as display
// values, as a TIFF's are. A log DPX (Cineon, LogC) is camera footage, already HDR: not what RUDRA reconstructs.
static Result<DecodedStill> decode_dpx_ffmpeg(const std::filesystem::path& path) {
    if (!find_executable("ffmpeg"))
        return make_error(ErrorCode::Unsupported, "DPX is read with ffmpeg, which is not on PATH (RUDRA's package has its own).");
    auto r = run_process({"ffmpeg", "-v", "error", "-nostdin", "-i", utf8_of(path), "-frames:v", "1", "-f", "image2pipe",
                          "-vcodec", "png", "-pix_fmt", "rgb48be", "-"});
    if (!r) return r.error();
    if (r->exit_code != 0 || r->out.empty()) {
        std::string e = strip_ws(r->err);
        if (const auto nl = e.find_last_of('\n'); nl != std::string::npos) e = e.substr(nl + 1);
        return make_error(ErrorCode::ParseError, "This DPX could not be read.", e.empty() ? "ffmpeg gave no picture" : e);
    }
    auto d = decode_sdr(std::span(reinterpret_cast<const std::uint8_t*>(r->out.data()), r->out.size()));
    if (d) d->source = "ffmpeg (DPX, as display values)";
    return d;
}

std::optional<ExrInput> exr_suggested_input(const std::filesystem::path& path) {
#if RUDRA_MEDIA_HAVE_OPENEXR
    try {
        const std::u8string u8 = path.u8string();
        Imf::InputFile file(std::string(u8.begin(), u8.end()).c_str());
        if (!Imf::hasChromaticities(file.header())) return std::nullopt;
        const Imf::Chromaticities& c = Imf::chromaticities(file.header());
        const float xy[8] = {c.red.x, c.red.y, c.green.x, c.green.y, c.blue.x, c.blue.y, c.white.x, c.white.y};
        return exr_input_from_chromaticities(xy);
    } catch (const std::exception&) {
        return std::nullopt;
    }
#else
    (void)path;
    return std::nullopt;
#endif
}

Result<DecodedStill> decode_sdr_file(const std::filesystem::path& path, ExrInput exr_input) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return make_error(ErrorCode::NotFound, "The image file could not be opened.", utf8_of(path));
    std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    // DPX by its magic number, big- or little-endian ("SDPX" / "XPDS").
    if (bytes.size() >= 4 && ((bytes[0] == 'S' && bytes[1] == 'D' && bytes[2] == 'P' && bytes[3] == 'X') ||
                              (bytes[0] == 'X' && bytes[1] == 'P' && bytes[2] == 'D' && bytes[3] == 'S'))) {
        auto d = decode_dpx_ffmpeg(path);
        if (!d) return make_error(d.error().code, d.error().message, utf8_of(path) + (d.error().detail.empty() ? "" : ": " + d.error().detail));
        return d;
    }
#if RUDRA_MEDIA_HAVE_OPENEXR
    if (bytes.size() >= 4 && bytes[0] == 0x76 && bytes[1] == 0x2f && bytes[2] == 0x31 && bytes[3] == 0x01) {   // EXR
        auto e = decode_exr_openexr(path, exr_input);
        if (!e) return make_error(e.error().code, e.error().message, utf8_of(path) + (e.error().detail.empty() ? "" : ": " + e.error().detail));
        return e;
    }
#endif
    auto r = decode_sdr(bytes, exr_input);
    if (!r) return make_error(r.error().code, r.error().message, utf8_of(path) + (r.error().detail.empty() ? "" : ": " + r.error().detail));
    return r;
}

}  // namespace rudra

namespace rudra {

Result<std::vector<std::uint8_t>> read_qa_codes(const std::filesystem::path& source, int width, int height) {
    try {
        const auto src = cv::imread(source.string(), cv::IMREAD_UNCHANGED);
        if (src.empty() || src.depth() != CV_8U || (src.channels() != 3 && src.channels() != 4))
            return make_error(ErrorCode::ParseError, "Expected 8-bit RGB(A) PNG: " + source.string());
        if (src.cols != width || src.rows != height)
            return make_error(ErrorCode::ParseError, "Source dimensions mismatch at " + source.string());
        std::vector<std::uint8_t> codes(src.total()*3);
        for (int y = 0; y < height; ++y) {
            const auto* row = src.ptr<std::uint8_t>(y);
            for (int x = 0; x < width; ++x)
                for (int c = 0; c < 3; ++c)
                    codes[(std::size_t(y)*width+x)*3+c] = row[std::size_t(x)*src.channels()+2-c];
        }
        return codes;
    } catch (const cv::Exception& e) {
        return make_error(ErrorCode::ParseError, "Cannot decode QA source " + source.string(), e.what());
    }
}

SdrImage fit_max_side(const SdrImage& rgb, int max_side) {
    const auto& b = rgb.buffer();
    const int h = b.height(), w = b.width();
    if (max_side <= 0 || std::max(h, w) <= max_side) return rgb;
    // int(width * ratio), as the Python truncates.
    const double ratio = double(max_side) / double(std::max(h, w));
    const int nw = std::max(1, int(double(w) * ratio)), nh = std::max(1, int(double(h) * ratio));
    cv::Mat src(h, w, CV_32FC3);
    for (int y = 0; y < h; ++y) {
        float* row = src.ptr<float>(y);
        for (int x = 0; x < w; ++x)
            for (int c = 0; c < 3; ++c) row[x * 3 + c] = b.at(c, y, x);
    }
    cv::Mat dst;
    cv::resize(src, dst, cv::Size(nw, nh), 0, 0, cv::INTER_AREA);
    PlanarBuffer out(3, nh, nw);
    for (int y = 0; y < nh; ++y) {
        const float* row = dst.ptr<float>(y);
        for (int x = 0; x < nw; ++x)
            for (int c = 0; c < 3; ++c) out.at(c, y, x) = row[x * 3 + c];
    }
    return SdrImage(std::move(out));
}

}  // namespace rudra
