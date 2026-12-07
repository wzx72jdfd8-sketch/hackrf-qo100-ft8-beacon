#pragma once

#include <gtk/gtk.h>

#include <memory>
#include <string>

#include "Spectrogram.h"

// Software-rendered 3D spectrogram (Cairo). Frequency x time x level, TX RF or audio.
// Preview / LIVE / frozen last-TX, same contract as the v1.3.0 2D waterfall.
// Capped at ~10 fps; no GPU required. Works on old integrated graphics.
class Spectrum3D {
public:
    enum class Source { TxRf, Audio };
    enum class Mode { Preview, Live, Frozen };

    GtkWidget* create();
    void setData(std::shared_ptr<const spec::Spectrogram> rf, std::shared_ptr<const spec::Spectrogram> audio,
                 double filterLoAudioHz, double filterHiAudioHz, double dialHz);
    void setPlayback(bool transmitting, double progress, double txStartUtc);
    void setSource(Source s);
    void setDark(bool dark);
    void setPreviewPeriod(double seconds);   // replay cycle (slot length, or duration + gap)
    void tick();
    std::string statusLine() const;
    Mode mode() const { return mode_; }
    const char* rendererName() const { return "software 3D"; }

private:
    static gboolean onDraw(GtkWidget* w, cairo_t* cr, gpointer self);
    static gboolean onButton(GtkWidget* w, GdkEventButton* e, gpointer self);
    static gboolean onMotion(GtkWidget* w, GdkEventMotion* e, gpointer self);
    static gboolean onScroll(GtkWidget* w, GdkEventScroll* e, gpointer self);
    void draw(cairo_t* cr, int width, int height);
    void resetCamera();
    const spec::Spectrogram* shown() const;
    int visibleRows() const;
    bool project(double x, double y, double z, double& sx, double& sy) const;

    struct Data {
        std::shared_ptr<const spec::Spectrogram> rf, audio;
        double filterLo = 1800, filterHi = 2000, dialHz = 2400040000.0;
        bool valid = false;
    };
    Data latest_, display_;

    GtkWidget* area_ = nullptr;
    Source source_ = Source::TxRf;
    Mode mode_ = Mode::Preview;
    bool dark_ = false;
    double progress_ = 0.0;
    double liveStartUtc_ = 0.0;
    bool frozenComplete_ = false;
    int frozenRows_ = 0;
    gint64 previewStartUs_ = 0;
    double previewPeriod_ = 15.0;
    int lastRows_ = -1;

    float yaw_ = 0.50f, pitch_ = 0.48f, distance_ = 3.3f;
    bool dragging_ = false;
    double lastMx_ = 0, lastMy_ = 0;
    int viewW_ = 0, viewH_ = 0;
};
