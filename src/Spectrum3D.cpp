#include "Spectrum3D.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr int kMeshT = 48;
constexpr int kMeshF = 64;
constexpr float kDbLow = -60.0f;

void colour(float t, double& r, double& g, double& b)
{
    t = std::clamp(t, 0.0f, 1.0f);
    const float rr = 0.1357f + t * (4.5974f - t * (42.3277f - t * (130.5887f - t * (150.5666f - t * 58.1375f))));
    const float gg = 0.0914f + t * (2.1856f + t * (4.8052f - t * (14.0195f - t * (4.2109f + t * 2.7747f))));
    const float bb = 0.1067f + t * (12.5925f - t * (60.1097f - t * (109.0745f - t * (88.5066f - t * 26.8183f))));
    r = std::clamp(static_cast<double>(rr), 0.0, 1.0);
    g = std::clamp(static_cast<double>(gg), 0.0, 1.0);
    b = std::clamp(static_cast<double>(bb), 0.0, 1.0);
}

std::string clockUtc(double t)
{
    const double day = std::fmod(t, 86400.0);
    char b[32];
    std::snprintf(b, sizeof b, "%02d:%02d:%04.1f", static_cast<int>(day / 3600),
                  static_cast<int>(std::fmod(day, 3600.0) / 60), std::fmod(day, 60.0));
    return b;
}

}  // namespace

GtkWidget* Spectrum3D::create()
{
    area_ = gtk_drawing_area_new();
    gtk_widget_set_hexpand(area_, TRUE);
    gtk_widget_set_vexpand(area_, TRUE);
    gtk_widget_set_size_request(area_, 300, 200);
    gtk_widget_add_events(area_, GDK_BUTTON_PRESS_MASK | GDK_BUTTON_RELEASE_MASK | GDK_POINTER_MOTION_MASK |
                                     GDK_SCROLL_MASK);
    g_signal_connect(area_, "draw", G_CALLBACK(&Spectrum3D::onDraw), this);
    g_signal_connect(area_, "button-press-event", G_CALLBACK(&Spectrum3D::onButton), this);
    g_signal_connect(area_, "button-release-event", G_CALLBACK(&Spectrum3D::onButton), this);
    g_signal_connect(area_, "motion-notify-event", G_CALLBACK(&Spectrum3D::onMotion), this);
    g_signal_connect(area_, "scroll-event", G_CALLBACK(&Spectrum3D::onScroll), this);
    previewStartUs_ = g_get_monotonic_time();
    return area_;
}

void Spectrum3D::resetCamera()
{
    yaw_ = 0.50f;
    pitch_ = 0.48f;
    distance_ = 3.3f;
}

void Spectrum3D::setData(std::shared_ptr<const spec::Spectrogram> rf, std::shared_ptr<const spec::Spectrogram> audio,
                         double lo, double hi, double dialHz)
{
    latest_ = Data{std::move(rf), std::move(audio), lo, hi, dialHz, true};
    if (mode_ == Mode::Preview) {
        display_ = latest_;
        previewStartUs_ = g_get_monotonic_time();
        lastRows_ = -1;
        if (area_) gtk_widget_queue_draw(area_);
    }
}

void Spectrum3D::setPlayback(bool transmitting, double progress, double txStartUtc)
{
    if (transmitting && mode_ != Mode::Live) {
        mode_ = Mode::Live;
        if (latest_.valid) display_ = latest_;
        liveStartUtc_ = txStartUtc;
        progress_ = 0.0;
        lastRows_ = -1;
    }
    if (transmitting) {
        progress_ = std::max(progress_, progress);
    } else if (mode_ == Mode::Live) {
        const auto* s = display_.rf.get();
        const int frames = s ? s->frames : 0;
        frozenComplete_ = frames > 0 && progress_ >= 0.98;
        frozenRows_ = frozenComplete_ ? frames : static_cast<int>(progress_ * frames);
        mode_ = Mode::Frozen;
        lastRows_ = -1;
        if (area_) gtk_widget_queue_draw(area_);
    }
}

