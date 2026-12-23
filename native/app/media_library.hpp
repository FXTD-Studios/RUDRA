#pragma once
// The Media panel (1.2.6, 18 Nov 2026, user feedback: "the left panel for shots should be a bin
// and media section, and we can drag and drop from there to the viewer").
//
// MediaLibrary: every shot this project knows (stills, folders of frames, movies), the bins the
// artist made, and three smart bins that fill themselves (clipped highlights, crushed shadows,
// delivered). Saved with the project (Project::media) and, between projects, in the settings.
// MediaPanel: the left rail's Media section: search, thumbnails or a list, bins, smart bins.
// A clip drags out as its file (text/uri-list) plus its own format, so the viewer, the window
// and a bin all take the same drag: the viewer opens it, a bin files it.

#include <QColor>
#include <QImage>
#include <QJsonArray>
#include <QJsonObject>
#include <QListWidget>
#include <QTreeWidget>
#include <QString>
#include <QStringList>
#include <QWidget>

#include <functional>
#include <vector>

class QFormLayout;
class QLabel;
class QProgressBar;
class QMenu;
class QLineEdit;
class QPushButton;
class QSlider;
class QVBoxLayout;
class QKeyEvent;

namespace rudra::app {

class Seg;

struct MediaClip {
    QString path;                 // clean, absolute: a still, a folder of frames or a movie
    QString kind;                 // "still", "folder" or "movie"
    QStringList bins;             // the artist's bins it is filed in
    bool clipped = false;         // smart bins: what RUDRA measured when it was open
    bool crushed = false;
    bool delivered = false;
    bool dead_pixels = false;     // 1.5 final: the dead pixel finder found the sensor's stuck pixels in it
    // 1.2.6: what the scan on import found (media_scan.hpp): its worst frame's clipped and crushed
    // shares, in per cent; -1 until it is scanned.
    double clipped_pct = -1.0, crushed_pct = -1.0;
    bool scanned() const { return clipped_pct >= 0.0; }
    QString info;                 // "1088×745", "120 f · 1280×720"; empty until opened
    QString length;               // 1.5: "0:04" (a movie), "97 f" (a sequence); empty for a still or until scanned
    // 1.2.6: the clip's own settings (the grade, the view peak, the Deliver settings), in versions
    // ({"name": "v2", "settings": {...}}); `version` is the one in use, -1 for none (the session's).
    QJsonArray versions;
    int version = -1;
    bool has_settings() const { return version >= 0 && version < versions.size(); }
    QJsonObject settings() const;              // the version in use; {} for none
    void set_settings(const QJsonObject& s);   // into the version in use (v1 when there is none)
    int add_version(const QJsonObject& s);     // a new version, now the one in use; its index
    QString version_name() const;              // "v2", "" for none
    QString name() const;         // its label if it has one, else the file's name
    QString file_name() const;    // the file's (or the sequence folder's) own name
    QString badge() const;        // "JPG", "PNG SEQ", "MOV", …

    // 1.5 (4 Dec 2026, Ahmed: "the media panel at industry level"): what the import probe read (media_scan.hpp):
    // fps, frames, codec, pix_fmt, bits, primaries, transfer, matrix, range, timecode, reel, format; {} until scanned.
    QJsonObject meta;
    QString label;                // a name of its own (F2), as a bin clip's name; "" for the file's
    QString colour;               // a clip colour (clip_colours()), "" for none
    QString flag;                 // "good", "bad" or ""
    bool offline() const;         // its file (or folder) is not where the library says
    QString meta_text(const char* key) const;   // a meta value as text, "" when there is none
};

// 1.5: the clip colours a colorist triages with, as Resolve's: key, name, colour.
struct ClipColour {
    const char* key;
    const char* name;
    QRgb rgb;
};
const std::vector<ClipColour>& clip_colours();
QColor clip_colour(const QString& key);   // invalid for "" or an unknown key

class MediaLibrary {
public:
    // The smart bins' keys; "all" is every clip.
    static constexpr const char* kAll = "all";
    static constexpr const char* kClipped = "smart:clipped";
    static constexpr const char* kCrushed = "smart:crushed";
    static constexpr const char* kDelivered = "smart:delivered";
    static constexpr const char* kDeadPixels = "smart:deadpixels";   // 1.5 final (design audit)

    static QString kind_of(const QString& path);   // "still", "folder" or "movie" (by the file system)
    static QString clean(const QString& path);

    // Adds (or finds) a clip; a .rudra project is not media and is refused (nullptr).
    MediaClip* add(const QString& path);
    MediaClip* find(const QString& path);
    const MediaClip* find(const QString& path) const;
    bool remove(const QString& path);   // off the library and its bins; nothing on disk is touched
    const std::vector<MediaClip>& clips() const { return clips_; }

