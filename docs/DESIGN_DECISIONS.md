# Design Decisions & User Invariants

Este documento preserva **todas las decisiones de diseño e invariantes** pedidas explícitamente por el usuario para que ningún cambio futuro las rompa ni las revierta.

---

## 1. Arquitectura general
- **1 solo ejecutable nativo C++20: `cplusplushell.exe`** (~800 KB, ~63 MB RAM, sin Electron, sin navegador, sin Cargo/Rust), con los 5 módulos aislados en hilos de UI independientes dentro del mismo proceso:
  - `spotlight` — lanzador (`Win`), apps, carpetas comunes, ajustes, calculadora, sistema y búsqueda Everything.
  - `volume-pill` — control de volumen maestro, mixer por app, brillo DDC/CI, selector/conexión Bluetooth y ventana OSD (`F8` / Caps/Num/Scroll Lock).
  - `media-pill` — widget de taskbar + visor emergente + FFT WASAPI + letras sincronizadas LRCLIB.
  - `cuotas-ia` — 2 íconos de anillo (o porcentaje) en bandeja del sistema (OpenCode Go + Antigravity), migrado del repo separado `cuotas-ia` (eliminado).
  - `settings` — panel nativo buscable con secciones para personalizar cada módulo en vivo (`%APPDATA%\PlasmaAudioPill\settings.json` + broadcast `PlasmaSettingsChanged`).
- **Build & deploy**: `build.ps1` compila `cplusplushell.exe` + el helper opcional `taskbar-tweaks.exe` / `taskbar-tap.dll` en `dist/`; `scripts/install.ps1` instala en `%LOCALAPPDATA%\Programs\cplusplushell\`, limpia instalaciones legacy y registra una única entrada `cplusplushell` en `HKCU\...\Run`.
- **Sincronía de letras**: `media_lyrics_offset_ms` tiene default **`+350 ms`** (configurable de `-1500` a `+1500 ms` en Settings) y `g_tb_verse_p` / `g_verse_p` usan `omega = 28, zeta = 0.94` (~90 ms) para que cada verso aparezca justo cuando empieza a cantar el artista.

---

## 2. Estilo visual (elegido vía selector HTML)
- **Material**: `obsidian-flat` — superficie sólida nítida (`#141519` en oscuro / `#FFFFFF` en claro), borde hairline de 1 px (`RIM_DARK = 0.13`, `RIM_LIGHT = 0.12`), **`apply_acrylic(..., 0)`** (sin ruido ni doble borde).
- **Esquinas**: `win11-8` — `R_CARD = 8.0f`, `R_ITEM = 6.0f`, `R_MEDIA = 6.0f`, `R_THUMB = 5.0f`, coincidiendo **1:1** con `DWMWCP_ROUND` de Windows 11 para evitar puntas redondeadas dobles.
- **Animaciones**: `smooth-playful` inspirado en `fursonek/smooth`:
  - Curvas `ease_fluent_in(0.16, 1.0, 0.3, 1.0)` y `ease_fluent_out(0.4, 0.0, 0.85, 1.0)`.
  - Presets de resorte: `follow`, `emerge`, `sink`, `bounce`, `verse`, `feedback`.
  - **Excepción intencional en `spotlight`**: `g_height` y `g_res_fade` usan resorte críticamente amortiguado (`omega = 26, zeta = 1.0`) y `open_dur = 0.16 s` para que altura, fade y resultados se muevan **en perfecta sincronía** sin desfase ni rebote.
- **Color de acento compartido desde la carátula**:
  - `media-pill` persiste el último color dominante extraído en `%APPDATA%\PlasmaAudioPill\accent.txt` (`#RRGGBB`).
  - Los 4 módulos leen `accent.txt` (caché por `mtime`), conservan siempre el último color aunque se pause o reinicie, y solo caen al acento de Windows si `accent.txt` aún no existe.
  - **No** se modifica `HKCU\...\DWM\AccentColor` para evitar flicker global en Explorer/Chrome.

---