void Spectrum3D::setSource(Source s)
{
    source_ = s;
    lastRows_ = -1;
    if (area_) gtk_widget_queue_draw(area_);
}

void Spectrum3D::setDark(bool dark)
{
    dark_ = dark;
    if (area_) gtk_widget_queue_draw(area_);
}

void Spectrum3D::setPreviewPeriod(double seconds)
{
    previewPeriod_ = std::max(2.0, seconds);
}

const spec::Spectrogram* Spectrum3D::shown() const
{
    return source_ == Source::TxRf ? display_.rf.get() : display_.audio.get();
}

int Spectrum3D::visibleRows() const
{
    const auto* s = shown();
    if (!s) return 0;
    switch (mode_) {
    case Mode::Frozen: return std::min(frozenRows_, s->frames);
    case Mode::Live: return std::min(s->frames, static_cast<int>(progress_ * s->frames + 0.5));
    default: {
        const double start = std::min(0.5, previewPeriod_ * 0.1);
        const double t = std::fmod((g_get_monotonic_time() - previewStartUs_) / 1e6, previewPeriod_) - start;
        return std::clamp(static_cast<int>(t / spec::kHopSeconds), 0, s->frames);
    }
    }
}

void Spectrum3D::tick()
{
    if (!area_ || mode_ == Mode::Frozen) return;
    const int rows = visibleRows();
    if (rows != lastRows_) gtk_widget_queue_draw(area_);
}

std::string Spectrum3D::statusLine() const
{
    switch (mode_) {
    case Mode::Live: return std::string("LIVE TX since ") + clockUtc(liveStartUtc_) + " UTC · software 3D";
    case Mode::Frozen:
        return std::string("LAST TX ") + clockUtc(liveStartUtc_) + " UTC - frozen" +
               (frozenComplete_ ? "" : " (stopped early)") + " · software 3D";
    default: return display_.valid ? "Preview (not on air) · software 3D" : "Building preview...";
    }
}

gboolean Spectrum3D::onDraw(GtkWidget* w, cairo_t* cr, gpointer self)
{
    static_cast<Spectrum3D*>(self)->draw(cr, gtk_widget_get_allocated_width(w), gtk_widget_get_allocated_height(w));
    return FALSE;
}

gboolean Spectrum3D::onButton(GtkWidget*, GdkEventButton* e, gpointer self)
{
    auto* v = static_cast<Spectrum3D*>(self);
    if (e->type == GDK_2BUTTON_PRESS && e->button == 1) {
        v->resetCamera();
        if (v->area_) gtk_widget_queue_draw(v->area_);
        return TRUE;
    }
    if (e->type == GDK_BUTTON_PRESS && e->button == 1) {
        v->dragging_ = true;
        v->lastMx_ = e->x;
        v->lastMy_ = e->y;
        return TRUE;
    }
    if (e->type == GDK_BUTTON_RELEASE && e->button == 1) v->dragging_ = false;
    return FALSE;
}

gboolean Spectrum3D::onMotion(GtkWidget*, GdkEventMotion* e, gpointer self)
{
    auto* v = static_cast<Spectrum3D*>(self);
    if (!v->dragging_) return FALSE;
    const double dx = e->x - v->lastMx_, dy = e->y - v->lastMy_;
    v->lastMx_ = e->x;
    v->lastMy_ = e->y;
    v->yaw_ = static_cast<float>(v->yaw_ - dx * 0.008);
    v->pitch_ = static_cast<float>(std::clamp(v->pitch_ + dy * 0.008, 0.12, 1.20));
    if (v->area_) gtk_widget_queue_draw(v->area_);
    return TRUE;
}

gboolean Spectrum3D::onScroll(GtkWidget*, GdkEventScroll* e, gpointer self)
{
    auto* v = static_cast<Spectrum3D*>(self);
    if (e->direction == GDK_SCROLL_UP) v->distance_ = std::max(1.8f, v->distance_ * 0.90f);
    else if (e->direction == GDK_SCROLL_DOWN) v->distance_ = std::min(6.0f, v->distance_ * 1.11f);
    else return FALSE;
    if (v->area_) gtk_widget_queue_draw(v->area_);
    return TRUE;
}

