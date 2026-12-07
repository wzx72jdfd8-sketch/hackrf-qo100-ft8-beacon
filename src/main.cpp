// QO-100 multi-mode beacon for HackRF One - Linux / GTK3 front end (v1.4.2).
#include <glib-unix.h>
#include <gtk/gtk.h>

#include <algorithm>
#include <cmath>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>

#include "Beacon.h"
#include "CwEncoder.h"
#include "Ft4Encoder.h"
#include "Ft8Encoder.h"
#include "IqUsb.h"
#include "JttyEncoder.h"
#include "ModeBurst.h"
#include "PreviewWorker.h"
#include "RttyEncoder.h"
#include "Spectrum3D.h"
#include "TxWatchdog.h"
#include "WavWriter.h"

namespace {

std::string group(uint64_t v)
{
    std::string s = std::to_string(v), out;
    int c = 0;
    for (auto it = s.rbegin(); it != s.rend(); ++it, ++c) {
        if (c && c % 3 == 0) out.insert(out.begin(), ' ');
        out.insert(out.begin(), *it);
    }
    return out;
}

std::string utcClock(double t)
{
    const double day = std::fmod(t, 86400.0);
    char b[32];
    std::snprintf(b, sizeof b, "%02d:%02d:%02d", static_cast<int>(day / 3600), static_cast<int>(std::fmod(day, 3600.0) / 60),
                  static_cast<int>(std::fmod(day, 60.0)));
    return b;
}

std::string settingsPath() { return std::string(g_get_user_config_dir()) + "/qo100-ft8-beacon/settings.ini"; }

enum class ThemePref { System = 0, Dark = 1, Light = 2 };

const char* themePrefKey(ThemePref p)
{
    return p == ThemePref::Dark ? "dark" : p == ThemePref::Light ? "light" : "system";
}

ThemePref themePrefFromKey(const char* s)
{
    if (s && std::strcmp(s, "dark") == 0) return ThemePref::Dark;
    if (s && std::strcmp(s, "light") == 0) return ThemePref::Light;
    return ThemePref::System;
}

// Migrate settings: theme=system|dark|light wins; else old ui/dark=0/1 -> Light/Dark; else System.
ThemePref themePrefFromIni(GKeyFile* kf, bool haveFile)
{
    if (haveFile && kf && g_key_file_has_key(kf, "ui", "theme", nullptr)) {
        gchar* v = g_key_file_get_string(kf, "ui", "theme", nullptr);
        const ThemePref p = themePrefFromKey(v);
        g_free(v);
        return p;
    }
    if (haveFile && kf && g_key_file_has_key(kf, "ui", "dark", nullptr))
        return g_key_file_get_boolean(kf, "ui", "dark", nullptr) ? ThemePref::Dark : ThemePref::Light;
    return ThemePref::System;
}

bool themeNameLooksDark(const char* name)
{
    if (!name || !*name) return false;
    gchar* low = g_ascii_strdown(name, -1);
    const bool dark = std::strstr(low, "dark") != nullptr;
    g_free(low);
    return dark;
}

std::string xfceNetThemeName()
{
    gchar* exe = g_find_program_in_path("xfconf-query");
    if (!exe) return {};
    gchar* argv[] = {exe, const_cast<char*>("-c"), const_cast<char*>("xsettings"),
                     const_cast<char*>("-p"), const_cast<char*>("/Net/ThemeName"), nullptr};
    gchar* out = nullptr;
    gint status = 0;
    g_spawn_sync(nullptr, argv, nullptr, G_SPAWN_DEFAULT, nullptr, nullptr, &out, nullptr, &status, nullptr);
    g_free(exe);
    std::string s;
    if (status == 0 && out) {
        s = out;
        while (!s.empty() && (s.back() == '\n' || s.back() == '\r' || s.back() == ' ')) s.pop_back();
    }
    g_free(out);
    return s;
}

const char* kCss =
    ".state { font-weight: bold; font-size: 15pt; }"
    ".tx { color: #e03030; }"
    ".wait { color: #2e9e40; }"
    ".err { color: #e03030; }"
    "entry.err { color: #c00000; caret-color: #c00000; background-color: #ffd0d0; border-color: #e03030; }"
    "entry.err text { color: #c00000; }"
    ".section { font-weight: bold; margin-top: 6px; }";

}  // namespace

class App {
public:
    void build();
    BeaconEngine& engine() { return engine_; }
    void shutdown();

private:
    struct ModeRow {
        ModeId id{};
        GtkWidget *en = nullptr, *dial = nullptr, *offset = nullptr, *filter = nullptr;
    };

    GtkWidget* label(const char* text, float xalign = 0.0f);
    GtkWidget* scale(double lo, double hi, double value, double step);
    void attachRow(int row, const char* name, GtkWidget* w, GtkWidget* value = nullptr);
    void setClass(GtkWidget* w, const char* cls);

    void encode();
    bool modeReady(ModeId id, std::string& error) const;
    void refresh();
    void requestPreview();
    void schedulePreview();
    void setRunningUi(bool running);
    BeaconConfig config() const;
    SlotMode slot() const;
    void applyTheme(ThemePref pref, bool userChoice);
    void onDesktopThemeChanged();
    void loadSettings();
    void saveSettings();
    void onStart();
    void onStop();
    void onProbe();
    void onSaveWav();
    void onTimer();
    void onPreviewReady();
    void selectPreview(ModeId id);
    ModeBurstSpec previewSpec() const;

    GtkWidget* win_ = nullptr;
    GtkWidget* grid_ = nullptr;
    ModeRow rows_[kNumModes]{};
    GtkWidget *loOffset_ = nullptr;
    GtkWidget *gain_ = nullptr, *gainVal_ = nullptr, *amp_ = nullptr;
    GtkWidget *power_ = nullptr, *powerVal_ = nullptr;
    GtkWidget *ftxMsg_ = nullptr, *ftxOk_ = nullptr;
    GtkWidget *textMsg_ = nullptr, *textOk_ = nullptr;
    GtkWidget *even_ = nullptr, *odd_ = nullptr, *any_ = nullptr;
    GtkWidget *interval_ = nullptr, *intervalVal_ = nullptr, *cutoff_ = nullptr, *cutoffVal_ = nullptr;
    GtkWidget *start_ = nullptr, *stop_ = nullptr, *probe_ = nullptr, *wav_ = nullptr, *theme_ = nullptr;
    GtkWidget *state_ = nullptr, *utc_ = nullptr, *next_ = nullptr, *device_ = nullptr, *error_ = nullptr;
    GtkWidget *tabRf_ = nullptr, *tabAudio_ = nullptr, *viewStatus_ = nullptr;
    Spectrum3D view_;