## 3. `media-pill`
- **No abrir automáticamente el visor** al presionar `VK_MEDIA_PLAY_PAUSE`, `VK_MEDIA_NEXT_TRACK` o `VK_MEDIA_PREV_TRACK` ni al cambiar/pausar canción.
- **Abrir el visor SOLO** al hacer clic en la pill de media (o `Ctrl+Alt+M`).
- **Posición del visor**: centrado horizontalmente **arriba de la pill de media** (10 px sobre la taskbar; o debajo si la taskbar está arriba).
- **Estilo del visor**: `cover-bleed` — carátula difuminada/velada cubriendo toda la tarjeta con gradiente oscuro de lectura, texto blanco de alto contraste, botón Play/Pause en cápsula, barra de progreso y timestamps tabulares en color de la carátula.
- **Letras sincronizadas (`.lrc` vía `lrclib.net`)**:
  - **Ubicación**: **a la izquierda de la portada**, dentro de la pill de la taskbar (`align = trailing`).
  - **Sin ícono `♪`**: solo texto limpio.
  - **Priorizar 2 renglones**: caja fija compacta (`LYR_BOX_W = 176 px`, `TB_H = 44 px`) con `text_wrap` para que frases largas bajen a 2 renglones sin invadir la taskbar.
  - **Cero parpadeo y cero salto**: el ancho de la pill de taskbar es **constante** mientras haya un reproductor activo (`compute_tb_width(snap.available)`), con el bloque visual **anclado a la derecha** y `cur_tw` animado suavemente con `Spring::follow` (`38..340 px`). Así:
    - Los títulos largos (`TB_TEXT_W = 340 px`) se ven completos sin cortarse.
    - Los títulos cortos (ej. *Trigal / Sandro*) no dejan hueco muerto contra la wave.
    - Al cambiar de canción o llegar la primera letra, `SetWindowPos` y `resize()` no se disparan (**0 px de jitter**).
    - Render a refresco nativo del monitor (`ui::refresh_interval_ms()`), caché de `measure()`, y `WICBitmapInterpolationModeNearestNeighbor` para extraer el color promedio 20×20 sin stutter.
    - **Crossfade de portada** (`prev_art_bmp` → `art_bmp`) y transición suave de color de acento (`g_tb_ac_*`).
  - **Nitidez**: coordenadas alineadas a píxel entero (`floorf()`), sin desplazamiento fraccional vertical en la letra de la taskbar.
  - **Anti-rewind GSMTC**: si el reproductor (ej. Spotifast) repite el mismo `Position` / `LastUpdatedTime` mientras reproduce, se mantiene la extrapolación monotónica local. También se compensa el tiempo transcurrido desde `tl.LastUpdatedTime()` y se re-consulta LRCLIB cuando llega la duración real.
- **Portadas al cambiar rápido de canción**:
  - Hash de bytes (`hash_bytes`) + comparación con `props.AlbumTitle()`: si es otro álbum y el reproductor todavía sirve los bytes de la portada anterior, se **ignora y reintenta cada 220 ms** (hasta ~3,5 s) mientras se mantiene la portada anterior con crossfade limpio hasta que llega la nueva.
- **Visualizador FFT WASAPI**:
  - Re-enlaza automáticamente al cambiar dispositivo de salida (`IMMNotificationClient::OnDefaultDeviceChanged` o `AUDCLNT_E_DEVICE_INVALIDATED`).
  - Soporta `WAVE_FORMAT_EXTENSIBLE` (float32, PCM 16/24/32-bit).
  - Mejoras de `smooth`: downmix ignorando canales mudos (auriculares 7.1), normalización en dB por banda (`SPAN = 22 dB`, `FAINT = -38 dB`, 80% propio + 20% global) y follow-the-audio-output (`IAudioMeterInformation::GetPeakValue()`).
- **Multi-reproductor**: botón switcher cuando hay más de una sesión GSMTC activa y respeto por `can_prev` / `can_next` / `can_seek`.
- **Fullscreen**: se oculta la pill y se pausa la FFT durante apps/juegos en pantalla completa en el mismo monitor.

---