    const QStringList& bins() const { return bins_; }
    // A unique name ("Bin", "Bin 2", …), returned. 1.5: bins nest: a bin inside `parent` is "parent/name"
    // ('/' typed in a name becomes '-').
    QString create_bin(const QString& wanted, const QString& parent = {});
    bool rename_bin(const QString& from, const QString& to);   // `to` without '/' keeps the bin where it is
    bool delete_bin(const QString& name);        // and the bins inside it; their clips stay in All media
    bool move_bin(const QString& bin, const QString& into);   // into another bin ("" for the top level)
    static QString bin_leaf(const QString& bin);    // "Day 2/Plates" -> "Plates"
    static QString bin_parent(const QString& bin);  // "Day 2/Plates" -> "Day 2", "Plates" -> ""
    static int bin_depth(const QString& bin) { return int(bin.count(QLatin1Char('/'))); }
    QStringList bins_in_order() const;             // each bin followed by the bins inside it, by name
    // 1.5: a clip found somewhere else (moved, a drive renamed): its bins, settings and colour go with it.
    bool relink(const QString& from, const QString& to);
    bool file(const QString& path, const QString& bin);     // into a bin (no duplicate)
    bool unfile(const QString& path, const QString& bin);

    // The clips a bin shows (a user bin, a smart bin or kAll), filtered by `search` (in the name, any case).
    std::vector<const MediaClip*> in(const QString& bin, const QString& search = {}) const;
    int count(const QString& bin) const { return int(in(bin).size()); }

    QJsonObject to_json() const;
    void from_json(const QJsonObject& j);   // replaces everything
    void clear();

private:
    bool rename_full(const QString& from, const QString& to);   // `to` the bin's whole new path
    std::vector<MediaClip> clips_;
    QStringList bins_;
};

// 1.3.2 (user request): what Import… adds to Media for the files and folders picked. A folder is a clip of its
// own frames, a movie and a still are clips each; with `sequences`, a still that is a frame of a numbered sequence
// (two frames or more: numbered_sequence_of) brings in its folder as one clip, once. `notes`: what to know (a
// sequence's folder that holds other frames too opens with them).
QStringList media_import_paths(const QStringList& picked, bool sequences, QStringList* notes = nullptr);

// The list of clips: drags its items out as files.
class ClipList : public QListWidget {
public:
    explicit ClipList(QWidget* parent = nullptr);
    static constexpr const char* kMime = "application/x-rudra-clip";
    // Told when a drag of clips starts (their paths) and ends (empty): the window marks the viewer
    // as the place to drop, and its drop opens the clip as a shot of its own.
    std::function<void(const QStringList& paths)> dragging;

    void fit_grid();   // thumbnails sized to the rail's width
    // 1.5: the thumbnails' size, as a bin's zoom slider sets it: the width a card aims for (80 to 240 px).
    void set_card_width(int w);
    int card_width() const { return card_; }
    // 1.5: an empty bin says what to do, and a double-click there imports.
    QString empty_text;
    std::function<void()> empty_double_clicked;

protected:
    void startDrag(Qt::DropActions actions) override;
    void resizeEvent(QResizeEvent* e) override;
    void paintEvent(QPaintEvent* e) override;
    void mouseDoubleClickEvent(QMouseEvent* e) override;
    QMimeData* mimeData(const QList<QListWidgetItem*>& items) const override;
    QStringList mimeTypes() const override;

private:
    int card_ = 110;
};

// 1.5 (4 Dec 2026): the list view as a bin's metadata table, as Resolve's Media Pool list and Premiere's Project
// panel: one row per clip, a column per fact (name, type, duration, frames, fps, resolution, codec, bit depth,
// colour tags, start timecode, reel, colour, flag, path), sorted by any column, columns shown or hidden from the
// header's right-click (media/columns). Drags out as ClipList does.
class ClipTable : public QTreeWidget {
public:
    explicit ClipTable(QWidget* parent = nullptr);
    struct Column {
        const char* key;
        const char* title;
        bool shown;   // by default
    };
    static const std::vector<Column>& columns();
    int column(const char* key) const;
    std::function<void(const QStringList& paths)> dragging;
    void restore_columns();

protected:
    void startDrag(Qt::DropActions actions) override;
    QMimeData* mimeData(const QList<QTreeWidgetItem*>& items) const override;
    QStringList mimeTypes() const override;
};

class MediaPanel : public QWidget {
public:
    MediaPanel(MediaLibrary* library, QWidget* parent = nullptr);

    // What the window does for the panel.
    std::function<void(const QStringList& paths)> open;       // into the viewer (several stills: one shot of them)
    std::function<void()> import_files;                       // Import when the app gives no import_media
    // 1.3.2 (user request): the right-click menu, anywhere in the panel: Import… (videos and images, with an image
    // sequence box) and Clear VRAM (what RUDRA holds on the GPU).
    std::function<void()> import_media, clear_vram;
    std::function<void(const QStringList& paths)> imported;   // dropped from the computer onto the panel
    std::function<void(const QStringList& paths)> batch;      // Add to batch queue (no need to open them)
    std::function<void()> changed;                            // the library changed: save it
    // 1.2.6: the clip's settings submenu (versions, copy, paste, reset) and a bin's (paste to all).
    std::function<void(QMenu* menu, const QStringList& paths)> settings_menu;
    std::function<void(QMenu* menu, const QString& bin)> bin_settings_menu;