    BeaconEngine engine_;
    std::unique_ptr<PreviewWorker> preview_;
    ft8::EncodeResult ftxEnc_;
    cw::EncodeResult cwEnc_;
    rtty::EncodeResult rttyEnc_;
    jtty::EncodeResult jttyEnc_;
    ModeId previewMode_ = ModeId::Ft8;
    guint previewTimer_ = 0, saveTimer_ = 0;
    bool syncing_ = false;
    bool wasRunning_ = false;
    bool darkMode_ = false;
    ThemePref themePref_ = ThemePref::System;
    std::string savedSystemTheme_;
    gboolean savedSystemPrefer_ = FALSE;
    bool capturedSystemTheme_ = false;
    gulong themeNotify1_ = 0, themeNotify2_ = 0;
    bool closing_ = false;
};

GtkWidget* App::label(const char* text, float xalign)
{
    GtkWidget* l = gtk_label_new(text);
    gtk_label_set_xalign(GTK_LABEL(l), xalign);
    return l;
}

GtkWidget* App::scale(double lo, double hi, double value, double step)
{
    GtkWidget* s = gtk_scale_new_with_range(GTK_ORIENTATION_HORIZONTAL, lo, hi, step);
    gtk_scale_set_draw_value(GTK_SCALE(s), FALSE);
    gtk_range_set_value(GTK_RANGE(s), value);
    gtk_widget_set_hexpand(s, TRUE);
    gtk_widget_set_size_request(s, 140, -1);
    return s;
}

void App::attachRow(int row, const char* name, GtkWidget* w, GtkWidget* value)
{
    if (name) gtk_grid_attach(GTK_GRID(grid_), label(name), 0, row, 1, 1);
    gtk_grid_attach(GTK_GRID(grid_), w, 1, row, value ? 1 : 2, 1);
    if (value) gtk_grid_attach(GTK_GRID(grid_), value, 2, row, 1, 1);
}

void App::setClass(GtkWidget* w, const char* cls)
{
    GtkStyleContext* c = gtk_widget_get_style_context(w);
    for (const char* k : {"tx", "wait", "err"}) gtk_style_context_remove_class(c, k);
    if (cls) gtk_style_context_add_class(c, cls);
}