## 4. `volume-pill` + OSD (`F8` / Lock Keys)
- **Estilo master row**: `block-meter` (Liquid Fill Meter) — el fondo entero de la barra de `48 px` se llena desde la izquierda con el color de acento de la carátula, recortado con `PushAxisAlignedClip` a `[0, fill_w]` (esquinas izquierdas 8 px exactas, borde derecho recto, **sin línea vertical extra**).
- **Sin sonido de feedback al ajustar volumen** (explícitamente excluido: no `chime()`).
- **Detección exacta de auriculares vs parlantes**: `PKEY_AudioEndpoint_FormFactor` (`3` = Headphones, `5` = Headset).
- **Aviso OSD en `F8` (SoundSwitch) / cambio externo de salida**:
  - Texto corto: **`Headphones`** / **`Speakers`** / **`Bluetooth`** (no nombres largos).
  - Escucha `IMMNotificationClient::OnDefaultDeviceChanged` (no compite por el hotkey `F8` con SoundSwitch) y re-enlaza automáticamente el volumen maestro.
  - No duplica el aviso cuando el cambio se hace desde el menú expandido de `volume-pill`.
- **Avisos OSD de teclas de bloqueo** (restaurados tras la migración de Rust):
  - `Caps Lock On/Off`, `Num Lock On/Off`, `Scroll Lock On/Off`, con ícono de candado cerrado/abierto (`icon_lock_state`) y barra inferior animada.
- **Bluetooth**: lista también headsets BT emparejados desconectados y permite conectar/desconectar vía `IDeviceTopology` + `IKsControl::KsProperty` (`KSPROPERTY_ONESHOT_RECONNECT` / `DISCONNECT`).

---

## 5. `spotlight`
- **Carpetas comunes rápidas** (las 9 elegidas): `Downloads`, `Documents`, `Desktop`, `GitHub`, `Pictures`, `Videos`, `Music`, `Home`, `AppData` — con alias en español e inglés y chip **`Carpeta`**.
- **Búsqueda instantánea de archivos** vía **Everything IPC** (`WM_COPYDATA` `QUERY2W`) en **hilo asíncrono** (`ev_worker` + `WM_USER+43`) para no trabar frames ni tipeo. Chip **`Archivo`** y menú contextual **“Open file location”**.
- **Transiciones sincronizadas**: altura y fade comparten resorte críticamente amortiguado (`omega = 26`), sin rebote ni desfase.

---

## 6. `cuotas-ia`
- **Compatibilidad de datos**: reutiliza `%APPDATA%\cuotas-ia-bar\config.json` y `%USERPROFILE%\.local\state\cuotas-ia\history.db` vía `winsqlite3.dll` del sistema (sin SQLite embebido).
- **Íconos de bandeja**: `ring` (blanco para OpenCode Go, 4 colores de Google para Antigravity, parte gastada tenue).
- **Estilo del popover**: `editorial-clean`, `POP_W = 480`, `POP_H = 648` (sin solapamiento del footer con los 7 slots).
- **Catálogo**: 3 de OpenCode Go (`5 horas`, `semanal`, `mensual`) + 4 de Antigravity (`gemini · semanal`, `gemini · 5 h`, `claude & gpt · sem`, `claude & gpt · 5 h`).
- **Mejoras de `smooth`**: guard de 5% transcurrido antes de predecir agotamiento, marca vertical de tiempo transcurrido (`gone`) en cada barra del selector, y alertas únicas `turn()` (≥ 90% usado o renovado).
- **Optimización**: `agy.exe` solo se ejecuta si hay un slot `ag-*` seleccionado.

---

## 7. `settings`, Estudio Visual de Media Pill, Temas A–Z y Feedback Privado
- **Ventana redimensionable y maximizable**:
  - Tamaño inicial **`1180×780`** (limitado al área útil del monitor), mínimo **`880×600`**, redimensionable desde los 8 bordes/esquinas (`WM_NCHITTEST` + grip inferior derecho) y maximizable (`□` o doble clic en barra superior).
  - Contenido responsivo: ancho máximo centrado `1220 px` y grilla de temas que pasa automáticamente de **2 a 3 columnas** cuando el ancho de contenido es `>= 1040 px`.