bool Spectrum3D::project(double x, double y, double z, double& sx, double& sy) const
{
    // Camera looks at (0, 0.22, 0). +x = frequency, +y = level, +z = toward camera (newer time).
    const double cy = std::cos(yaw_), syw = std::sin(yaw_);
    const double cp = std::cos(pitch_), sp = std::sin(pitch_);
    const double ex = syw * cp * distance_;
    const double ey = sp * distance_ + 0.22;
    const double ez = cy * cp * distance_;
    const double vx = x - ex, vy = y - ey, vz = z - ez;
    // Camera axes: forward = -eye direction on xz plus pitch.
    const double fx = -syw * cp, fy = -sp, fz = -cy * cp;
    const double len = std::sqrt(fx * fx + fy * fy + fz * fz);
    const double fxx = fx / len, fyy = fy / len, fzz = fz / len;
    // right = worldUp x forward
    double rx = 0 * fzz - 1 * fyy, ry = 1 * fxx - 0 * fzz, rz = 0 * fyy - 0 * fxx;
    // worldUp is (0,1,0); right = up x forward
    rx = fyy * 0 - 1 * fzz;
    ry = 1 * fzz - 0 * fxx;
    rz = 0 * fxx - fyy * 0;
    // wait: up x forward = (0,1,0) x (fxx,fyy,fzz) = (fzz, 0, -fxx)? 
    // i(1*fzz - 0*fyy) - j(0*fzz - 0*fxx) + k(0*fyy - 1*fxx) = (fzz, 0, -fxx)
    rx = fzz;
    ry = 0.0;
    rz = -fxx;
    const double rl = std::sqrt(rx * rx + ry * ry + rz * rz) + 1e-12;
    rx /= rl;
    ry /= rl;
    rz /= rl;
    // up = forward x right
    const double ux = fyy * rz - fzz * ry;
    const double uy = fzz * rx - fxx * rz;
    const double uz = fxx * ry - fyy * rx;
    const double camX = vx * rx + vy * ry + vz * rz;
    const double camY = vx * ux + vy * uy + vz * uz;
    const double camZ = vx * fxx + vy * fyy + vz * fzz;   // positive in front
    if (camZ <= 0.15) return false;
    const double fov = 0.95;
    sx = viewW_ * 0.5 + (camX / camZ) * fov * viewW_ * 0.5;
    sy = viewH_ * 0.52 - (camY / camZ) * fov * viewW_ * 0.5;
    return true;
}