void App::build()
{
    GtkCssProvider* css = gtk_css_provider_new();
    gtk_css_provider_load_from_data(css, kCss, -1, nullptr);
    gtk_style_context_add_provider_for_screen(gdk_screen_get_default(), GTK_STYLE_PROVIDER(css),
                                              GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(css);

    win_ = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(win_), "QO-100 Beacon - G0TTV JO02");
    {
        GdkRectangle wa{0, 0, 1366, 768};
        GdkDisplay* d = gdk_display_get_default();
        if (GdkMonitor* m = d ? gdk_display_get_primary_monitor(d) : nullptr) gdk_monitor_get_workarea(m, &wa);
        else if (d && gdk_display_get_n_monitors(d) > 0) gdk_monitor_get_workarea(gdk_display_get_monitor(d, 0), &wa);
        gtk_window_set_default_size(GTK_WINDOW(win_), std::min(1280, wa.width * 9 / 10), std::min(800, wa.height * 9 / 10));
    }

    grid_ = gtk_grid_new();
    gtk_grid_set_row_spacing(GTK_GRID(grid_), 5);
    gtk_grid_set_column_spacing(GTK_GRID(grid_), 6);
    g_object_set(grid_, "margin", 10, nullptr);

    int r = 0;
    GtkWidget* modesLbl = label("Modes");
    gtk_style_context_add_class(gtk_widget_get_style_context(modesLbl), "section");
    gtk_grid_attach(GTK_GRID(grid_), modesLbl, 0, r++, 3, 1);

    for (int i = 0; i < kNumModes; ++i) {
        const auto& info = modeTable()[static_cast<size_t>(i)];
        auto& row = rows_[i];
        row.id = info.id;
        row.en = gtk_check_button_new_with_label(info.name);
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(row.en), info.id == ModeId::Ft8);
        gtk_widget_set_size_request(row.en, 64, -1);
        row.dial = gtk_entry_new();
        gtk_entry_set_text(GTK_ENTRY(row.dial), std::to_string(info.defaultDialHz).c_str());
        gtk_entry_set_width_chars(GTK_ENTRY(row.dial), 11);
        row.offset = gtk_spin_button_new_with_range(kMinOffsetHz, kMaxOffsetHz, 1);
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(row.offset), info.defaultOffsetHz);
        gtk_widget_set_tooltip_text(row.offset, "Audio offset, Hz (lowest tone / CW pitch / RTTY centre)");
        row.filter = label("", 1.0f);
        gtk_label_set_width_chars(GTK_LABEL(row.filter), 16);
        GtkWidget* box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
        gtk_box_pack_start(GTK_BOX(box), row.en, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(box), row.dial, TRUE, TRUE, 0);
        gtk_box_pack_start(GTK_BOX(box), row.offset, FALSE, FALSE, 0);
        gtk_grid_attach(GTK_GRID(grid_), box, 0, r, 2, 1);
        gtk_grid_attach(GTK_GRID(grid_), row.filter, 2, r, 1, 1);
        ++r;
    }

    loOffset_ = gtk_check_button_new_with_label("LO offset 300 kHz");
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(loOffset_), TRUE);
    gtk_widget_set_tooltip_text(loOffset_,
        "Places the HackRF 300 kHz below or above the dial (whichever keeps the carrier and USB image outside the transponder). "
        "The wanted signal stays at dial + offset. Off is for preview and test WAV only; Start is refused.");
    attachRow(r++, nullptr, loOffset_);

    gain_ = scale(0, 47, kDefaultTxVgaDb, 1);
    gainVal_ = label("", 1.0f);
    gtk_label_set_width_chars(GTK_LABEL(gainVal_), 7);
    attachRow(r++, "TX VGA", gain_, gainVal_);

    power_ = scale(kMinPowerDb, kMaxPowerDb, kDefaultPowerDb, 1);
    gtk_range_set_inverted(GTK_RANGE(power_), TRUE);   // 0 dB at the right
    powerVal_ = label("", 1.0f);
    gtk_label_set_width_chars(GTK_LABEL(powerVal_), 8);
    attachRow(r++, "Power", power_, powerVal_);
    gtk_widget_set_tooltip_text(power_, "Digital amplitude, 0 to -30 dB, on top of TX VGA");

    amp_ = gtk_check_button_new_with_label("RF amp (+11 dB)");
    attachRow(r++, nullptr, amp_);

    ftxMsg_ = gtk_entry_new();
    gtk_entry_set_text(GTK_ENTRY(ftxMsg_), kDefaultFtxMessage);
    gtk_entry_set_max_length(GTK_ENTRY(ftxMsg_), 37);
    gtk_widget_set_hexpand(ftxMsg_, TRUE);
    ftxOk_ = label("", 1.0f);
    attachRow(r++, "FT message", ftxMsg_, ftxOk_);

    textMsg_ = gtk_entry_new();
    gtk_entry_set_text(GTK_ENTRY(textMsg_), kDefaultTextMessage);
    gtk_entry_set_max_length(GTK_ENTRY(textMsg_), 80);
    gtk_widget_set_hexpand(textMsg_, TRUE);
    textOk_ = label("", 1.0f);
    attachRow(r++, "Text message", textMsg_, textOk_);

    GtkWidget* slots = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    even_ = gtk_radio_button_new_with_label(nullptr, "Even");
    odd_ = gtk_radio_button_new_with_label_from_widget(GTK_RADIO_BUTTON(even_), "Odd");
    any_ = gtk_radio_button_new_with_label_from_widget(GTK_RADIO_BUTTON(even_), "Any");
    for (GtkWidget* w : {even_, odd_, any_}) gtk_box_pack_start(GTK_BOX(slots), w, FALSE, FALSE, 0);
    attachRow(r++, "Slot", slots);

    interval_ = scale(kMinIntervalMin, kMaxIntervalMin, kDefaultIntervalMin, 1);
    intervalVal_ = label("", 1.0f);
    attachRow(r++, "Interval", interval_, intervalVal_);
    cutoff_ = scale(kWatchdogMinSeconds, kWatchdogMaxSeconds, kWatchdogDefaultSeconds, 1);
    cutoffVal_ = label("", 1.0f);
    attachRow(r++, "TX cutoff", cutoff_, cutoffVal_);
    gtk_widget_set_tooltip_text(cutoff_, "Safety watchdog: TX is forced off after this long");

    GtkWidget* buttons = gtk_grid_new();
    gtk_grid_set_row_spacing(GTK_GRID(buttons), 6);
    gtk_grid_set_column_spacing(GTK_GRID(buttons), 6);
    gtk_grid_set_column_homogeneous(GTK_GRID(buttons), TRUE);
    start_ = gtk_button_new_with_label("Start");
    stop_ = gtk_button_new_with_label("Stop");
    probe_ = gtk_button_new_with_label("Find HackRF");
    wav_ = gtk_button_new_with_label("Save test WAV");
    gtk_grid_attach(GTK_GRID(buttons), start_, 0, 0, 1, 1);
    gtk_grid_attach(GTK_GRID(buttons), stop_, 1, 0, 1, 1);
    gtk_grid_attach(GTK_GRID(buttons), probe_, 0, 1, 1, 1);
    gtk_grid_attach(GTK_GRID(buttons), wav_, 1, 1, 1, 1);
    gtk_widget_set_margin_top(buttons, 6);

    GtkWidget* leftScroll = gtk_scrolled_window_new(nullptr, nullptr);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(leftScroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_propagate_natural_width(GTK_SCROLLED_WINDOW(leftScroll), TRUE);
    gtk_container_add(GTK_CONTAINER(leftScroll), grid_);

    // Status and the bandplan error stay visible below the scroll on a short laptop screen.
    GtkWidget* foot = gtk_grid_new();
    gtk_grid_set_row_spacing(GTK_GRID(foot), 2);
    gtk_grid_set_column_spacing(GTK_GRID(foot), 6);
    g_object_set(foot, "margin-start", 10, "margin-end", 10, "margin-bottom", 8, nullptr);
    int fr = 0;
    gtk_grid_attach(GTK_GRID(foot), buttons, 0, fr++, 3, 1);
    state_ = label("STOPPED");
    gtk_style_context_add_class(gtk_widget_get_style_context(state_), "state");
    utc_ = label("", 1.0f);
    gtk_widget_set_margin_top(state_, 8);
    gtk_grid_attach(GTK_GRID(foot), state_, 0, fr, 2, 1);
    gtk_grid_attach(GTK_GRID(foot), utc_, 2, fr++, 1, 1);
    next_ = label("");
    device_ = label("HackRF: not checked");
    error_ = label("");
    for (GtkWidget* w : {next_, device_, error_}) {
        gtk_label_set_line_wrap(GTK_LABEL(w), TRUE);
        gtk_label_set_max_width_chars(GTK_LABEL(w), 42);
        gtk_grid_attach(GTK_GRID(foot), w, 0, fr++, 3, 1);
    }
    gtk_style_context_add_class(gtk_widget_get_style_context(error_), "err");
    theme_ = gtk_combo_box_text_new();
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(theme_), "System");
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(theme_), "Dark");
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(theme_), "Light");
    gtk_combo_box_set_active(GTK_COMBO_BOX(theme_), 0);
    gtk_widget_set_tooltip_text(theme_, "System follows the desktop theme");
    gtk_widget_set_margin_top(theme_, 6);
    GtkWidget* themeRow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_set_margin_top(themeRow, 6);
    GtkWidget* themeLab = label("Theme");
    gtk_box_pack_start(GTK_BOX(themeRow), themeLab, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(themeRow), theme_, TRUE, TRUE, 0);
    gtk_grid_attach(GTK_GRID(foot), themeRow, 0, fr++, 3, 1);

    GtkWidget* leftBox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_box_pack_start(GTK_BOX(leftBox), leftScroll, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(leftBox), foot, FALSE, FALSE, 0);

    GtkWidget* right = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    g_object_set(right, "margin", 8, nullptr);
    GtkWidget* tabs = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    tabRf_ = gtk_radio_button_new_with_label(nullptr, "TX RF");
    tabAudio_ = gtk_radio_button_new_with_label_from_widget(GTK_RADIO_BUTTON(tabRf_), "Audio");
    for (GtkWidget* t : {tabRf_, tabAudio_}) {
        gtk_toggle_button_set_mode(GTK_TOGGLE_BUTTON(t), FALSE);
        gtk_box_pack_start(GTK_BOX(tabs), t, FALSE, FALSE, 0);
    }
    viewStatus_ = label("");
    gtk_label_set_ellipsize(GTK_LABEL(viewStatus_), PANGO_ELLIPSIZE_END);
    gtk_box_pack_start(GTK_BOX(tabs), viewStatus_, TRUE, TRUE, 8);
    gtk_box_pack_start(GTK_BOX(right), tabs, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(right), view_.create(), TRUE, TRUE, 0);

    GtkWidget* paned = gtk_paned_new(GTK_ORIENTATION_HORIZONTAL);
    gtk_paned_pack1(GTK_PANED(paned), leftBox, FALSE, FALSE);
    gtk_paned_pack2(GTK_PANED(paned), right, TRUE, FALSE);
    gtk_container_add(GTK_CONTAINER(win_), paned);

    auto on = [](GtkWidget* w, const char* sig, auto fn, App* self) { g_signal_connect(w, sig, G_CALLBACK(+fn), self); };
    auto bump = [](GtkWidget*, gpointer p) {
        auto* a = static_cast<App*>(p);
        a->refresh();
        a->schedulePreview();
        a->saveSettings();
    };
    auto bumpMode = [](GtkWidget* w, gpointer p) {
        auto* a = static_cast<App*>(p);
        for (int i = 0; i < kNumModes; ++i) {
            if (w == a->rows_[i].en || w == a->rows_[i].dial || w == a->rows_[i].offset)
                a->selectPreview(a->rows_[i].id);
        }
        a->refresh();
        a->schedulePreview();
        a->saveSettings();
    };

    for (int i = 0; i < kNumModes; ++i) {
        on(rows_[i].en, "toggled", +bumpMode, this);
        on(rows_[i].dial, "changed", +bumpMode, this);
        on(rows_[i].offset, "value-changed", +bumpMode, this);
    }
    on(gain_, "value-changed", [](GtkRange* rg, gpointer p) {
        auto* a = static_cast<App*>(p);
        a->engine_.setGain(static_cast<int>(gtk_range_get_value(rg)));
        a->refresh();
        a->saveSettings();
    }, this);
    on(power_, "value-changed", [](GtkRange*, gpointer p) {
        auto* a = static_cast<App*>(p);
        a->refresh();
        a->schedulePreview();
        a->saveSettings();
    }, this);
    on(interval_, "value-changed", [](GtkRange* rg, gpointer p) {
        auto* a = static_cast<App*>(p);
        a->engine_.setIntervalMinutes(static_cast<int>(gtk_range_get_value(rg)));
        a->refresh();
        a->saveSettings();
    }, this);
    on(cutoff_, "value-changed", [](GtkRange*, gpointer p) {
        static_cast<App*>(p)->refresh();
        static_cast<App*>(p)->saveSettings();
    }, this);
    on(loOffset_, "toggled", +bump, this);
    on(amp_, "toggled", +bump, this);
    on(ftxMsg_, "changed", [](GtkEditable*, gpointer p) {
        auto* a = static_cast<App*>(p);
        a->encode();
        a->refresh();
        a->schedulePreview();
        a->saveSettings();
    }, this);
    on(textMsg_, "changed", [](GtkEditable*, gpointer p) {
        auto* a = static_cast<App*>(p);
        a->encode();
        a->refresh();
        a->schedulePreview();
        a->saveSettings();
    }, this);
    on(even_, "toggled", +bump, this);
    on(odd_, "toggled", +bump, this);
    on(any_, "toggled", +bump, this);
    on(start_, "clicked", [](GtkButton*, gpointer p) { static_cast<App*>(p)->onStart(); }, this);
    on(stop_, "clicked", [](GtkButton*, gpointer p) { static_cast<App*>(p)->onStop(); }, this);
    on(probe_, "clicked", [](GtkButton*, gpointer p) { static_cast<App*>(p)->onProbe(); }, this);
    on(wav_, "clicked", [](GtkButton*, gpointer p) { static_cast<App*>(p)->onSaveWav(); }, this);
    on(theme_, "changed", [](GtkComboBox* c, gpointer p) {
        auto* a = static_cast<App*>(p);
        if (a->syncing_) return;
        const int i = gtk_combo_box_get_active(c);
        a->applyTheme(i == 1 ? ThemePref::Dark : i == 2 ? ThemePref::Light : ThemePref::System, true);
    }, this);
    on(tabRf_, "toggled", [](GtkToggleButton* b, gpointer p) {
        static_cast<App*>(p)->view_.setSource(gtk_toggle_button_get_active(b) ? Spectrum3D::Source::TxRf
                                                                             : Spectrum3D::Source::Audio);
    }, this);
    on(win_, "delete-event", [](GtkWidget*, GdkEvent*, gpointer p) -> gboolean {
        static_cast<App*>(p)->shutdown();
        return FALSE;
    }, this);
    g_signal_connect(win_, "destroy", G_CALLBACK(gtk_main_quit), nullptr);

    {
        GtkSettings* st = gtk_settings_get_default();
        gchar* theme = nullptr;
        g_object_get(st, "gtk-theme-name", &theme, "gtk-application-prefer-dark-theme", &savedSystemPrefer_, nullptr);
        if (theme) { savedSystemTheme_ = theme; g_free(theme); }
        capturedSystemTheme_ = true;
        auto onTheme = +[](GObject*, GParamSpec*, gpointer p) { static_cast<App*>(p)->onDesktopThemeChanged(); };
        themeNotify1_ = g_signal_connect(st, "notify::gtk-theme-name", G_CALLBACK(onTheme), this);
        themeNotify2_ = g_signal_connect(st, "notify::gtk-application-prefer-dark-theme", G_CALLBACK(onTheme), this);
    }

    preview_ = std::make_unique<PreviewWorker>([this] {
        g_idle_add([](gpointer p) -> gboolean {
            static_cast<App*>(p)->onPreviewReady();
            return G_SOURCE_REMOVE;
        }, this);
    });

    loadSettings();
    encode();
    refresh();
    setRunningUi(false);
    requestPreview();

    g_timeout_add(200, [](gpointer p) -> gboolean {
        static_cast<App*>(p)->onTimer();
        return G_SOURCE_CONTINUE;
    }, this);
    g_timeout_add(100, [](gpointer p) -> gboolean {
        static_cast<App*>(p)->view_.tick();
        return G_SOURCE_CONTINUE;
    }, this);

    gtk_widget_show_all(win_);
}