- **Jerarquía visual (Estudio v4)**:
  - **3 capas de superficie** para evitar monotonía visual: lienzo profundo (`#0D0F15`), sidebar más oscura (`#090B10`), tarjetas elevadas (`#161A24`) con franja lateral + badge de ícono de color distinto por dominio (Portada celeste, Textos violeta, Botones esmeralda, Barrita cian, Letras ámbar, FFT rosa, Colores coral, Caja índigo, Visor turquesa) y pozos hundidos (`#0B0E15`) para controles segmentados y steppers.
  - **Controles inconfundibles**: switches deslizantes reales para booleanos, barras segmentadas hundidas con pastilla activa para opciones exclusivas, steppers en caja con texto completo en español (**sin abreviaturas crípticas** como `Ic`, `Caj`, `S...`, `Gros.`).
  - **Vista Previa Hero**: lienzo de estudio con grilla sutil, taskbar simulada (`Fondo: Auto / Oscuro / Claro`), botón `⇄ Otra canción` y pie integrado con controles directos de `Altura`, `Margen lateral` y `Espacio entre bloques`.
- **Media Pill 100% personalizable + 47 temas A–Z**:
  - Todo lo de Media Pill (Estudio + Galería A–Z + Guardar/Borrar presets propios + Sync GitHub) vive unificado en la sección **`Media Pill`**.
  - **Regla de completitud**: cualquier tema oficial de `AudioBand/CommunityProfiles` (los 37 portados + presets Plasma + 4 showcase de visualizadores = **47 temas ordenados alfabéticamente A–Z**) se puede recrear manualmente desde el Estudio (orden/visibilidad/estilo/tamaño de botones `SPKNRL`, portada izq/centro/der + tamaño/radio/borde, tamaños de título/artista/tiempos, 5 ubicaciones de barrita interactiva, colores globales o elemento por elemento eligiendo `Seguir Global` / `Auto` / `Color de Portada` / `Color de Windows` / `Color Fijo`).
  - **Previews deterministas de ejemplo**: tanto en **Galería A–Z** como en el **Buscador global**, cada tarjeta dibuja la vista previa fiel del tema usando canciones aleatorias de **Nene Malo**, **Los Nota Lokos**, **Pibes Chorros** y **El Retutu** (nunca depende de si hay música sonando).
- **8 visualizadores FFT WASAPI (hasta 16 bandas)**:
  - Estilos: `mirror`, `monstercat` (con picos con gravedad), `wave` (área suave), `dots`, `blocks` (LED EQ retro), `spine`, `ring` (radial estilo VisBubble) y `spectrum` (desde el centro).
  - Ubicación: `right`, `left` o `behind` (ambiental detrás de toda la pill). En el Estudio cada una de las 8 tarjetas renderiza una miniatura viva del estilo.
- **Interruptor maestro por módulo**:
  - Banner grande al tope de `Media Pill`, `Volumen & OSD`, `Spotlight` y `Cuotas IA` para habilitar/deshabilitar el módulo entero en vivo. Al desactivarlo: se grisea y bloquea todo el contenido debajo, aparece badge `OFF` en la barra lateral y Windows recupera inmediatamente su comportamiento nativo (volumen/OSD original, tecla `Win` → Menú Inicio, bandeja sin íconos de Cuotas IA, sin Media Pill ni FFT).
- **Bugs e Ideas (100% privado)**:
  - **Cero telemetría, cero rastreo y cero datos personales** (ni rutas, ni nombre de usuario, ni envío en segundo plano). Solo abre plantillas oficiales de GitHub Issues en el navegador + botones locales de captura al portapapeles (*Capturar solo Media Pill* o *Recorte libre `Win+Shift+S`*) para pegar con `Ctrl+V`, y línea técnica opcional no personal visible antes de copiar.
- **Actualizador automático in-app (`common/updater.hpp`)**:
  - Chequeo silencioso solo lectura contra `releases/latest` de GitHub (12 s al iniciar + cada 6 h en el supervisor, y al abrir Settings con caché de 10 min; desactivable con `auto_check_updates`).
  - Cuando hay versión nueva: notificación nativa de Windows (`Shell_NotifyIconW` temporal que se limpia sola al cerrar/vencer) que al hacer clic abre Settings en el banner de actualización.
  - En Settings: banner superior global con progreso en vivo (`0..100%`), descarga a `%TEMP%`, **verificación criptográfica SHA-256 vía Windows CNG (`bcrypt.lib`)** contra `SHA256SUMS.txt` del Release, e instalación `/SILENT` con relanzamiento automático (`installer/cplusplushell.iss` sin `skipifsilent` en el `[Run]` principal).