    void set_open_path(const QString& path);   // the shot on screen (a gold frame)
    void set_thumb(const QString& path, const QImage& thumb);
    QImage thumb(const QString& path) const;
    void refresh();
    QString bin() const { return bin_; }
    void show_bin(const QString& bin);
    void set_list_mode(bool list);
    bool list_mode() const { return list_; }
    // 1.5 final (the second design audit, 5 Dec 2026): the sidebar as Photos has it. LIBRARY (All media and the
    // smart bins), the artist's BINS when there are any, then CLIPS: a row for each, a 64 px frame, its name and
    // its length and size. The search, the kind filter, the table and Clip info stay, out of sight (the panel's
    // menu, View > Media as a list).
    void set_sidebar(bool on);
    void set_studio(bool enabled);
    bool sidebar() const { return sidebar_; }
    ClipList* list() const { return list_view_; }
    QStringList selected() const;   // the selected clips' paths, in the panel's order
    // 1.3.2: off Media, every clip of a kind ("movie", "still", "folder"; "" every clip), bins kept; nothing on
    // disk is touched. How many went.
    int clear_kind(const QString& kind);
    void select(const QStringList& paths);

    // 1.5: hover scrubbing (8 frames across the clip, from the scan), the clips being looked at, and the import's
    // progress; the table and the inspector.
    void set_strip(const QString& path, const std::vector<QImage>& frames);
    std::vector<QImage> strip(const QString& path) const;
    void set_busy(const QStringList& paths);
    void set_progress(int done, int total);
    ClipTable* table() const { return table_; }
    void show_info(bool on);   // the Clip info inspector at the foot of the panel
    QString inspected() const { return inspected_; }
    // What the window does: relink one clip (its old path), find every offline clip in a folder.
    std::function<void(const QString& path)> relink_one;
    std::function<void()> relink_offline;
    // Actions the keys and menus take, here so tests can drive them.
    int remove_clips(const QStringList& paths);   // off Media (the files stay); how many went
    void set_colour(const QStringList& paths, const QString& colour);
    void set_flag(const QStringList& paths, const QString& flag);
    bool rename_clip(const QString& path, const QString& label);

protected:
    void dragEnterEvent(class QDragEnterEvent* e) override;
    void dropEvent(class QDropEvent* e) override;
    bool eventFilter(QObject* o, QEvent* e) override;

public:
    // 1.5 (4 Dec 2026, Ahmed: "the media panel more industry level"): the kind shown (all, movie, still, folder),
    // the order (newest, name, kind) and whether Import brings a numbered image sequence in as one clip.
    void show_kind(const QString& kind);
    QString kind() const { return kind_; }
    void set_sort(const QString& sort);
    QString sort() const { return sort_; }
    static bool detect_sequences();
    static void set_detect_sequences(bool on);

private:
    void rebuild_bins();
    QIcon icon_for(const MediaClip& c) const;
    QString kind_ = QStringLiteral("all"), sort_ = QStringLiteral("newest");
    Seg* kind_seg_ = nullptr;
    QWidget* zoom_row_ = nullptr;
    QSlider* zoom_ = nullptr;
    // 1.5
    void clip_menu(const QStringList& sel, const QPoint& global);
    void panel_menu(const QPoint& global);
    void fill_table(const std::vector<const MediaClip*>& shown);
    void update_inspector();
    QIcon card_icon(const MediaClip& c, const QImage* frame, double playhead) const;
    bool key_in_view(QKeyEvent* e);
    void hover_at(const QPoint& viewport_pos);
    ClipTable* table_ = nullptr;
    QWidget* progress_row_ = nullptr;
    QLabel* progress_text_ = nullptr;
    QProgressBar* progress_bar_ = nullptr;
    QWidget* info_box_ = nullptr;
    QPushButton* info_btn_ = nullptr;
    QFormLayout* info_form_ = nullptr;
    QString inspected_, hover_path_;
    QStringList busy_;
    mutable std::vector<std::pair<QString, std::vector<QImage>>> strips_;
    int rail_before_list_ = 0;
    void context_menu(const QPoint& at);
    void bin_menu(const QString& bin, const QPoint& global);

    MediaLibrary* lib_;
    QString bin_ = MediaLibrary::kAll, open_path_;
    bool list_ = false, sidebar_ = false, studio_ = false;
    QWidget *head_ = nullptr, *bin_head_ = nullptr, *clips_head_ = nullptr;
    QLineEdit* search_ = nullptr;
    QWidget* bins_box_ = nullptr;
    QVBoxLayout* bins_v_ = nullptr;
    QLabel *bin_title_ = nullptr, *bin_count_ = nullptr;
    QPushButton *grid_btn_ = nullptr, *list_btn_ = nullptr;
    ClipList* list_view_ = nullptr;
    mutable std::vector<std::pair<QString, QImage>> thumbs_;
};

}  // namespace rudra::app