bool systemPrefersDark()
{
    GtkSettings* st = gtk_settings_get_default();
    gchar* theme = nullptr;
    gboolean prefer = FALSE;
    g_object_get(st, "gtk-theme-name", &theme, "gtk-application-prefer-dark-theme", &prefer, nullptr);
    bool dark = prefer;
    if (theme) {
        dark = dark || themeNameLooksDark(theme);
        g_free(theme);
    }
    const char* envTheme = g_getenv("GTK_THEME");
    if (envTheme)
        dark = std::strstr(envTheme, ":dark") || themeNameLooksDark(envTheme);
    const std::string xfce = xfceNetThemeName();
    if (!xfce.empty() && !envTheme) dark = dark || themeNameLooksDark(xfce.c_str());
    GSettingsSchemaSource* src = g_settings_schema_source_get_default();
    if (src && !envTheme) {
        if (GSettingsSchema* schema = g_settings_schema_source_lookup(src, "org.gnome.desktop.interface", TRUE)) {
            if (g_settings_schema_has_key(schema, "color-scheme")) {
                GSettings* gs = g_settings_new("org.gnome.desktop.interface");
                gchar* cs = g_settings_get_string(gs, "color-scheme");
                if (cs && std::strcmp(cs, "prefer-dark") == 0) dark = true;
                if (cs && std::strcmp(cs, "prefer-light") == 0 && !themeNameLooksDark(xfce.c_str())) dark = false;
                g_free(cs);
                g_object_unref(gs);
            }
            g_settings_schema_unref(schema);
        }
    }
    return dark;
}

