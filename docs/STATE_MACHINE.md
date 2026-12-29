# State Machines & Transition Invariants

Documentación de todos los estados posibles, transiciones y garantías invariantes de los 4 módulos del repositorio.

---

## 1. `media-pill`

### 1.1 Pill de Taskbar (`g_tb_hwnd`)
```mermaid
stateDiagram-v2
    [*] --> HiddenInit
    HiddenInit --> IdleNoPlayer: layout_taskbar()
    HiddenInit --> FullscreenHidden: is_fullscreen_on()
    IdleNoPlayer --> ActivePlaying: GSMTC session Playing
    IdleNoPlayer --> ActivePaused: GSMTC session Paused
    ActivePlaying --> ActivePaused: Play/Pause
    ActivePaused --> ActivePlaying: Play/Pause
    ActivePlaying --> TrackTransition: tk changed
    ActivePaused --> TrackTransition: tk changed
    TrackTransition --> ActivePlaying: new cover & lyrics arrive (crossfade)
    TrackTransition --> ActivePaused: paused while fetching
    ActivePlaying --> IdleNoPlayer: session closed
    ActivePaused --> IdleNoPlayer: session closed
    ActivePlaying --> FullscreenHidden: fullscreen detected
    ActivePaused --> FullscreenHidden: fullscreen detected
    IdleNoPlayer --> FullscreenHidden: fullscreen detected
    FullscreenHidden --> ActivePlaying: exit fullscreen (resume FFT)
    FullscreenHidden --> ActivePaused: exit fullscreen
    FullscreenHidden --> IdleNoPlayer: exit fullscreen
```
**Invariantes clave:**
- Mientras `snap.available == true`, el ancho de `g_tb_hwnd` es **estrictamente constante** (`6 + LYR_BOX_W + 10 + 32 + 8 + TB_TEXT_W + 8 + VIS_AREA_W + 6 = 456 px`), independientemente de si la letra está cargando, en intro instrumental o cambiando de renglón.
- El alto es siempre `TB_H = 44 px` (centrado en taskbar de `48 px`).
- En `FullscreenHidden`, la FFT se pausa (`g_vis_paused = true`) y el timer baja a `500 ms`.
- El texto usa **`g_theme.taskbar_dark`** (`SystemUsesLightTheme`), nunca `AppsUseLightTheme`.

### 1.2 Visor Popup (`g_hwnd`)
```mermaid
stateDiagram-v2
    [*] --> Closed
    Closed --> Opening: Click taskbar pill OR Ctrl+Alt+M
    Opening --> Open: open_tr.progress == 1
    Open --> Seeking: MouseDown seekbar
    Seeking --> Open: MouseUp seekbar (cmd=4)
    Open --> Closing: Click pill / X / HIDE_MS elapsed / fullscreen
    Opening --> Closing: Click pill / X
    Closing --> Opening: Click pill / Ctrl+Alt+M
    Closing --> Closed: progress <= 0.004 (close_rt)
```
**Invariantes clave:**
- **Nunca** se abre desde `VK_MEDIA_*` ni cambios de pista.
- Siempre `popup.Bottom <= taskbar.Top` (10 px de separación) y dentro de `mi.rcWork`.
- Si hay letra activa, la altura anima suavemente entre `MED_H (112)` y `MED_H_LYR (138)` manteniendo anclado el borde inferior (`g_bottom_anchor_y`).

### 1.3 Máquina de estados de Portada (`gsmtc_worker` + `Surface::draw_art`)
```mermaid
stateDiagram-v2
    [*] --> NoCover
    NoCover --> FetchingFresh: track_changed (retries=16)
    HasCover --> SameAlbumKeep: track_changed && same_album
    HasCover --> PollingNewAlbum: track_changed && !same_album (prev_hash saved, keep old bitmap)
    PollingNewAlbum --> PollingNewAlbum: stale bytes (bh == prev_hash) or empty (retries > 1)
    PollingNewAlbum --> Crossfading: bh != prev_hash (thumb_gen++)
    PollingNewAlbum --> HasCover: retries == 1 && !empty (genuine shared cover)
    PollingNewAlbum --> NoCover: retries == 1 && empty
    FetchingFresh --> Crossfading: !empty (thumb_gen++)
    FetchingFresh --> NoCover: retries == 0
    Crossfading --> HasCover: art_fade == 1.0 (release prev_art_bmp)
```