void Spectrum3D::draw(cairo_t* cr, int width, int height)
{
    viewW_ = width;
    viewH_ = height;
    const double bg = dark_ ? 0.11 : 0.96, fg = dark_ ? 0.90 : 0.08;
    cairo_set_source_rgb(cr, bg, bg, bg);
    cairo_paint(cr);

    cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
    cairo_set_font_size(cr, 11.0);
    cairo_font_extents_t fe;
    cairo_font_extents(cr, &fe);

    const auto* s = shown();
    const int rows = visibleRows();
    lastRows_ = rows;

    auto plot = [&](double x, double y, double z, double& sx, double& sy) { return project(x, y, z, sx, sy); };

    // Floor quad
    const double y0 = 0.0;
    double c[4][2];
    const double corners[4][2] = {{-1, -1}, {1, -1}, {1, 1}, {-1, 1}};
    bool floorOk = true;
    for (int i = 0; i < 4; ++i)
        if (!plot(corners[i][0], y0, corners[i][1], c[i][0], c[i][1])) floorOk = false;
    if (floorOk) {
        cairo_set_source_rgb(cr, dark_ ? 0.16 : 0.88, dark_ ? 0.16 : 0.88, dark_ ? 0.18 : 0.90);
        cairo_move_to(cr, c[0][0], c[0][1]);
        for (int i = 1; i < 4; ++i) cairo_line_to(cr, c[i][0], c[i][1]);
        cairo_close_path(cr);
        cairo_fill(cr);
        cairo_set_source_rgba(cr, fg, fg, fg, 0.35);
        cairo_set_line_width(cr, 1.0);
        for (int g = 0; g <= 4; ++g) {
            const double t = -1.0 + g * 0.5;
            double a0, a1, b0, b1;
            if (plot(t, y0, -1, a0, a1) && plot(t, y0, 1, b0, b1)) {
                cairo_move_to(cr, a0, a1);
                cairo_line_to(cr, b0, b1);
            }
            if (plot(-1, y0, t, a0, a1) && plot(1, y0, t, b0, b1)) {
                cairo_move_to(cr, a0, a1);
                cairo_line_to(cr, b0, b1);
            }
        }
        cairo_stroke(cr);
    }

    if (s && rows > 1 && s->bins > 1) {
        const int useRows = std::min(rows, s->frames);
        auto heightAt = [&](int meshT, int meshF) -> float {
            const int srcRow = std::min(useRows - 1, meshT * (useRows - 1) / (kMeshT - 1));
            const int srcCol = std::min(s->bins - 1, meshF * (s->bins - 1) / (kMeshF - 1));
            return s->row(srcRow)[srcCol];
        };
        auto yOf = [&](float db) { return std::clamp((db - kDbLow) / -kDbLow, 0.0f, 1.0f) * 0.85; };
        auto xOf = [&](int meshF) { return -1.0 + 2.0 * meshF / (kMeshF - 1); };
        auto zOf = [&](int meshT) {
            // older at the back (z = -1), newest toward the camera (z = +1)
            return -1.0 + 2.0 * meshT / (kMeshT - 1);
        };

        // Back to front: meshT 0 is oldest = back if we map meshT 0 -> z=-1... 
        // visible rows: row 0 is start of TX (oldest), row useRows-1 is newest.
        // meshT 0 = oldest = z -1 (back). Draw meshT from 0 upward so front quads overwrite.
        const bool yawFrontFromRight = yaw_ > 0;   // draw freq columns in an order that reduces tearing
        for (int mt = 0; mt < kMeshT - 1; ++mt) {
            const int mf0 = yawFrontFromRight ? 0 : kMeshF - 2;
            const int mf1 = yawFrontFromRight ? kMeshF - 1 : -1;
            const int mfd = yawFrontFromRight ? 1 : -1;
            for (int mf = mf0; mf != mf1; mf += mfd) {
                const float h00 = heightAt(mt, mf), h10 = heightAt(mt, mf + 1);
                const float h01 = heightAt(mt + 1, mf), h11 = heightAt(mt + 1, mf + 1);
                double p[4][2];
                const bool ok = plot(xOf(mf), yOf(h00), zOf(mt), p[0][0], p[0][1]) &&
                                plot(xOf(mf + 1), yOf(h10), zOf(mt), p[1][0], p[1][1]) &&
                                plot(xOf(mf + 1), yOf(h11), zOf(mt + 1), p[2][0], p[2][1]) &&
                                plot(xOf(mf), yOf(h01), zOf(mt + 1), p[3][0], p[3][1]);
                if (!ok) continue;
                const float hm = 0.25f * (h00 + h10 + h01 + h11);
                double cr_, cg, cb;
                colour((hm - kDbLow) / -kDbLow, cr_, cg, cb);
                // cheap slope shading
                const float slope = (h01 + h11 - h00 - h10) * 0.015f;
                cr_ = std::clamp(cr_ * (0.85 + slope), 0.0, 1.0);
                cg = std::clamp(cg * (0.85 + slope), 0.0, 1.0);
                cb = std::clamp(cb * (0.85 + slope), 0.0, 1.0);
                cairo_set_source_rgb(cr, cr_, cg, cb);
                cairo_move_to(cr, p[0][0], p[0][1]);
                cairo_line_to(cr, p[1][0], p[1][1]);
                cairo_line_to(cr, p[2][0], p[2][1]);
                cairo_line_to(cr, p[3][0], p[3][1]);
                cairo_close_path(cr);
                cairo_fill(cr);
            }
        }

        // Filter edges as two vertical curtains
        const double lo = s->axisLowHz, hi = s->axisHighHz;
        const bool rf = source_ == Source::TxRf;
        const double flo = rf ? display_.dialHz + display_.filterLo : display_.filterLo;
        const double fhi = rf ? display_.dialHz + display_.filterHi : display_.filterHi;
        cairo_set_source_rgba(cr, 1.0, 0.75, 0.1, 0.75);
        cairo_set_line_width(cr, 1.4);
        for (double f : {flo, fhi}) {
            if (f < lo || f > hi) continue;
            const double x = -1.0 + 2.0 * (f - lo) / (hi - lo);
            double a0, a1, b0, b1, c0, c1, d0, d1;
            if (plot(x, 0, -1, a0, a1) && plot(x, 0.85, -1, b0, b1) && plot(x, 0.85, 1, c0, c1) &&
                plot(x, 0, 1, d0, d1)) {
                cairo_move_to(cr, a0, a1);
                cairo_line_to(cr, b0, b1);
                cairo_line_to(cr, c0, c1);
                cairo_line_to(cr, d0, d1);
                cairo_stroke(cr);
            }
        }

        // Frequency labels along the front edge, no overlap
        cairo_set_source_rgb(cr, fg, fg, fg);
        cairo_set_font_size(cr, 11.0);
        const double step = (hi - lo) > 800 ? 200.0 : 100.0;
        double labelEnd = -1e9;
        for (double f = std::ceil(lo / step) * step; f <= hi + 0.1; f += step) {
            const double x = -1.0 + 2.0 * (f - lo) / (hi - lo);
            double sx, sy;
            if (!plot(x, 0, 1, sx, sy)) continue;
            char b[40];
            if (rf) std::snprintf(b, sizeof b, "%.4f", f / 1e6);
            else std::snprintf(b, sizeof b, "%.0f", f);
            cairo_text_extents_t te;
            cairo_text_extents(cr, b, &te);
            if (sx - te.x_advance / 2 > labelEnd + 6 && sx + te.x_advance / 2 < width - 4) {
                cairo_move_to(cr, sx - te.x_advance / 2, std::min(sy + fe.ascent + 4, height - 4.0));
                cairo_show_text(cr, b);
                labelEnd = sx + te.x_advance / 2;
            }
        }
        const char* axis = rf ? "TX RF, MHz (USB)" : "Audio, Hz";
        cairo_text_extents_t te;
        cairo_text_extents(cr, axis, &te);
        cairo_move_to(cr, width * 0.5 - te.x_advance * 0.5, height - 4);
        cairo_show_text(cr, axis);

        // A few time labels along the left (back-to-front) floor edge
        const double dur = useRows * spec::kHopSeconds;
        double lastY = -1e9;
        for (int sec = 0; sec <= 60; ++sec) {
            if (sec > dur + 0.01) break;
            if (dur > 16 && sec % 2) continue;
            const double z = -1.0 + 2.0 * (sec / std::max(dur, 1e-6));
            if (z > 1.0) break;
            double sx, sy;
            if (!plot(-1, 0, z, sx, sy)) continue;
            if (std::fabs(sy - lastY) < fe.height + 2) continue;
            char b[16];
            std::snprintf(b, sizeof b, "%ds", sec);
            cairo_text_extents_t t2;
            cairo_text_extents(cr, b, &t2);
            cairo_move_to(cr, std::max(4.0, sx - t2.x_advance - 6), sy + fe.ascent * 0.4);
            cairo_show_text(cr, b);
            lastY = sy;
        }
    }

    cairo_set_source_rgb(cr, fg, fg, fg);
    cairo_set_font_size(cr, 10.0);
    cairo_move_to(cr, 8, fe.ascent + 4);
    cairo_show_text(cr, "drag to rotate · scroll zoom · double-click reset");
}