void App::onDesktopThemeChanged()
{
    if (syncing_ || themePref_ != ThemePref::System) return;
    applyTheme(ThemePref::System, false);
}

void App::applyTheme(ThemePref pref, bool userChoice)
{
    const bool leavingOverride = themePref_ != ThemePref::System && pref == ThemePref::System;
    themePref_ = pref;
    const bool dark = pref == ThemePref::Dark ? true : pref == ThemePref::Light ? false : systemPrefersDark();
    darkMode_ = dark;
    GtkSettings* st = gtk_settings_get_default();
    syncing_ = true;
    if (pref == ThemePref::System) {
        // Restore the captured desktop theme only when leaving Dark/Light.
        // While already on System, leave gtk-theme-name alone so live desktop changes stick.
        if (leavingOverride && capturedSystemTheme_ && !savedSystemTheme_.empty())
            g_object_set(st, "gtk-theme-name", savedSystemTheme_.c_str(), "gtk-application-prefer-dark-theme",
                         savedSystemPrefer_, nullptr);
    } else {
        if (capturedSystemTheme_ && savedSystemTheme_.empty()) {
            gchar* t = nullptr;
            g_object_get(st, "gtk-theme-name", &t, "gtk-application-prefer-dark-theme", &savedSystemPrefer_, nullptr);
            if (t) { savedSystemTheme_ = t; g_free(t); }
        }
        g_object_set(st, "gtk-theme-name", "Adwaita", "gtk-application-prefer-dark-theme", dark, nullptr);
    }
    gtk_combo_box_set_active(GTK_COMBO_BOX(theme_), static_cast<int>(pref));
    syncing_ = false;
    view_.setDark(dark);
    if (userChoice) saveSettings();
}

void App::loadSettings()
{
    GKeyFile* kf = g_key_file_new();
    const bool ok = g_key_file_load_from_file(kf, settingsPath().c_str(), G_KEY_FILE_NONE, nullptr);
    applyTheme(themePrefFromIni(kf, ok), false);
    if (!ok) { g_key_file_free(kf); return; }

    syncing_ = true;
    auto getI = [&](const char* g, const char* k, int def) {
        GError* e = nullptr;
        const int v = g_key_file_get_integer(kf, g, k, &e);
        if (e) { g_error_free(e); return def; }
        return v;
    };
    auto getD = [&](const char* g, const char* k, double def) {
        GError* e = nullptr;
        const double v = g_key_file_get_double(kf, g, k, &e);
        if (e) { g_error_free(e); return def; }
        return v;
    };
    auto getB = [&](const char* g, const char* k, bool def) {
        GError* e = nullptr;
        const gboolean v = g_key_file_get_boolean(kf, g, k, &e);
        if (e) { g_error_free(e); return def; }
        return static_cast<bool>(v);
    };
    auto getS = [&](const char* g, const char* k, const char* def) {
        gchar* v = g_key_file_get_string(kf, g, k, nullptr);
        std::string s = v ? v : def;
        g_free(v);
        return s;
    };

    gtk_range_set_value(GTK_RANGE(gain_), getI("tx", "vga", kDefaultTxVgaDb));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(amp_), getB("tx", "amp", false));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(loOffset_), getB("tx", "lo_offset", true));
    gtk_range_set_value(GTK_RANGE(interval_), getI("tx", "interval", kDefaultIntervalMin));
    gtk_range_set_value(GTK_RANGE(cutoff_), getD("tx", "cutoff", kWatchdogDefaultSeconds));
    gtk_range_set_value(GTK_RANGE(power_), getD("tx", "power_db", kDefaultPowerDb));
    const int sl = getI("tx", "slot", 0);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(sl == 1 ? odd_ : sl == 2 ? any_ : even_), TRUE);
    gtk_entry_set_text(GTK_ENTRY(ftxMsg_), getS("msg", "ftx", kDefaultFtxMessage).c_str());
    gtk_entry_set_text(GTK_ENTRY(textMsg_), getS("msg", "text", kDefaultTextMessage).c_str());
    const int pv = getI("ui", "preview_mode", 0);
    if (pv >= 0 && pv < kNumModes) previewMode_ = static_cast<ModeId>(pv);

    for (int i = 0; i < kNumModes; ++i) {
        const auto& info = modeTable()[static_cast<size_t>(i)];
        const char* g = info.name;
        const bool defEn = info.id == ModeId::Ft8;
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(rows_[i].en), getB(g, "enabled", defEn));
        const uint64_t d = static_cast<uint64_t>(getD(g, "dial", static_cast<double>(info.defaultDialHz)));
        gtk_entry_set_text(GTK_ENTRY(rows_[i].dial), std::to_string(d).c_str());
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(rows_[i].offset), getI(g, "offset", info.defaultOffsetHz));
    }
    syncing_ = false;
    g_key_file_free(kf);
}

void App::saveSettings()
{
    if (syncing_ || closing_) return;
    const std::string p = settingsPath();
    gchar* dir = g_path_get_dirname(p.c_str());
    g_mkdir_with_parents(dir, 0700);
    g_free(dir);
    GKeyFile* kf = g_key_file_new();
    g_key_file_load_from_file(kf, p.c_str(), G_KEY_FILE_KEEP_COMMENTS, nullptr);
    g_key_file_set_string(kf, "ui", "theme", themePrefKey(themePref_));
    g_key_file_set_integer(kf, "ui", "preview_mode", static_cast<int>(previewMode_));
    g_key_file_set_integer(kf, "tx", "vga", static_cast<int>(gtk_range_get_value(GTK_RANGE(gain_))));
    g_key_file_set_boolean(kf, "tx", "amp", gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(amp_)));
    g_key_file_set_boolean(kf, "tx", "lo_offset", gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(loOffset_)));
    g_key_file_set_integer(kf, "tx", "interval", static_cast<int>(gtk_range_get_value(GTK_RANGE(interval_))));
    g_key_file_set_double(kf, "tx", "cutoff", gtk_range_get_value(GTK_RANGE(cutoff_)));
    g_key_file_set_double(kf, "tx", "power_db", gtk_range_get_value(GTK_RANGE(power_)));
    int sl = 0;
    if (gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(odd_))) sl = 1;
    else if (gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(any_))) sl = 2;
    g_key_file_set_integer(kf, "tx", "slot", sl);
    g_key_file_set_string(kf, "msg", "ftx", gtk_entry_get_text(GTK_ENTRY(ftxMsg_)));
    g_key_file_set_string(kf, "msg", "text", gtk_entry_get_text(GTK_ENTRY(textMsg_)));
    for (int i = 0; i < kNumModes; ++i) {
        const char* g = modeName(rows_[i].id);
        g_key_file_set_boolean(kf, g, "enabled", gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(rows_[i].en)));
        g_key_file_set_double(kf, g, "dial", g_ascii_strtod(gtk_entry_get_text(GTK_ENTRY(rows_[i].dial)), nullptr));
        g_key_file_set_integer(kf, g, "offset", static_cast<int>(gtk_spin_button_get_value(GTK_SPIN_BUTTON(rows_[i].offset))));
    }
    g_key_file_save_to_file(kf, p.c_str(), nullptr);
    g_key_file_free(kf);
}

