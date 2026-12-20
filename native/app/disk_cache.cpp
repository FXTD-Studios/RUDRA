// The playback disk cache (1.5, 4 Dec 2026): disk_cache.hpp says what and why.
#include "disk_cache.hpp"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QMetaObject>
#include <QSaveFile>
#include <QSettings>
#include <QStandardPaths>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

#if defined(__x86_64__) || defined(_M_X64)
#include <immintrin.h>
#define RUDRA_F16C_X86 1
#if defined(_MSC_VER)
#include <intrin.h>
#endif
#endif

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#elif defined(__APPLE__)
#include <sys/sysctl.h>
#include <sys/types.h>
#else
#include <unistd.h>
#endif

namespace rudra::app {

// ---- half floats -----------------------------------------------------------------------------------------------

namespace {

constexpr float kNits = 10000.0f;   // the viewer's 1.0 in nits: linear light is stored in nits

std::uint16_t float_to_half(float f) {
    std::uint32_t x;
    std::memcpy(&x, &f, 4);
    const std::uint32_t sign = (x >> 16) & 0x8000u;
    std::uint32_t mant = x & 0x007fffffu;
    const int exp = int((x >> 23) & 0xffu);
    if (exp == 0xff) return std::uint16_t(sign | 0x7c00u | (mant ? 0x200u : 0u));   // inf, nan
    int e = exp - 127 + 15;
    if (e >= 0x1f) return std::uint16_t(sign | 0x7c00u);                             // too big: inf
    if (e <= 0) {                                                                      // denormal or zero
        if (e < -10) return std::uint16_t(sign);
        mant |= 0x00800000u;
        const int shift = 14 - e;
        std::uint32_t h = mant >> shift;
        const std::uint32_t rem = mant & ((1u << shift) - 1u), half = 1u << (shift - 1);
        if (rem > half || (rem == half && (h & 1u))) ++h;
        return std::uint16_t(sign | h);
    }
    std::uint32_t h = sign | (std::uint32_t(e) << 10) | (mant >> 13);
    const std::uint32_t rem = mant & 0x1fffu;
    if (rem > 0x1000u || (rem == 0x1000u && (h & 1u))) ++h;   // round to nearest even (may carry into the exponent)
    return std::uint16_t(h);
}

float half_to_float_slow(std::uint16_t h) {
    const std::uint32_t sign = std::uint32_t(h & 0x8000u) << 16;
    std::uint32_t exp = (h >> 10) & 0x1fu, mant = h & 0x3ffu, x;
    if (exp == 0) {
        if (mant == 0) x = sign;
        else {   // denormal: normalise
            int e = -1;
            do {
                ++e;
                mant <<= 1;
            } while (!(mant & 0x400u));
            x = sign | (std::uint32_t(127 - 15 - e) << 23) | ((mant & 0x3ffu) << 13);
        }
    } else if (exp == 0x1f) {
        x = sign | 0x7f800000u | (mant << 13);
    } else {
        x = sign | ((exp + 127 - 15) << 23) | (mant << 13);
    }
    float f;
    std::memcpy(&f, &x, 4);
    return f;
}

const float* half_table() {
    static const std::vector<float> t = [] {
        std::vector<float> v(65536);
        for (std::uint32_t i = 0; i < 65536; ++i) v[i] = half_to_float_slow(std::uint16_t(i));
        return v;
    }();
    return t.data();
}

#ifdef RUDRA_F16C_X86
bool cpu_has_f16c() {
    static const bool has = [] {
#if defined(_MSC_VER)
        int r[4];
        __cpuid(r, 1);
        return (r[2] & (1 << 29)) != 0 && (r[2] & (1 << 28)) != 0;   // F16C and AVX
#else
        __builtin_cpu_init();
        return __builtin_cpu_supports("f16c") && __builtin_cpu_supports("avx");
#endif
    }();
    return has;
}
#if defined(__GNUC__) || defined(__clang__)
#define RUDRA_F16C_FN __attribute__((target("avx,f16c")))
#else
#define RUDRA_F16C_FN
#endif
RUDRA_F16C_FN void to_halves_f16c(const float* in, std::uint16_t* out, std::size_t n, float scale) {
    std::size_t i = 0;
    const __m256 k = _mm256_set1_ps(scale);
    for (; i + 8 <= n; i += 8)
        _mm_storeu_si128(reinterpret_cast<__m128i*>(out + i),
                         _mm256_cvtps_ph(_mm256_mul_ps(_mm256_loadu_ps(in + i), k), _MM_FROUND_TO_NEAREST_INT));
    for (; i < n; ++i) out[i] = float_to_half(in[i] * scale);
}
RUDRA_F16C_FN void to_floats_f16c(const std::uint16_t* in, float* out, std::size_t n, float scale) {
    std::size_t i = 0;
    const __m256 k = _mm256_set1_ps(scale);
    for (; i + 8 <= n; i += 8)
        _mm256_storeu_ps(out + i, _mm256_mul_ps(_mm256_cvtph_ps(_mm_loadu_si128(reinterpret_cast<const __m128i*>(in + i))), k));
    const float* t = half_table();
    for (; i < n; ++i) out[i] = t[in[i]] * scale;
}
#endif

struct Header {
    char magic[4];
    std::uint32_t version;
    std::int32_t width, height;
    std::uint32_t flags;   // 1 base, 2 sdr, 4 codes
    std::uint32_t reserved[3];
};
static_assert(sizeof(Header) == 32);
constexpr std::uint32_t kVersion = 1, kBase = 1, kSdr = 2, kCodes = 4;

}  // namespace

void floats_to_halves(const float* in, std::uint16_t* out, std::size_t n, float scale) {
#ifdef RUDRA_F16C_X86
    if (cpu_has_f16c()) return to_halves_f16c(in, out, n, scale);
#endif
    for (std::size_t i = 0; i < n; ++i) out[i] = float_to_half(in[i] * scale);
}

void halves_to_floats(const std::uint16_t* in, float* out, std::size_t n, float scale) {
#ifdef RUDRA_F16C_X86
    if (cpu_has_f16c()) return to_floats_f16c(in, out, n, scale);
#endif
    const float* t = half_table();
    for (std::size_t i = 0; i < n; ++i) out[i] = t[in[i]] * scale;
}

// ---- memory -----------------------------------------------------------------------------------------------------

std::uint64_t physical_memory_bytes() {
#if defined(_WIN32)
    MEMORYSTATUSEX m{};
    m.dwLength = sizeof(m);
    return GlobalMemoryStatusEx(&m) ? std::uint64_t(m.ullTotalPhys) : 0;
#elif defined(__APPLE__)
    std::uint64_t v = 0;
    std::size_t len = sizeof(v);
    int mib[2] = {CTL_HW, HW_MEMSIZE};
    return sysctl(mib, 2, &v, &len, nullptr, 0) == 0 ? v : 0;
#else
    const long pages = sysconf(_SC_PHYS_PAGES), page = sysconf(_SC_PAGE_SIZE);
    return pages > 0 && page > 0 ? std::uint64_t(pages) * std::uint64_t(page) : 0;
#endif
}

std::uint64_t ram_cache_budget_bytes() {
    QSettings st;
    const int mb = st.value("aces/playCacheMB", 0).toInt();   // 0 or unset: from the machine
    if (mb > 0) return std::uint64_t(mb) * 1024 * 1024;
    const std::uint64_t gb = 1024ull * 1024 * 1024, phys = physical_memory_bytes();
    if (phys == 0) return 2 * gb;
    return std::clamp<std::uint64_t>(phys / 4, 2 * gb, 32 * gb);
}

// ---- the cache --------------------------------------------------------------------------------------------------

DiskFrameCache& DiskFrameCache::instance() {
    static DiskFrameCache c;
    return c;
}

DiskFrameCache::DiskFrameCache() {
    writer_ = std::thread([this] { writer_loop(); });
    // Readers: enough to keep an NVMe busy and convert in parallel, not so many they fight the model.
    const int n = std::clamp(int(std::thread::hardware_concurrency()) / 4, 2, 4);
    for (int i = 0; i < n; ++i) readers_.emplace_back([this] { reader_loop(); });
}

DiskFrameCache::~DiskFrameCache() {
    alive_->store(false);
    {
        std::lock_guard lk(mu_);
        stop_ = true;
        reads_.clear();
    }
    wcv_.notify_all();
    rcv_.notify_all();
    idle_cv_.notify_all();
    if (writer_.joinable()) writer_.join();
    for (auto& t : readers_)
        if (t.joinable()) t.join();
}

bool DiskFrameCache::enabled() const { return QSettings().value("cache/diskOn", true).toBool(); }

QString DiskFrameCache::root() const {
    const QString d = QSettings().value("cache/diskDir").toString();
    if (!d.isEmpty()) return d;
    if (const QString env = qEnvironmentVariable("RUDRA_FRAME_CACHE"); !env.isEmpty()) return env;   // tests, a render farm
    return QDir(QStandardPaths::writableLocation(QStandardPaths::CacheLocation)).filePath(QStringLiteral("frames"));
}

std::uint64_t DiskFrameCache::limit_bytes() const {
    if (const int mb = QSettings().value("cache/diskMB", 0).toInt(); mb > 0) return std::uint64_t(mb) * 1024 * 1024;   // tests
    return std::uint64_t(std::max(1, QSettings().value("cache/diskGB", 64).toInt())) * 1024ull * 1024 * 1024;
}

void DiskFrameCache::set_root(const QString& dir) {
    flush();
    QSettings().setValue("cache/diskDir", dir);
    std::lock_guard lk(mu_);
    present_.clear();
    used_known_ = false;
}

void DiskFrameCache::set_limit_gb(int gb) {
    QSettings().setValue("cache/diskGB", std::max(1, gb));
    std::lock_guard lk(mu_);
    trim();
}

void DiskFrameCache::set_enabled(bool on) { QSettings().setValue("cache/diskOn", on); }

QString DiskFrameCache::shot_id(const QString& key, const QString& source) {
    const QFileInfo fi(source);
    const QString what = key + "|" + fi.absoluteFilePath() + "|" + QString::number(fi.size()) + "|" +
                         QString::number(fi.lastModified().toMSecsSinceEpoch());
    return QString::fromLatin1(QCryptographicHash::hash(what.toUtf8(), QCryptographicHash::Sha1).toHex().left(24));
}

QString DiskFrameCache::path_of(const QString& id, int index) const {
    return root() + "/" + id + "/" + QStringLiteral("f%1.rfc").arg(index, 6, 10, QLatin1Char('0'));
}

void DiskFrameCache::scan(const QString& id) {   // under mu_
    if (present_.count(id)) return;
    std::vector<char> p;
    const QDir d(root() + "/" + id);
    for (const QString& f : d.entryList({QStringLiteral("f*.rfc")}, QDir::Files)) {
        bool ok = false;
        const int i = f.mid(1, 6).toInt(&ok);
        if (!ok || i < 0) continue;
        if (int(p.size()) <= i) p.resize(std::size_t(i) + 1, 0);
        p[std::size_t(i)] = 1;
    }
    present_[id] = std::move(p);
    if (d.exists()) {   // used now: the trim keeps it longest
        QFile stamp(d.filePath(QStringLiteral(".used")));
        if (stamp.open(QIODevice::WriteOnly | QIODevice::Truncate)) stamp.write(QByteArray::number(QDateTime::currentMSecsSinceEpoch()));
    }
}

bool DiskFrameCache::has(const QString& id, int index) {
    if (index < 0 || id.isEmpty()) return false;
    std::lock_guard lk(mu_);
    scan(id);
    const auto& p = present_[id];
    return index < int(p.size()) && p[std::size_t(index)];
}

int DiskFrameCache::count(const QString& id, int frames) {
    if (id.isEmpty()) return 0;
    std::lock_guard lk(mu_);
    scan(id);
    const auto& p = present_[id];
    int n = 0;
    for (int i = 0; i < std::min(frames, int(p.size())); ++i) n += p[std::size_t(i)];
    return n;
}

void DiskFrameCache::put(const QString& id, int index, const CachedFrame& f) {
    if (id.isEmpty() || index < 0 || !f.model || !enabled()) return;
    {
        std::lock_guard lk(mu_);
        scan(id);
        auto& p = present_[id];
        if (index < int(p.size()) && p[std::size_t(index)]) return;   // there already
        if (int(p.size()) <= index) p.resize(std::size_t(index) + 1, 0);
        p[std::size_t(index)] = 1;   // has() is true while it is written: it is read after the write (one queue)
        if (writes_.size() > 64) {   // the disk is behind: drop this one rather than grow without end
            p[std::size_t(index)] = 0;
            return;
        }
        writes_.push_back({id, index, f});
        unwritten_.insert({id, index});
    }
    wcv_.notify_one();
}

void DiskFrameCache::writer_loop() {
    for (;;) {
        Write w;
        {
            std::unique_lock lk(mu_);
            wcv_.wait(lk, [this] { return stop_ || !writes_.empty(); });
            if (writes_.empty()) return;   // stopping, all written
            w = std::move(writes_.front());
            writes_.pop_front();
            ++writing_;
        }
        const int W = w.f.model->width(), H = w.f.model->height();
        const std::size_t px = std::size_t(W) * std::size_t(H);
        const bool base = w.f.base && w.f.base->width() == W && w.f.base->height() == H;
        const bool sdr = w.f.sdr && w.f.sdr->width() == W && w.f.sdr->height() == H;
        const bool codes = w.f.codes.size() == px;
        const std::size_t planes = 3 + (base ? 3 : 0) + (sdr ? 3 : 0) + (codes ? 1 : 0);
        std::vector<std::uint16_t> data(planes * px);
        std::size_t at = 0;
        auto put_planes = [&](const PlanarBuffer& b, int channels, float scale) {
            for (int c = 0; c < channels; ++c) {
                floats_to_halves(b.plane(c), data.data() + at, px, scale);
                at += px;
            }
        };
        const float ls = w.f.linear_scale > 0 ? w.f.linear_scale : kNits;
        put_planes(w.f.model->buffer(), 3, ls);
        if (base) put_planes(w.f.base->buffer(), 3, ls);
        if (sdr) put_planes(w.f.sdr->buffer(), 3, 1.0f);
        if (codes) {
            floats_to_halves(w.f.codes.data(), data.data() + at, px);
            at += px;
        }
        Header h{};
        std::memcpy(h.magic, "RDFC", 4);
        h.version = kVersion;
        h.width = W;
        h.height = H;
        h.flags = (base ? kBase : 0) | (sdr ? kSdr : 0) | (codes ? kCodes : 0);
        std::memcpy(&h.reserved[0], &ls, 4);
        const QString path = path_of(w.id, w.index);
        QDir().mkpath(QFileInfo(path).absolutePath());
        if (!w.f.meta.isEmpty()) {   // the answer first: a frame on disk always has its own
            QSaveFile mf(QString(path).replace(QStringLiteral(".rfc"), QStringLiteral(".json")));
            if (mf.open(QIODevice::WriteOnly)) {
                mf.write(w.f.meta);
                mf.commit();
            }
        }
        QSaveFile out(path);   // a temporary name, renamed when whole
        bool ok = out.open(QIODevice::WriteOnly);
        ok = ok && out.write(reinterpret_cast<const char*>(&h), sizeof(h)) == qint64(sizeof(h));
        ok = ok && out.write(reinterpret_cast<const char*>(data.data()), qint64(data.size() * 2)) == qint64(data.size() * 2);
        ok = ok && out.commit();
        std::lock_guard lk(mu_);
        --writing_;
        unwritten_.erase({w.id, w.index});
        if (!ok) {   // full disk, no folder: not there after all
            auto& p = present_[w.id];
            if (w.index < int(p.size())) p[std::size_t(w.index)] = 0;
        } else if (used_known_) {
            used_ += sizeof(h) + data.size() * 2;
            if (used_ > limit_bytes()) trim();
        }
        idle_cv_.notify_all();
    }
}

std::optional<CachedFrame> DiskFrameCache::read(const QString& id, int index) const {
    QFile in(path_of(id, index));
    if (!in.open(QIODevice::ReadOnly | QIODevice::Unbuffered)) return std::nullopt;   // straight into our buffer
    Header h{};
    if (in.read(reinterpret_cast<char*>(&h), sizeof(h)) != qint64(sizeof(h)) || std::memcmp(h.magic, "RDFC", 4) != 0 ||
        h.version != kVersion || h.width <= 0 || h.height <= 0 || h.width > 16384 || h.height > 16384)
        return std::nullopt;
    const std::size_t px = std::size_t(h.width) * std::size_t(h.height);
    const std::size_t planes = 3 + ((h.flags & kBase) ? 3 : 0) + ((h.flags & kSdr) ? 3 : 0) + ((h.flags & kCodes) ? 1 : 0);
    // Reject partial or incompatible frames before allocating the payload.
    if ((h.flags & ~(kBase | kSdr | kCodes)) || in.size() != qint64(sizeof(h) + planes * px * 2)) return std::nullopt;
    std::vector<std::uint16_t> data(planes * px);
    if (in.read(reinterpret_cast<char*>(data.data()), qint64(data.size() * 2)) != qint64(data.size() * 2)) return std::nullopt;
    float ls = 0;
    std::memcpy(&ls, &h.reserved[0], 4);
    if (ls == 0) ls = kNits;   // old headers left this field zero
    if (!std::isfinite(ls) || ls < 0) return std::nullopt;
    std::size_t at = 0;
    auto planes_of = [&](float scale) {
        PlanarBuffer b(3, h.height, h.width);
        for (int c = 0; c < 3; ++c) {
            halves_to_floats(data.data() + at, b.plane(c), px, scale);
            at += px;
        }
        return b;
    };
    CachedFrame f;
    f.linear_scale = ls;
    f.model = std::make_shared<const NetworkLinearImage>(planes_of(1.0f / ls));
    if (h.flags & kBase) f.base = std::make_shared<const NetworkLinearImage>(planes_of(1.0f / ls));
    if (h.flags & kSdr) f.sdr = std::make_shared<const SdrImage>(planes_of(1.0f));
    if (h.flags & kCodes) {
        f.codes.resize(px);
        halves_to_floats(data.data() + at, f.codes.data(), px);
    }
    QFile mf(QString(path_of(id, index)).replace(QStringLiteral(".rfc"), QStringLiteral(".json")));
    if (mf.open(QIODevice::ReadOnly)) f.meta = mf.readAll();
    return f;
}

void DiskFrameCache::read_async(const QString& id, int index, std::function<void(int, std::optional<CachedFrame>)> done) {
    {
        std::lock_guard lk(mu_);
        if (!reading_.insert({id, index}).second) return;   // on its way already
        reads_.push_back({id, index, std::move(done)});
    }
    rcv_.notify_one();
}

int DiskFrameCache::reads_pending() const {
    std::lock_guard lk(mu_);
    return int(reading_.size());
}

void DiskFrameCache::forget(const QString& id, int index) {
    std::lock_guard lk(mu_);
    auto it = present_.find(id);
    if (it != present_.end() && index >= 0 && index < int(it->second.size())) it->second[std::size_t(index)] = 0;
    QFile::remove(path_of(id, index));
    QFile::remove(QString(path_of(id, index)).replace(QStringLiteral(".rfc"), QStringLiteral(".json")));
}

void DiskFrameCache::cancel_reads(const QString& id) {
    std::lock_guard lk(mu_);
    std::erase_if(reads_, [&](const Read& r) {
        if (r.id != id) return false;
        reading_.erase({r.id, r.index});
        return true;
    });
}

void DiskFrameCache::reader_loop() {
    for (;;) {
        Read r;
        {
            std::unique_lock lk(mu_);
            rcv_.wait(lk, [this] { return stop_ || !reads_.empty(); });
            if (stop_) return;
            r = std::move(reads_.front());
            reads_.pop_front();
        }
        // A frame still being written is waited for (it is in the writer's queue).
        {
            std::unique_lock lk(mu_);
            idle_cv_.wait(lk, [&] { return stop_ || !unwritten_.count({r.id, r.index}); });
        }
        auto f = read(r.id, r.index);
        const auto alive = alive_;
        auto done = std::move(r.done);
        const QString id = r.id;
        const int index = r.index;
        {
            std::lock_guard lk(mu_);
            reading_.erase({id, index});
        }
        if (!alive->load() || !QCoreApplication::instance()) continue;
        QMetaObject::invokeMethod(
            QCoreApplication::instance(),
            [alive, done = std::move(done), index, f = std::move(f)]() mutable {
                if (alive->load() && done) done(index, std::move(f));
            },
            Qt::QueuedConnection);
    }
}

std::uint64_t DiskFrameCache::used_bytes() {
    std::lock_guard lk(mu_);
    if (!used_known_) {
        used_ = 0;
        QDirIterator it(root(), {QStringLiteral("*.rfc")}, QDir::Files, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            it.next();
            used_ += std::uint64_t(it.fileInfo().size());
        }
        used_known_ = true;
    }
    return used_;
}

void DiskFrameCache::trim() {   // under mu_
    if (!used_known_ || used_ <= limit_bytes()) return;
    struct Shot {
        QString id;
        qint64 when;
        std::uint64_t bytes;
    };
    std::vector<Shot> shots;
    const QDir r(root());
    for (const QFileInfo& d : r.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        Shot s{d.fileName(), d.lastModified().toMSecsSinceEpoch(), 0};
        QFile stamp(d.absoluteFilePath() + "/.used");
        if (stamp.open(QIODevice::ReadOnly)) s.when = std::max(s.when, stamp.readAll().toLongLong());
        for (const QFileInfo& f : QDir(d.absoluteFilePath()).entryInfoList({QStringLiteral("*.rfc")}, QDir::Files)) s.bytes += std::uint64_t(f.size());
        shots.push_back(s);
    }
    std::sort(shots.begin(), shots.end(), [](const Shot& a, const Shot& b) { return a.when < b.when; });
    // The newest folder stays (the shot being cached), whatever its size.
    for (std::size_t i = 0; i + 1 < shots.size() && used_ > limit_bytes(); ++i) {
        bool busy = false;
        for (const Write& w : writes_) busy = busy || w.id == shots[i].id;
        if (busy) continue;
        QDir(r.filePath(shots[i].id)).removeRecursively();
        present_.erase(shots[i].id);
        used_ -= std::min(used_, shots[i].bytes);
    }
}

void DiskFrameCache::clear() {
    flush();
    std::lock_guard lk(mu_);
    const QDir r(root());
    for (const QString& d : r.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) QDir(r.filePath(d)).removeRecursively();
    present_.clear();
    used_ = 0;
    used_known_ = true;
}

void DiskFrameCache::flush() {
    std::unique_lock lk(mu_);
    idle_cv_.wait(lk, [this] { return writes_.empty() && writing_ == 0; });
}

}  // namespace rudra::app
