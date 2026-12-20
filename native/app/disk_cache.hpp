#pragma once
// The playback disk cache (1.5, 4 Dec 2026, Ahmed: "the cache: disk or RAM? ... make it very fast").
//
// The learned ACES 2.0 playback frames (the model's picture, its baseline, the SDR and the max codes, at the
// playback size) go to disk as they are made, beside the RAM cache, so:
//   - a shot longer than the RAM budget still plays in real time: frames stream from disk ahead of the playhead
//     into RAM (read-ahead on several threads) and those far behind it leave RAM;
//   - a shot opened again, or a trim set back, plays at once: nothing is rendered twice.
// The format is made for speed, not size: one file a frame, a 32-byte header and half-float planes, written to a
// temporary name and renamed (a frame half-written is never read), read with one unbuffered call straight into the
// buffer and converted (and scaled) in one pass with F16C where the CPU has it (a 65 536-entry table elsewhere). Linear light is stored in nits (x 10 000), so half-float keeps
// its precision in the deep shadows (the viewer's 1.0 = 10 000 nits would push them into denormals).
// Each shot and look (the playback cache key, with the source file's size and time) is a folder of its own; the
// folders used longest ago go first when the cache passes its size (cache/diskGB, 64 GB by default).
#include <QByteArray>
#include <QString>

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <thread>
#include <vector>

#include "rudra/core/image.hpp"

namespace rudra::app {

struct CachedFrame {
    std::shared_ptr<const NetworkLinearImage> model, base;
    std::shared_ptr<const SdrImage> sdr;
    std::vector<float> codes;
    // The linear planes are stored times this (half float keeps ~3 digits from 6e-5 to 65 504): 10 000 for the
    // viewer's planes (1.0 = 10 000 nits, so nits on disk); 100 for the engine's ACEScg (1.0 = 203 nits).
    float linear_scale = 10000.0f;
    QByteArray meta;   // optional: the engine's answer for the frame (its timings and measures), kept beside it
};

// Half floats both ways (F16C when the CPU has it). Exposed for the tests.
// Each value times scale on the way (one pass).
void floats_to_halves(const float* in, std::uint16_t* out, std::size_t n, float scale = 1.0f);
void halves_to_floats(const std::uint16_t* in, float* out, std::size_t n, float scale = 1.0f);

// The machine's memory in bytes (0 when unknown), and the RAM cache budget it allows: aces/playCacheMB when set,
// else a quarter of the memory, 2 to 32 GB.
std::uint64_t physical_memory_bytes();
std::uint64_t ram_cache_budget_bytes();

class DiskFrameCache {
public:
    static DiskFrameCache& instance();
    ~DiskFrameCache();

    bool enabled() const;                 // cache/diskOn (on by default)
    QString root() const;                 // cache/diskDir, else <cache location>/frames
    std::uint64_t limit_bytes() const;    // cache/diskGB
    void set_root(const QString& dir);    // an empty one: the default
    void set_limit_gb(int gb);
    void set_enabled(bool on);

    // A shot and look's folder name, from the playback key and the source (its size and time go in).
    static QString shot_id(const QString& key, const QString& source);

    bool has(const QString& id, int index);   // on disk (or being written)
    int count(const QString& id, int frames); // how many of 0..frames-1 are
    // Written on the writer thread; the images are shared, not copied.
    void put(const QString& id, int index, const CachedFrame& f);
    // Read now, on the calling thread (the readers use it; the tests too).
    std::optional<CachedFrame> read(const QString& id, int index) const;
    // Read on a reader thread; done runs on the GUI thread (not at all if the cache is gone). A frame already being
    // read is not read twice.
    void read_async(const QString& id, int index, std::function<void(int index, std::optional<CachedFrame>)> done);
    int reads_pending() const;
    void forget(const QString& id, int index);   // a frame that would not read: gone, so it is made again
    void cancel_reads(const QString& id);  // queued playback reads for this look only

    std::uint64_t used_bytes();           // the whole cache folder
    void clear();                         // every shot (the folder stays)
    void flush();                         // wait for the writes queued so far (tests, quitting)

private:
    DiskFrameCache();
    QString path_of(const QString& id, int index) const;
    void writer_loop();
    void reader_loop();
    void scan(const QString& id);         // which frames a folder has, once
    void trim();                          // the oldest folders, past the limit

    mutable std::mutex mu_;
    std::condition_variable wcv_, rcv_, idle_cv_;
    struct Write {
        QString id;
        int index;
        CachedFrame f;
    };
    struct Read {
        QString id;
        int index;
        std::function<void(int, std::optional<CachedFrame>)> done;
    };
    std::deque<Write> writes_;
    std::deque<Read> reads_;
    std::set<std::pair<QString, int>> reading_, unwritten_;
    std::map<QString, std::vector<char>> present_;   // id -> frame on disk
    std::uint64_t used_ = 0;
    bool used_known_ = false, stop_ = false;
    int writing_ = 0;
    std::thread writer_;
    std::vector<std::thread> readers_;
    std::shared_ptr<std::atomic<bool>> alive_ = std::make_shared<std::atomic<bool>>(true);
};

}  // namespace rudra::app