void App::selectPreview(ModeId id) { previewMode_ = id; }

void App::encode()
{
    ftxEnc_ = ft8::encodeMessage(gtk_entry_get_text(GTK_ENTRY(ftxMsg_)));
    gtk_label_set_text(GTK_LABEL(ftxOk_), ftxEnc_.ok ? "OK" : "invalid");
    setClass(ftxOk_, ftxEnc_.ok ? nullptr : "err");

    const char* tm = gtk_entry_get_text(GTK_ENTRY(textMsg_));
    cwEnc_ = cw::plan(tm);
    rttyEnc_ = rtty::plan(tm);
    jttyEnc_ = jtty::encodeMessage(tm);
    const bool textOk = cwEnc_.ok && rttyEnc_.ok && jttyEnc_.ok;
    gtk_label_set_text(GTK_LABEL(textOk_), textOk ? "OK" : "invalid");
    setClass(textOk_, textOk ? nullptr : "err");
}

SlotMode App::slot() const
{
    if (gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(odd_))) return SlotMode::Odd;
    if (gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(any_))) return SlotMode::Every;
    return SlotMode::Even;
}

BeaconConfig App::config() const
{
    BeaconConfig c;
    c.txVgaDb = static_cast<int>(gtk_range_get_value(GTK_RANGE(gain_)));
    c.ampOn = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(amp_));
    c.loOffset = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(loOffset_));
    c.slot = slot();
    c.intervalMin = static_cast<int>(gtk_range_get_value(GTK_RANGE(interval_)));
    c.txCutoffSeconds = gtk_range_get_value(GTK_RANGE(cutoff_));
    c.powerDb = gtk_range_get_value(GTK_RANGE(power_));
    const char* ftx = gtk_entry_get_text(GTK_ENTRY(ftxMsg_));
    const char* text = gtk_entry_get_text(GTK_ENTRY(textMsg_));
    for (int i = 0; i < kNumModes; ++i) {
        const auto& info = modeTable()[static_cast<size_t>(i)];
        ModeSettings m;
        m.enabled = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(rows_[i].en));
        const uint64_t d = g_ascii_strtoull(gtk_entry_get_text(GTK_ENTRY(rows_[i].dial)), nullptr, 10);
        m.dialHz = (d >= kQo100UplinkLowHz && d <= kQo100UplinkHighHz) ? d : info.defaultDialHz;
        m.offsetHz = static_cast<int>(gtk_spin_button_get_value(GTK_SPIN_BUTTON(rows_[i].offset)));
        m.message = info.ftxMessage ? ftx : text;
        c.modes[static_cast<size_t>(i)] = std::move(m);
    }
    return c;
}

bool App::modeReady(ModeId id, std::string& error) const
{
    const auto& info = modeInfo(id);
    const BeaconConfig cfg = config();
    const ModeSettings m = cfg.modes[static_cast<size_t>(id)];
    if (info.ftxMessage && !ftxEnc_.ok) { error = ftxEnc_.error; return false; }
    if (id == ModeId::Cw && !cwEnc_.ok) { error = cwEnc_.error; return false; }
    if (id == ModeId::Rtty && !rttyEnc_.ok) { error = rttyEnc_.error; return false; }
    if (id == ModeId::Jtty && !jttyEnc_.ok) { error = jttyEnc_.error; return false; }
    const auto bp = checkBandplan(id, m.dialHz, m.offsetHz);
    if (!bp.ok) {
        error = std::string(info.name) + ": " + bp.reason;
        return false;
    }
    const auto lo = chooseLoShift(id, m.dialHz, m.offsetHz, cfg.loOffset);
    if (!lo.ok) {
        error = (std::strcmp(lo.reason, "LO offset off: carrier at the dial") == 0)
                    ? std::string(lo.reason)
                    : std::string(info.name) + ": " + lo.reason;
        return false;
    }
    const double dur = plannedDurationSeconds(id, m.message);
    const double need = requiredWatchdogSeconds(dur);
    if (cfg.txCutoffSeconds + 1e-6 < need) {
        char b[96];
        std::snprintf(b, sizeof b, "needs cutoff >= %.0f s", std::ceil(need));
        error = b;
        return false;
    }
    return true;
}

void App::refresh()
{
    const BeaconConfig c = config();
    char b[96];
    std::snprintf(b, sizeof b, "%d dB", c.txVgaDb);
    gtk_label_set_text(GTK_LABEL(gainVal_), b);
    std::snprintf(b, sizeof b, "%.0f dB", c.powerDb);
    gtk_label_set_text(GTK_LABEL(powerVal_), b);
    std::snprintf(b, sizeof b, "%d min", c.intervalMin);
    gtk_label_set_text(GTK_LABEL(intervalVal_), b);
    std::snprintf(b, sizeof b, "%d s", static_cast<int>(c.txCutoffSeconds));
    gtk_label_set_text(GTK_LABEL(cutoffVal_), b);

    int enabled = 0, ready = 0;
    std::string firstErr;
    for (int i = 0; i < kNumModes; ++i) {
        const auto& info = modeTable()[static_cast<size_t>(i)];
        const auto& m = c.modes[static_cast<size_t>(i)];
        const int lo = static_cast<int>(std::lround(filterLoHz(info.id, m.offsetHz, info.filterHalfWidthHz)));
        const int hi = static_cast<int>(std::lround(filterHiHz(info.id, m.offsetHz, info.filterHalfWidthHz)));
        std::string err;
        const bool ok = modeReady(info.id, err);
        const bool bandBad = m.enabled && !checkBandplan(info.id, m.dialHz, m.offsetHz).ok;
        if (m.enabled) {
            ++enabled;
            if (ok) ++ready;
            else if (firstErr.empty()) firstErr = err;
        }
        std::snprintf(b, sizeof b, "Filter %d\u2013%d Hz", lo, hi);
        gtk_label_set_text(GTK_LABEL(rows_[i].filter), b);
        setClass(rows_[i].dial, bandBad ? "err" : nullptr);
    }
    if (!engine_.running() && !engine_.status().watchdogTripped)
        gtk_label_set_text(GTK_LABEL(error_), firstErr.c_str());
    gtk_widget_set_sensitive(start_, !engine_.running() && enabled > 0 && enabled == ready);
}