### 1.4 Máquina de estados de Letras (`lyrics_worker`)
```mermaid
stateDiagram-v2
    [*] --> Empty
    Empty --> Fetching: track_changed (lk_key)
    Fetching --> LoadedNoLine: LRCLIB ok, t < lines[0].at_s (intro)
    Fetching --> LoadedActive: LRCLIB ok, t >= lines[0].at_s
    Fetching --> Empty: no syncedLyrics / network error
    LoadedNoLine --> LoadedActive: live_pos_ms advances past lines[0]
    LoadedActive --> LoadedActive: next line (alpha crossfade)
    LoadedActive --> Fetching: track_changed OR dur_s upgraded 0 -> >10s
    LoadedNoLine --> Fetching: track_changed OR dur_s upgraded 0 -> >10s
```

### 1.5 Visualizador WASAPI (`visualizer_worker`)
```mermaid
stateDiagram-v2
    [*] --> Closed
    Closed --> Opening: !g_vis_paused
    Opening --> Capturing: endpoint + format valid (Float32/PCM16/24/32)
    Opening --> Closed: error (sleep 220ms)
    Capturing --> Paused: g_vis_paused == true (ac->Stop, zero bands)
    Paused --> Capturing: g_vis_paused == false && !dev_changed
    Paused --> Rebinding: g_vis_paused == false && dev_changed
    Capturing --> Rebinding: OnDefaultDeviceChanged / FAILED(hr) / quiet 2s & better endpoint
    Rebinding --> Opening: release COM & sleep 60ms
    Capturing --> [*]: g_stop_worker
```

---

## 2. `volume-pill` + `OSD`

### 2.1 Volume Pill (`g_hwnd`)
```mermaid
stateDiagram-v2
    [*] --> Hidden
    Hidden --> OpeningCollapsed: VK_VOLUME_* / external vol change / Ctrl+Alt+V
    OpeningCollapsed --> Collapsed: open_tr == 1
    Collapsed --> Expanded: click chevron / Ctrl+Alt+V
    Expanded --> Collapsed: click chevron / Ctrl+Alt+V
    Collapsed --> DragMaster: MouseDown master
    DragMaster --> Collapsed: MouseUp
    Expanded --> DragSession: MouseDown session slider
    DragSession --> Expanded: MouseUp
    Expanded --> DragBrightness: MouseDown monitor slider
    DragBrightness --> Expanded: MouseUp
    Expanded --> DeviceAction: click output row / BT link button
    DeviceAction --> Expanded: rebind / BT KSProperty + refresh
    Collapsed --> Closing: HIDE_MS (1800ms) idle
    Expanded --> Closing: HIDE_MS idle
    Closing --> OpeningCollapsed: volume key / hover
    Closing --> Hidden: progress <= 0.004 (close_rt)
```
**Invariantes clave:**
- El relleno `block-meter` siempre se recorta con `PushAxisAlignedClip` a `[0, fill_w] × [0, 48]`.
- Cero `chime()` / sonido de feedback al ajustar volumen.
- Si `g_osd_hwnd` se muestra mientras `volume-pill` está visible, `g_osd_base_y` se desplaza arriba de `volume-pill` (`vol_h + 10 px`).