---

## 8. Lecciones Técnicas Aprendidas (Win32 / Direct2D / MSVC / CI-CD)
1. **Ciclo de vida COM/Direct2D al reabrir Settings en hilos separados (`0xc0000409`)**:
   - `settings` corre en su propio hilo con `CoInitializeEx(COINIT_APARTMENTTHREADED)`. Si los objetos estáticos `g_surf` / `g_eng` (D2D/DWrite/WIC) quedan vivos tras `CoUninitialize()`, al abrir Settings por segunda vez se reusan proxies COM inválidos y el proceso crashea.
   - **Regla**: siempre llamar `g_surf.reset_all(); g_eng.shutdown();` **antes** de `CoUninitialize()` al salir de `run_settings_module`.
2. **Desbordes silenciosos en `swprintf_s` / `sprintf_s` bajo MSVC (`STATUS_STACK_BUFFER_OVERRUN`)**:
   - Las funciones `_s` de MSVC disparan `__fastfail` (`0xc0000409`) cuando el texto formateado supera el tamaño del buffer (ej. un texto de 79 caracteres en `wchar_t buf[64]`).
   - **Regla**: dimensionar con holgura todos los buffers de etiquetas UI (`[160]`+) y auditar longitudes máximas tras cada cambio de copy.
3. **Cálculo de `g_scroll_max` en viewports con encabezado scrolleable**:
   - Si el encabezado de sección (`hdr_off`) scrollea junto con el contenido dentro del mismo viewport clipeado, omitir `hdr_off` en `g_scroll_max` recorta exactamente los últimos `~hdr_off` píxeles del final de cada sección.
   - **Regla**: `g_scroll_max = std::max(0.0f, hdr_off + content_h + bottom_pad - view_h)`.
4. **Ventanas Win32 sin bordes redimensionables + maximizables en Direct2D**:
   - Usar `WS_POPUP | WS_THICKFRAME | WS_MINIMIZEBOX | WS_MAXIMIZEBOX | WS_SYSMENU` + `CS_DBLCLKS`.
   - En `WM_NCCALCSIZE` (con `wp == TRUE`), devolver `0` y, si `IsZoomed(hwnd)`, ajustar `ncp->rgrc[0]` a `MONITORINFO.rcWork` para no quedar debajo de la barra de tareas.
   - En `WM_SIZE`, llamar `g_surf.resize(nw, nh)`, quitar esquinas redondeadas (`DWMWCP_DONOTROUND`, `r_card = 0`) cuando está maximizada y recalcular `rebuild_layout()`.
5. **Inno Setup 6 y acentos UTF-8**:
   - Inno Setup NO interpreta escapes estilo C (`\u00e1`) y los muestra literales en el instalador. Guardar `installer/cplusplushell.iss` en **UTF-8 con BOM** y caracteres literales (`automáticamente`).
6. **CI/CD automático con auto-versionado y auto-tag (`.github/workflows/release.yml`)**:
   - `build.ps1` localiza `vcvars64.bat` vía `vswhere.exe` (compatible tanto con VS Build Tools local como con `windows-latest` en GitHub Actions).
   - El workflow calcula SemVer según Conventional Commits (`fix:` patch, `feat:` minor, `BREAKING CHANGE`/`!:` major), evita duplicados si `HEAD` ya tiene tag `v*.*.*`, genera `cplusplushell-Setup-vX.Y.Z.exe` + `cplusplushell-portable-vX.Y.Z.zip` + `SHA256SUMS.txt`, pushea el tag y crea el GitHub Release.
   - `paths-ignore` excluye `docs/**`, `README.md`, `LICENSE` y `.github/ISSUE_TEMPLATE/**` para que commits de documentación no disparen releases innecesarios.
7. **Verificación E2E y visual (`scripts/verify-e2e.ps1`)**:
   - Verificar siempre la UI con capturas reales sin ventanas superpuestas (normal + maximizado) además de los 39 checks automatizados.
   - En PowerShell, un script que termina con éxito sin `exit 0` explícito puede dejar un `$LASTEXITCODE` previo de un comando nativo anterior; validar siempre la salida real o salir explícitamente.