void App::schedulePreview()
{
    if (previewTimer_) g_source_remove(previewTimer_);
    previewTimer_ = g_timeout_add(600, [](gpointer p) -> gboolean {
        auto* a = static_cast<App*>(p);
        a->previewTimer_ = 0;
        a->requestPreview();
        return G_SOURCE_REMOVE;
    }, this);
}

ModeBurstSpec App::previewSpec() const
{
    const BeaconConfig c = config();
    ModeId id = previewMode_;
    if (!c.modes[static_cast<size_t>(id)].enabled) {
        for (int i = 0; i < kNumModes; ++i)
            if (c.modes[static_cast<size_t>(i)].enabled) { id = static_cast<ModeId>(i); break; }
    }
    const auto& m = c.modes[static_cast<size_t>(id)];
    ModeBurstSpec spec;
    spec.mode = id;
    spec.offsetHz = m.offsetHz;
    spec.ifShiftHz = chooseLoShift(id, m.dialHz, m.offsetHz, c.loOffset).ifShiftHz;
    spec.powerDb = c.powerDb;
    spec.message = m.message;
    if (modeInfo(id).ftxMessage) {
        if (id == ModeId::Ft8) spec.ft8tones = ftxEnc_.tones;
        else {
            const auto r = ft4::encodeMessage(m.message);
            if (r.ok) spec.ft4tones = r.tones;
        }
    } else if (id == ModeId::Jtty && jttyEnc_.ok) {
        spec.jttyTones = jttyEnc_.tones;
        spec.message = jttyEnc_.normalized;
    } else if (id == ModeId::Cw && cwEnc_.ok) {
        spec.message = cwEnc_.normalized;
    } else if (id == ModeId::Rtty && rttyEnc_.ok) {
        spec.message = rttyEnc_.normalized;
    }
    return spec;
}

void App::requestPreview()
{
    const BeaconConfig c = config();
    std::string err;
    ModeId id = previewMode_;
    if (!c.modes[static_cast<size_t>(id)].enabled) {
        bool found = false;
        for (int i = 0; i < kNumModes; ++i)
            if (c.modes[static_cast<size_t>(i)].enabled) { id = static_cast<ModeId>(i); found = true; break; }
        if (!found) return;
    }
    if (!preview_ || !modeReady(id, err)) return;
    PreviewRequest r;
    r.spec = previewSpec();
    r.spec.mode = id;
    r.dialHz = static_cast<double>(c.modes[static_cast<size_t>(id)].dialHz);
    const auto& info = modeInfo(id);
    view_.setPreviewPeriod(info.slotted ? info.slotSeconds : std::max(5.0, plannedDurationSeconds(id, c.modes[static_cast<size_t>(id)].message) + 2.0));
    preview_->request(r);
}

void App::onPreviewReady()
{
    auto res = preview_ ? preview_->take() : nullptr;
    if (!res) return;
    if (!res->error.empty()) {
        gtk_label_set_text(GTK_LABEL(error_), ("Preview: " + res->error).c_str());
        return;
    }
    view_.setData(res->rf, res->audio, res->filterLo, res->filterHi, res->request.dialHz);
}

void App::setRunningUi(bool running)
{
    for (int i = 0; i < kNumModes; ++i)
        for (GtkWidget* w : {rows_[i].en, rows_[i].dial, rows_[i].offset}) gtk_widget_set_sensitive(w, !running);
    for (GtkWidget* w : {loOffset_, amp_, ftxMsg_, textMsg_, even_, odd_, any_, cutoff_, probe_, power_})
        gtk_widget_set_sensitive(w, !running);
    gtk_widget_set_sensitive(stop_, running);
    refresh();
}

void App::onStart()
{
    if (engine_.running() || engine_.status().state == BeaconState::Transmitting) return;
    const BeaconConfig c = config();
    std::string list, err;
    int n = 0;
    for (int i = 0; i < kNumModes; ++i) {
        if (!c.modes[static_cast<size_t>(i)].enabled) continue;
        if (!modeReady(static_cast<ModeId>(i), err)) {
            gtk_label_set_text(GTK_LABEL(error_), err.c_str());
            return;
        }
        if (n) list += "\n";
        char b[128];
        std::snprintf(b, sizeof b, "%s  %s Hz  offset %d", modeName(static_cast<ModeId>(i)),
                      group(c.modes[static_cast<size_t>(i)].dialHz).c_str(), c.modes[static_cast<size_t>(i)].offsetHz);
        list += b;
        ++n;
    }
    if (n == 0) return;

    GtkWidget* dlg = gtk_message_dialog_new(GTK_WINDOW(win_), GTK_DIALOG_MODAL, GTK_MESSAGE_WARNING, GTK_BUTTONS_YES_NO,
                                            "Transmit %d mode%s?", n, n == 1 ? "" : "s");
    gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(dlg),
                                             "%s\nVGA %d dB, power %.0f dB, amp %s, every %d min.", list.c_str(),
                                             c.txVgaDb, c.powerDb, c.ampOn ? "ON" : "off", c.intervalMin);
    gtk_dialog_set_default_response(GTK_DIALOG(dlg), GTK_RESPONSE_NO);
    const int resp = gtk_dialog_run(GTK_DIALOG(dlg));
    gtk_widget_destroy(dlg);
    if (resp != GTK_RESPONSE_YES) return;

    if (!engine_.start(c, err)) {
        gtk_label_set_text(GTK_LABEL(error_), err.c_str());
        return;
    }
    gtk_label_set_text(GTK_LABEL(error_), "");
    if (previewTimer_) {
        g_source_remove(previewTimer_);
        previewTimer_ = 0;
    }
    requestPreview();
    wasRunning_ = true;
    gtk_window_set_urgency_hint(GTK_WINDOW(win_), FALSE);
    setRunningUi(true);
}

void App::onStop()
{
    engine_.stop();
    wasRunning_ = false;
    setRunningUi(false);
}

void App::onProbe()
{
    std::string text, err;
    if (engine_.probe(text, err)) {
        gtk_label_set_text(GTK_LABEL(device_), text.c_str());
        gtk_label_set_text(GTK_LABEL(error_), "");
    } else {
        gtk_label_set_text(GTK_LABEL(device_), "HackRF not found");
        gtk_label_set_text(GTK_LABEL(error_), err.c_str());
    }
}