### 2.2 OSD Toast (`g_osd_hwnd`)
```mermaid
stateDiagram-v2
    [*] --> Hidden
    Hidden --> ShowingDevice: OnDefaultDeviceChanged (external, non-duplicate)
    Hidden --> PendingLock: WM_KEYUP VK_CAPITAL / VK_NUMLOCK / VK_SCROLL
    PendingLock --> ShowingLock: Timer 3 (20ms) reads GetKeyState() & 1
    ShowingDevice --> ShowingDevice: new device switch (replace text + restart timer)
    ShowingDevice --> ShowingLock: lock key pressed
    ShowingLock --> ShowingDevice: device switch
    ShowingLock --> Closing: OSD_HIDE_MS (1800ms)
    ShowingDevice --> Closing: OSD_HIDE_MS (1800ms)
    Closing --> Hidden: progress <= 0.004 (close_rt)
```
**Invariantes clave:**
- Los textos de salida siempre son cortos (`Headphones`, `Speakers`, `Bluetooth`), clasificados vía `PKEY_AudioEndpoint_FormFactor` (`3`/`5` → `Headphones`).
- Cambios hechos dentro del menú expandido de `volume-pill` no disparan OSD duplicado.

---

## 3. `spotlight` (`g_hwnd`)
```mermaid
stateDiagram-v2
    [*] --> Hidden
    Hidden --> Opening: Win key tap (no modifier, no drag)
    Opening --> OpenEmpty: open_tr == 1 (query empty)
    OpenEmpty --> TypingLocal: WM_CHAR (calc / sys / 9 folders / settings / apps)
    TypingLocal --> WaitingEverything: query >= 3 chars && !calc (async ev_worker)
    WaitingEverything --> ShowingMerged: WM_USER+43 (matching gen)
    WaitingEverything --> TypingLocal: new keystroke (gen++, stale ignored)
    ShowingMerged --> OpenEmpty: Esc (when query non-empty)
    TypingLocal --> OpenEmpty: Esc (when query non-empty)
    ShowingMerged --> Launching: Enter / Click / Context Menu
    TypingLocal --> Launching: Enter / Click / Context Menu
    Launching --> Closing: start_close()
    OpenEmpty --> Closing: Esc / WA_INACTIVE
    TypingLocal --> Closing: WA_INACTIVE
    ShowingMerged --> Closing: WA_INACTIVE
    Closing --> Hidden: progress <= 0.004 (close_rt)
```
**Invariantes clave:**
- `g_height` y `g_res_fade` usan **el mismo resorte** (`critical`, `omega = 26, zeta = 1.0`).
- `ev_ipc::search()` **nunca** corre en el hilo UI.

---

## 4. `cuotas-ia` (`g_hwnd` + `g_hover_hwnd`)
```mermaid
stateDiagram-v2
    [*] --> TrayIdle
    TrayIdle --> FetchingOC: start / 60s / manual refresh
    TrayIdle --> FetchingAG: start / 10m / manual refresh (only if ag-* selected)
    FetchingOC --> TrayUpdated: apply_rows + record_sample + check turn() alert
    FetchingAG --> TrayUpdated: apply_rows + record_sample + check turn() alert
    TrayUpdated --> TrayIdle: update ring icons (+ optional balloon)
    TrayIdle --> HoverPending: cursor enters icon 1 or 2
    HoverPending --> TrayIdle: cursor leaves < 220ms
    HoverPending --> HoverShown: cursor stays >= 220ms
    HoverShown --> HoverClosing: cursor leaves
    HoverClosing --> TrayIdle: progress <= 0.004
    TrayIdle --> PopupShown: left-click icon 1 or 2 (hides hover)
    HoverShown --> PopupShown: left-click icon
    PopupShown --> PopupShown: select limit (saves config.json, refreshes chart & tray)
    PopupShown --> PopupShown: click "actualizar"
    PopupShown --> PopupClosing: Esc / WA_INACTIVE / click icon again
    PopupClosing --> TrayIdle: progress <= 0.004
```
**Invariantes clave:**
- `POP_W = 480`, `POP_H = 648` (los 7 slots nunca pisan el footer `POP_H - 50`).
- `agy.exe` nunca se ejecuta si ninguno de los 2 slots empieza con `ag-`.
- Alerta `turn()` solo se emite una vez al cruzar `>= 90%` usado o al bajar por debajo de `was / 2`.
- Config y DB conservan el esquema exacto de `cuotas-ia-bar` (`%APPDATA%\cuotas-ia-bar\config.json` y `%USERPROFILE%\.local\state\cuotas-ia\history.db`).
