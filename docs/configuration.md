# Configuration

HackRF QO-100 FT8 Beacon stores its settings in:

```
~/.config/qo100-ft8-beacon/settings.ini
```

(`g_get_user_config_dir()`, so `XDG_CONFIG_HOME` is honoured if you set
it.) The file is written whenever a control changes, and read at start.
You can edit it by hand while the app is closed. Invalid keys fall back
to the compiled defaults.

## Callsign

G0TTV / JO02 are compiled defaults only (`kDefaultFtxMessage` and
`kDefaultTextMessage` in `src/Modes.h`). To use your own call and
locator, either edit the two message boxes in the GUI or set:

```ini
[msg]
ftx=CQ M0ABC IO91
text=CQ CQ DE M0ABC M0ABC IO91 K
```

`ftx` is used by FT8, FT4 and FT2. `text` is used by CW, RTTY and JTTY.
There is no separate callsign field. The window title still shows
`QO-100 Beacon - G0TTV JO02`; that string is not read from this file.

## File layout

```ini
[ui]
theme=system          ; system | dark | light  (System follows the desktop)
preview_mode=0        ; 0=FT8 … 5=RTTY, which mode the spectrogram previews

[tx]
vga=42                ; HackRF TX VGA, 0–47 dB
amp=false             ; RF amp
lo_offset=true        ; required for Start
interval=5            ; minutes, 1–30
cutoff=15             ; TX watchdog seconds, 5–60
power_db=0            ; digital amplitude, 0 to -30
slot=0                ; 0=even, 1=odd, 2=any

[msg]
ftx=CQ G0TTV JO02
text=CQ CQ DE G0TTV G0TTV JO02 K

[FT8]
enabled=true          ; only FT8 defaults to true on a first start
dial=2400040000
offset=1900

[FT4]
enabled=false
dial=2400050000
offset=1900
```

The same `enabled` / `dial` / `offset` keys exist for `FT2`, `JTTY`,
`CW` and `RTTY`. Dials are in hertz.

An older `ui/dark=0/1` key, if `ui/theme` is absent, is treated as Light
or Dark.

Theme System follows the GTK theme name (including Xfce xsettings
`Net/ThemeName` on MX Linux), `gtk-application-prefer-dark-theme`,
`GTK_THEME`, and the GNOME color-scheme, and updates if the desktop
theme changes. Dark and Light pin Adwaita.