void App::onSaveWav()
{
    std::string err;
    ModeBurstSpec spec = previewSpec();
    if (!modeReady(spec.mode, err)) return;
    GtkWidget* dlg = gtk_file_chooser_dialog_new("Save test WAV", GTK_WINDOW(win_), GTK_FILE_CHOOSER_ACTION_SAVE, "_Cancel",
                                                 GTK_RESPONSE_CANCEL, "_Save", GTK_RESPONSE_ACCEPT, nullptr);
    gtk_file_chooser_set_do_overwrite_confirmation(GTK_FILE_CHOOSER(dlg), TRUE);
    char name[64];
    std::snprintf(name, sizeof name, "%s_beacon_test.wav", modeName(spec.mode));
    for (char* p = name; *p; ++p) *p = static_cast<char>(g_ascii_tolower(*p));
    gtk_file_chooser_set_current_name(GTK_FILE_CHOOSER(dlg), name);
    if (gtk_dialog_run(GTK_DIALOG(dlg)) == GTK_RESPONSE_ACCEPT) {
        gchar* file = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(dlg));
        bool ok = false;
        try {
            const auto audio = modeAudio(spec);
            const double period = modeInfo(spec.mode).slotted ? modeInfo(spec.mode).slotSeconds
                                                              : audio.size() / static_cast<double>(iq::kAudioRate) + 1.0;
            std::vector<float> padded(static_cast<size_t>(std::lround(period * iq::kAudioRate)), 0.0f);
            const size_t lead = modeInfo(spec.mode).slotted ? static_cast<size_t>(iq::kAudioRate / 2) : 0;
            for (size_t i = 0; i < audio.size() && lead + i < padded.size(); ++i) padded[lead + i] = audio[i];
            ok = writeWav16(file, padded, iq::kAudioRate);
        } catch (...) { ok = false; }
        gtk_label_set_text(GTK_LABEL(error_), ok ? "" : "Could not write the WAV file");
        g_free(file);
    }
    gtk_widget_destroy(dlg);
}

void App::onTimer()
{
    if (closing_) return;
    const double now = utcNowSeconds();
    gtk_label_set_text(GTK_LABEL(utc_), ("UTC " + utcClock(now)).c_str());

    const BeaconStatus st = engine_.status();
    const char* state = "STOPPED";
    const char* cls = nullptr;
    switch (st.state) {
    case BeaconState::Preparing: state = "PREPARING"; break;
    case BeaconState::Waiting: state = "WAITING"; cls = "wait"; break;
    case BeaconState::Transmitting: state = "TX ON AIR"; cls = "tx"; break;
    case BeaconState::Error: state = "ERROR"; cls = "err"; break;
    default: break;
    }
    char stateBuf[64];
    if (st.state == BeaconState::Transmitting && !st.currentModeName.empty()) {
        std::snprintf(stateBuf, sizeof stateBuf, "TX ON AIR %s", st.currentModeName.c_str());
        state = stateBuf;
    } else if (st.state == BeaconState::Waiting && !st.currentModeName.empty()) {
        std::snprintf(stateBuf, sizeof stateBuf, "WAITING %s", st.currentModeName.c_str());
        state = stateBuf;
    }
    if (st.watchdogTripped) { state = st.txNotConfirmedOff ? "WATCHDOG - UNPLUG HACKRF" : "TX WATCHDOG TRIPPED"; cls = "err"; }
    if (st.engineHung) { state = "STUCK - RESTART APP"; cls = "err"; }
    gtk_label_set_text(GTK_LABEL(state_), state);
    setClass(state_, cls);

    char b[192];
    if (st.state == BeaconState::Waiting && st.nextTxUtc > 0) {
        const int left = std::max(0, static_cast<int>(std::ceil(st.nextTxUtc - now)));
        std::snprintf(b, sizeof b, "Next %s in %d:%02d (%s UTC) \u00b7 sent %d",
                      st.currentModeName.empty() ? "TX" : st.currentModeName.c_str(), left / 60, left % 60,
                      utcClock(st.nextTxUtc).c_str(), st.txCount);
    } else if (st.state == BeaconState::Transmitting) {
        std::snprintf(b, sizeof b, "Transmitting %s %.1f / %.1f s",
                      st.currentModeName.empty() ? "" : st.currentModeName.c_str(), st.progress * st.txDuration,
                      st.txDuration);
    } else if (st.watchdogTripped) {
        std::snprintf(b, sizeof b, "%s", st.txNotConfirmedOff ? "Unplug the HackRF / switch the PA off now."
                                                             : "TX forced off. Click Start to resume.");
    } else {
        b[0] = 0;
    }
    gtk_label_set_text(GTK_LABEL(next_), b);
    if (!st.deviceText.empty()) gtk_label_set_text(GTK_LABEL(device_), st.deviceText.c_str());
    if (!st.lastError.empty()) gtk_label_set_text(GTK_LABEL(error_), st.lastError.c_str());

    view_.setPlayback(st.state == BeaconState::Transmitting, st.progress, st.nextTxUtc);
    gtk_label_set_text(GTK_LABEL(viewStatus_), view_.statusLine().c_str());
    setClass(viewStatus_, view_.mode() == Spectrum3D::Mode::Live ? "tx" : nullptr);

    if (wasRunning_ && st.state == BeaconState::Error) {
        engine_.stop();
        wasRunning_ = false;
        setRunningUi(false);
        if (st.watchdogTripped) {
            gtk_window_set_urgency_hint(GTK_WINDOW(win_), TRUE);
            gdk_display_beep(gdk_display_get_default());
        }
    }
}

void App::shutdown()
{
    if (closing_) return;
    closing_ = true;
    saveSettings();
    engine_.emergencyOff();
    engine_.stop();
    engine_.emergencyOff();
    preview_.reset();
}

namespace {
App* g_app = nullptr;

void crashHandler(int sig)
{
    BeaconEngine::emergencyOffAll();
    std::signal(sig, SIG_DFL);
    std::raise(sig);
}

gboolean onQuitSignal(gpointer)
{
    if (g_app) BeaconEngine::emergencyOffAll();
    gtk_main_quit();
    return G_SOURCE_REMOVE;
}
}  // namespace

int main(int argc, char** argv)
{
    gtk_init(&argc, &argv);
    for (int s : {SIGSEGV, SIGABRT, SIGFPE, SIGILL, SIGBUS}) std::signal(s, crashHandler);
    for (int s : {SIGINT, SIGTERM, SIGHUP}) g_unix_signal_add(s, onQuitSignal, nullptr);

    auto app = std::make_unique<App>();
    g_app = app.get();
    app->build();
    gtk_main();
    app->engine().emergencyOff();
    app->engine().stop();
    g_app = nullptr;
    app.reset();
    return 0;
}
