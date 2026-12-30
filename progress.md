# Top Spin (Xbox) -> PC nativo: estado del proyecto

Archivo de traspaso entre sesiones. Leer esto primero al retomar.

## Objetivo del usuario
- Portar *Top Spin* (Xbox original, USA, TitleID 4D530035, XDK 5558) a PC para jugar **sin emulador**.
- **Criterio de "listo" (definido por el usuario, 2026-12-01): poder jugar partidos de EXHIBICIÓN completos JUGADOR VS
  JUGADOR** (menú -> exhibición -> 2 controles -> partido -> resultado -> volver al menú), con imagen, sonido y fluidez como el original. El usuario recién
  juega cuando esté listo; el orden interno de trabajo lo decide Claude (ver "Plan maestro").
- **Foco aclarado por el usuario (2026-12-01): JUGADOR VS JUGADOR** (2 controles locales, cámara/HUD de 2 jugadores),
  **solo jugadores hombres**, todas las canchas, y la visual del gameplay (gráficos del partido, cámaras, HUD,
  repeticiones), más sonido y fluidez. No gastar tiempo ni tokens en: jugador vs CPU, jugadoras (personajes femeninos),
  dificultad de la CPU. Esas cosas van a la **segunda etapa** junto con el resto de modos.
- Resto de modos (Custom Tournament, Career, Multiplayer, Tennis School, Shop/PlayerCreator): **segunda etapa**, al final.
- El usuario NO quiere usar ni parchear xemu. (Parche previo a xemu: `Documents\Otros\XEmu\xemu.exe`,
  original en `xemu.original.exe`; irrelevante para el port.)
- Usar la skill REA (`rea:reverse-engineer-anything`) + Ghidra (`tools/ghidra_12.2_PUBLIC`, GHIDRA_INSTALL_DIR ya configurado).
- Responder en español, breve.

## Enfoque elegido
Cargador nativo + HLE (como Cxbx-Reloaded pero a medida): el código x86 original del juego corre
nativo en un proceso Windows de 32 bits; se reemplazan kernel y librerías XDK (D3D8, DSound/XACT,
XPP/controles, XMV videos) por equivalentes PC (D3D11, XAudio2, XInput). Sin assets en el exe:
lee el disco extraído.

## Plan maestro (2026-12-01) — RETOMAR ACÁ
Estado de partida: Menu -> exhibición -> partido funciona y se juega (etapas 1-3 + salto de XBE). Observado por el usuario:
faltan imágenes/pantallas, no hay sonido, va lento/sin fluidez, a veces faltan frames o partes de personajes.
Orden elegido por dependencias (lo que cambia la base va primero para no rehacer trabajo; cada fase cierra con su
verificación automática):

**F1. Banco de pruebas automático (base para todo lo demás)**
- Guion de input que juegue un partido de exhibición COMPLETO sin intervención (sacar, devolver, mover; 1 set corto) y
  vuelva al menú; detectar cuelgues (watchdog por frames), crashes y draws/funciones no soportadas.
- Matriz de exhibición **jugador vs jugador (2 controles simulados, hombres)**: todas las canchas (los 4 Grand Slam y las
  demás sedes/tipos de venue), singles (dobles 2 vs 2 humanos si sale gratis). Sin mujeres ni vs CPU.
- Salidas por corrida: hoja de capturas, fps/tiempos por frame (TOPSPIN_PROFILE), contadores de draws fallidos/salteados,
  funciones XDK no implementadas. Sirve de regresión para F2-F6.

**F2. Pipeline de vértices en GPU + fluidez (cambia la base del renderer: va antes de pulir gráficos)**
- Espejar los vertex/index buffers del juego como buffers D3D11 persistentes con detección de cambios (protección de
  páginas o hash), y leer los formatos Xbox en el vertex shader (buffer crudo + decodificación en HLSL: NORMSHORT,
  NORMPACKED3, D3DCOLOR, etc.) en vez de convertir en CPU por draw.
- Caché de shaders compilados en disco (sin tirones), menos cambios de estado/Map por draw, validación de texturas sin
  VirtualQuery por bind (marcar memoria escrita).
- Ritmo de frames: Swap/VBlank como la Xbox (60 Hz / presentation interval del juego), sin esperas extra del host.
- Meta: 60 fps estables en partido con margen; perfil por frame sin picos.

**F3. Gráficos completos y correctos (auditoría pantalla por pantalla con F1)**
- Pipeline fijo de transformación/iluminación (FVF sin RHW, ej. 0x102; D3DTS Xbox a verificar: VIEW=0, PROJ=1,
  TEX0-3=2-5, WORLD=6-9), luces/material si aparecen.
- Faltantes: cubemaps (reflejos), texturas P8 con paleta, YUV, volúmenes, niebla, Z-bias/polygon offset, stencil, Clear con
  rects, formatos de render target y depth como textura (sombras), modos de textura dot/HILO, PSTextureModes por render
  state, point sprites, multisample/flicker filter si aplica.
- Revisar personajes (partes faltantes), público (silueta oscura), iluminación general, HUD/marcador, repeticiones.
- Métodos NV2A del push buffer que aparezcan sin manejar.

**F4. Sonido**
- Backend XAudio2: DirectSound buffers y streams reales (play/stop/loop, volumen, pitch, pan, mixbins -> estéreo/5.1),
  decodificación Xbox ADPCM y PCM, efectos básicos (I3DL2 reverb opcional).
- XACT encima (nativo) ya maneja sound banks/wave banks: verificar música, público, golpes, árbitro, comentarios.
- Sincronía con el ritmo real ya existente (paquetes por duración).

**F5. Videos XMV** (intro, demo del menú, presentaciones/repeticiones que usen video)
- Opción A: decodificador propio del XMV (video tipo WMV + audio WMA/ADPCM). Opción B: conversión offline con una
  herramienta externa (requiere permiso del usuario para descargarla). Decidir al llegar.
- Habilitar arranque normal por `default.xbe` (intro) en lugar de entrar directo al Menu.

**F6. Flujo completo de exhibición y persistencia**
- Partido completo -> pantalla de resultado -> volver al Menu (relanzamiento Game -> Menu con LaunchData).
- Partidas guardadas / opciones / perfiles en el disco duro emulado (E:), MU no necesarias.
- Pausa, salir del partido, repetir partido, cambiar controles; **dos jugadores locales en exhibición (prioridad)**.
- Diálogo "Please reconnect any controller" al volver al Menu tras el partido: probado fix (controles presentes desde el
  arranque en procesos relanzados, `g_relaunched` en input.cpp); falta verificarlo con el banco.

**F7. Terminación para PC**
- Resolución interna mayor (escalado de render targets), pantalla ancha si es viable, ventana/pantalla completa estables,
  configuración de teclado/joystick, sin consola ni logs por defecto, carpeta lista para usar (exe + datos del disco),
  mensajes de error claros (disco no encontrado, etc.).
- Criterio de cierre: checklist de F1 pasa en toda la matriz de exhibición sin cuelgues, a 60 fps, con sonido y video.
  -> **Juego "listo" para el usuario.**

**F8. Segunda etapa: resto de modos** (después de "listo")
- Custom Tournament, Career (Training/Shop/PlayerCreator XBEs), Multiplayer local, Tennis School. Online no aplica
  (servicio Xbox Live inexistente).
- Jugador vs CPU (dificultad), jugadoras/personajes femeninos.

## F1: banco de pruebas (EN CURSO, 2026-12-01)
Estado: infraestructura completa y verificada. Resultados verificados (vs CPU, antes de la aclaración del foco):
- Directo Game (launchdata): partido completo de 2 sets, 34277 frames, **58,6 fps prom., p95 21 ms**, Game relanza Menu en
  la pantalla RESULTS (marcador y estadísticas correctos).
- Menu -> Exhibición -> Melbourne (1 game, 1 set) -> partido -> Results -> End of Exhibition -> Quit: **PASS**
  (Menu#1 57 fps, Game#1 58,7 fps, Menu#2 57 fps). Ojo: 1 game tardó ~6 min (bot perdedor + escenas).
- PvP (HECHO): `TOPSPIN_PADS=2` simula 2 controles; guion del puerto 2 = `TOPSPIN_INPUT_<MOD>[n]_P2`. Matriz regenerada
  (`tests/make_scenarios.py` -> `pvp_01..08` + `pvp_99_full_default`): hombres singles PvP, 4 canchas Grand Slam y tipos de
  sede 2-5. CONTROLLER SELECT: pad 1 LEFT (Team One), pad 2 RIGHT (Team Two). `pvp_direct` = arranque directo del Game
  con `bin\launchdata_pvp.bin` (LaunchData real de un PvP en Melbourne): reproduce el partido PvP en ~40 s.
- Bugs encontrados y arreglados con el banco PvP:
  * **Crash en PLAYER SELECT con 2 jugadores** (Menu escribía en 0x942c0000 desde 0x9a50f, lector de WAD que vuelca
    vertex buffers: `Data | 0x80000000`). Causa: los 64 MB contiguos se agotaban porque `D3DResource_Release` no liberaba
    nada; `NewRes` caía a VirtualAlloc (0x14xxxxxx) y el OR lo corrompía. Fix (`d3d_headless.cpp`): refcount real en
    `Common & 0xFFFF`, liberación diferida 3 frames y nunca si está enlazado al device, Get* hacen AddRef,
    `RenderForgetMemory` suelta RTs de memoria liberada, `ContigReport` + contador "contiguous memory exhausted".
    Pendiente menor: `CreateTexture2` reserva w*h*4*2 para cualquier formato (desperdicio; layout propio lineal).
  * Ajustes de exhibición: "Games per set" va de 2 a 6 (LEFT desde 2 vuelve a 6; mínimo 2), sets 1/3/5. Con pulsaciones
    cada 0,7 s el menú a veces aplicaba la pulsación a otra fila: el generador usa 2 s por paso en SETTINGS.
    Partido de prueba más corto: 2 games, 1 set. (Un PvP de 6x1 con bots corrió 14 min estable a 58,8 fps sin terminar.)
  * **Deadlock (proceso congelado)**: el muestreo periódico de hilos (cada 5 s, siempre activo) suspendía hilos del
    juego que podían tener tomado el lock del log -> todo el proceso quedaba congelado (visto a los 155 s de un PvP).
    Fix: muestreo sólo con `TOPSPIN_SAMPLE_SEC=N`; `XThreadDumpAll` toma el lock del log mientras el hilo está suspendido
    y usa `MemReadableSlow` (sin locks). Probable causa de cuelgues "al azar" al jugar.
  * Post-partido: ya no aparece el diálogo "reconnect any controller" (inserción a 300 ms en procesos relanzados);
    el guion MENU2 es A (Results) -> DOWN DOWN A (Quit Exhibition). START+A elegía "Replay Match".
  * Bot P2 pasivo (`bot_game_p2.txt`, A cada 2,5 s) para que los partidos de prueba terminen antes.
  * F2: ring buffers (`RingUpload`, NO_OVERWRITE) para vértices/índices por draw y vectores reutilizados.
  * Visual vista en Roland Garros (cancha 2 Grand Slam, polvo de ladrillo): red casi invisible y líneas de la cancha que
    desaparecen en algunos planos -> F3.
  * **"Please reconnect the controller to port 2"** al empezar el partido PvP: el Game abre los puertos del partido SOLO
    con el evento de inserción de XGetDeviceChanges; si XGetDevices ya los reporta presentes, pide reconectar. Ahora
    siempre hay evento de inserción (1,5 s en frío, 300 ms en procesos relanzados).
- Navegación de menú verificada con capturas (detalles en `tests/make_scenarios.py`): START en título, START en el menú
  principal = EXHIBITION, SETTINGS (hombres/mujeres, singles/dobles, games por set [3, mín 1], sets [1/3/5],
  dificultad) -> A -> VENUE SELECT (RIGHT cambia tipo: Grand Slam, Major, Pro, ?, Random, Playground) -> A ->
  ENVIRONMENT SELECT (RIGHT cambia cancha; Grand Slam 4) -> A -> CONTROLLER SELECT (LEFT = Team One) -> A ->
  PLAYER SELECT -> HEAD-TO-HEAD (A = jugar). Después del partido: RESULTS -> A -> END OF EXHIBITION (Replay Match /
  New Match / Quit Exhibition).
- Fallas visuales vistas en menús (para F3/F5): VENUE SELECT con fondo azul liso y ENVIRONMENT SELECT con vista previa
  gris (probablemente video XMV o render target faltante).
- Caché de shaders en disco (`<exe>\shadercache\*.cso`, `TOPSPIN_NOSHADERCACHE=1` la apaga): las compilaciones causaban
  ráfagas de hasta 45 ms/frame (F2). Verificar en la próxima corrida.
- `port/src/testrun.cpp` (activo solo si `TOPSPIN_RUNDIR` está definido): `events.log` compartido por todos los procesos
  de la corrida (los relanzamientos de XBE son procesos nuevos; cada uno es `<Modulo>#<n>`), log por proceso
  `log_<Modulo>_<n>.txt`, `fps_<Modulo>_<n>.csv` (frames y peor frame por segundo), resumen al terminar (frames, fps
  promedio, p50/p95/p99/max, frames >20/34/100 ms) y contadores: funciones XDK no implementadas (por llamada), draws
  fallidos/no soportados, formatos de textura no soportados, métodos NV2A sin manejar, access violations.
  `TOPSPIN_HANG_SEC=N` = cuelgue si no hay frame en N s (x3 antes del primer frame) -> dump + FAIL.
  `TOPSPIN_TEST_END=Menu@2:300` = PASS cuando la 2da instancia del Menu presenta 300 frames. Archivo `<rundir>\stop` =
  parada limpia pedida por el orquestador (escribe el resumen). Capturas van a la carpeta de la corrida.
- Input por guion ampliado (`input.cpp`): `<ms>[+<hold>][~<fin>/<periodo>]:BOTON[+BOTON]`, botones extra SL/SR/SU/SD
  (stick) y RND; valor `@archivo`; desde la 2da instancia de un módulo se usa `TOPSPIN_INPUT_<MOD><n>`.
- Orquestador: `port\tests\run.ps1 [-Only a,b] [-List] [-Profile] [-TimeoutSec N] [-ShotEvery N]`. Escenarios en
  `port\tests\scenarios\*.psd1` (Xbe, LaunchData, Input por módulo, End, TimeoutSec, HangSec, ShotEvery, Env).
  Copia los binarios a `tests\runs\<fecha>\bin` (se puede recompilar durante una corrida), disco duro emulado limpio por
  escenario, arma `sheet.png` y `report.md`. La ventana NO debe estar minimizada (minimizada el ritmo cae a ~15 fps).
- Bot de partido: `tests\scenarios\bot_game.txt` (A cada 700 ms + stick aleatorio).
- Mejora de rendimiento encontrada al medir: `MemReadable` hacía VirtualQuery en cada bind/draw; ahora usa caché de
  regiones invalidada en cada free/protect (`MemInvalidate`). Partido: de ~30 fps a **60 fps estables** (draw 6-8 ms,
  texturas 0,4 ms/frame; antes ~6 ms). Detectado: depth como textura LIN_D16 (formato 0x30, sombras) sin soporte.

## F2/F3 en curso (2026-12-01, tarde)
Pruebas: rápidas (`tests\run.ps1 -Only pvp_direct -TimeoutSec 30 [-KeepShots] [-Profile]`, ~30 s, partido PvP directo
con `bin\launchdata_pvp.bin`); el partido completo sólo al cerrar una fase (pedido del usuario: no hacer pruebas exhaustivas).
Hecho en esta tanda:
- **Líneas de la cancha, carteles de las paredes, velocidad del saque**: faltaban porque `SelectVertexShaderDirect(NULL,
  addr)` (y `SelectVertexShader(0, addr)`) debe CONSERVAR el formato de atributos actual (XDK); lo tomábamos como vacío y
  esas pasadas salían con vértices en cero. `render.cpp` `g_curElems`.
- **Pipeline fijo de transformación** para FVF XYZ (0x102): World(6)*View(0)*Projection(1) + viewport en CPU, reusa el
  camino RHW (`RenderSetTransform`). Muestra el indicador "1P/2P" y la barra de potencia del saque. Falta: recorte contra
  el plano cercano, posiciones blended (XYZB), iluminación fija.
- **Z-bias** (D3DRS_ZBIAS = índice 149, valores 4/6/10/15 en uso): DepthBias = -16*z, SlopeScaled = -z. Logos del piso
  sin z-fighting.
- **Sombras (shadow map)**: el juego renderiza a un depth LIN_D16 511x1022 (0x81312000) y lo muestrea en la etapa 3.
  Depth de targets offscreen ahora por memoria (`g_depths`, R24G8 typeless con SRV); al bindear un formato depth
  (0x2A-0x31) se usa ese SRV y el PS compara r/q*(1/65535 ó 1/16777215) con D3DRS_SHADOWFUNC (índice 156), 4 taps Gather.
  Sin artefactos; falta confirmar visualmente el efecto (¿sombra del estadio?).
- Paneles de video del menú (YUY2 0x24/0x25) se muestran negros hasta tener XMV (antes blanco/azul).
- Rendimiento: ring buffers NO_OVERWRITE; caché de shaders en disco. Partido ~60 fps (p95 ~18-25 ms), convert 4-5 ms/frame.
- Diagnóstico: `TOPSPIN_DUMPFRAME=N` ahora vuelca también los draws cacheados e incluye zbias; `TOPSPIN_FORCE_LOD0=1`
  (sólo mip 0); log de pares únicos color/depth en SetRenderTarget.
- Verificado con capturas (2026-12-01 19:20): Melbourne, Paris (polvo de ladrillo), cancha 3 (NEXTEL, verde),
  Wimbledon (césped) e Indian Wells (sede 2, azul) con líneas, red, carteles y PvP. En Indian Wells se ve la **sombra
  del estadio** sobre la cancha (shadow map OK).
- Pendiente visto: en **Wimbledon las líneas salen punteadas** (blanco/negro alternado). No es la escala del Z-bias
  (más bias las borra; signo invertido rompe Melbourne, signo actual = correcto). Probable interacción con las capas
  de césped (shells con alpha/bias). `TOPSPIN_ZBIAS_SCALE=N` (default 16; negativo invierte) quedó para probar.
Siguiente (F3): verificar sombras/iluminación en otras canchas (Roland Garros: red casi invisible antes del fix de VAF,
re-chequear), público, cubemaps/reflejos, P8, niebla, Clear con rects; menú: vista previa de canchas (render target).
Luego F4 sonido.

## Pulido visual pedido por el usuario (2026-12-01, noche)
Pedido: personajes poco nítidos, menú sin miniaturas, animaciones de entrada/entre partidos aceleradas, canchas Grand
Slam primero (resto después), preview de canchas vacía, personajes de pie (head-to-head) feos, estela negra de la pelota.
Sonido: más adelante.
- **Animaciones aceleradas (HECHO, verificar jugando)**: XAPI `QueryPerformanceCounter` es un RDTSC directo y la
  frecuencia fija 733,33 MHz (CPU Xbox); en PC el TSC va a varios GHz -> intro/escenas ~4x más rápidas. `LoadXbe`
  busca por patrón la rutina QPC de XAPI y el helper `rdtsc; ret` de D3D y los redirige (jmp) a un contador del host
  escalado a 733,33 MHz (`XboxQueryPerformanceCounter`/`XboxRdtsc`). Game: 0x149f1 y 0x1af980; Menu: 0x14555 y 0x15c3a0.
- **Nitidez (HECHO)**: resolución interna 2x del back buffer (`TOPSPIN_SCALE`=1..4, default 2 -> 1280x960 = tamaño de
  ventana); targets offscreen siguen nativos. Viewports escalados en `SetViewportFor`. ~60 fps en Iris Xe.
- **Miniaturas/fotos de jugadores (HECHO)** y texturas creadas en runtime: `D3DDevice_CreateTexture2` creaba TODO como
  lineal (Size != 0) -> el renderer tomaba las UV normalizadas como texels y mostraba un color borroso. Ahora layout Xbox
  real (swizzled/DXT: Size=0, log2 dims + niveles en Format, niveles empaquetados, cubemaps alineados a 128; lineales
  sólo los formatos LIN_*). `LevelBits`/LockRect usan ese layout.
- Samplers: MIPMAPLODBIAS, MAXMIPLEVEL, MAXANISOTROPY de TSS (el juego no usa LOD bias; usa aniso 4). `TOPSPIN_ANISO=N`
  fuerza anisotrópico.
- **Preview de canchas y panel derecho del menú = videos XMV** (`grandslam.xmv`, `RodLaverXX.xmv`, `mainmenu.xmv`,
  overlay `D3DDevice_EnableOverlay` sin implementar). Requiere F5 (decodificador XMV). `vignette.dds` no existe en el
  disco (se ignora).
- **Videos XMV (HECHO para el menú)**: el usuario autorizó FFmpeg y modificar/convertir lo que haga falta. FFmpeg
  (gyan.dev essentials, SHA-256 verificado) en `third_party\ffmpeg\ffmpeg.exe`. `port\tools_convert_videos.ps1` convierte
  una vez los 95 `.xmv` (WMV2) a `game\media\videos\pc\*.mp4` (H.264 + AAC, 560 MB). El runtime NO usa FFmpeg: `xmv.cpp`
  implementa la API XMV con Media Foundation (IMFSourceReader -> YUY2 escrito en la superficie que pasa el juego) y el
  renderer convierte YUY2/UYVY a RGB (`YuvRow`, formatos lineales con UV en texels). Funciones identificadas en Menu.xbe
  (stdcall, agregadas a `analysis/symbols_Menu.txt`): CreateDecoderForFile 0x168b6d, GetVideoDescriptor 0x169195,
  EnableAudioStream 0x169202 (devuelve fallo: sin audio de video aún), GetNextFrame 0x16954c (resultado 0 nada, 1 nuevo,
  2 fin, 3 error), GetPlaybackTime 0x169bc9 (ms; el juego avanza 40 ms por frame), TerminatePlayback 0x169381,
  CloseDecoder 0x1690b1. Verificado: panel derecho del menú (mainmenu), preview de cancha y tira de miniaturas en
  ENVIRONMENT SELECT. Pendiente: modo overlay a pantalla completa (`D3DDevice_UpdateOverlay/EnableOverlay`, usado por la
  intro `default.xbe` y attract) y el audio de los videos.
- Estela negra de la pelota: sin reproducir aún en capturas (el quad aditivo de brillo de la pelota no puede oscurecer).
  Quizás la arregló el fix de CreateTexture2: verificar con el usuario.
- Banco: más margen tras elegir Exhibition (a veces se perdía la 1ra pulsación y salía dobles).

## Videos a 1x, estela de la pelota e intro (2026-12-01, noche)
- **Videos acelerados (ARREGLADO)**: el juego pide frame en cada refresco (60 Hz) y el player entregaba siempre el
  siguiente -> 2x. Ahora `DecodeDue` sólo entrega cuando el pts del próximo frame llegó (saltea frames atrasados).
  Medido: pts == tiempo real. `TOPSPIN_XMV_DEBUG=1` loguea el ritmo.
- **Estela negra en golpes potentes (ARREGLADO, confirmar jugando)**: en golpes de potencia el juego hace un efecto de
  pantalla: copia el back buffer a un target 160x120 y compone con el depth buffer leído como color (formato 0x3F,
  shader de 8 etapas). Lee ambos por headers de textura que apuntan a la MEMORIA del back buffer (0x80101000) y del depth
  (0x8022D000), que en el port sólo existen en la GPU -> leía ceros -> negro. Ahora `RenderSetTexture` detecta esas
  direcciones y bindea una COPIA GPU (CopyResource) del back buffer / depth actual; el depth leído como color se
  reconstruye en el PS (`DepthAsColor`: bytes stencil, d[7:0], d[15:8], d[23:16] -> R,G,B,A; shadow[n].x = 2).
  Bot de prueba: `tests\scenarios\bot_power.txt` (RT+A), escenario `zz_power.psd1`.
- **Intro a pantalla completa (HECHO)**: el arranque por defecto ahora es `default.xbe` (como la Xbox): videos
  Microsoft, PAM, XSN, logo y attract mode; START los saltea y lanza el Menu. Hizo falta:
  * `analysis/symbols_default.txt` (XbSymbolDatabaseCLI sobre default.xbe + funciones XMV trasladadas desde Menu: misma
    librería, mismo offset; verificados 24 bytes iguales). `build.bat` lo copia a `bin\symbols\default.txt`.
  * Overlay de video: `D3DDevice_EnableOverlay/UpdateOverlay/GetOverlayUpdateStatus` -> `RenderDrawOverlay` dibuja la
    superficie YUY2 sobre el back buffer antes del Present.
  * Red (Xbox Live) inexistente: `XnInit_24`/`WSAStartup` devuelven WSASYSNOTREADY (default.xbe tocaba registros de la
    NIC en 0xFEF00110). Escenario `tests\scenarios\intro.psd1`.
- Audio de los videos: HECHO (ver F4).
- Siguiente: **F4 sonido** (DirectSound HLE sobre XAudio2 + Xbox ADPCM; XACT nativo encima; audio de XMV), luego el
  resto de F3 (Wimbledon líneas punteadas) y F6/F7.

## Sesión 2026-12-03
Pedido del usuario: (1) frames con partes negras/imagen que no va, (2) estela negra en la bola fuerte (globo+remate,
tiro potente), (3) selector de jugador mostraba otro personaje al preseleccionar, (4) renombrar "JM. Gambill" a
"JM. Del Potro". Sonido: el usuario lo aprobó ("quedó genial").
**Regla del usuario: reducir MUCHO el tiempo en pruebas.** Usar 1 corrida corta y dirigida por cambio (zz_select ~80 s,
pvp_direct -TimeoutSec 60); nada de regresiones completas salvo al cerrar la etapa, y no repetir corridas para
"confirmar" lo ya visto.

HECHO:
- **(3) Selector (ARREGLADO)**: el retrato del jugador es una textura DXT3 256x512 que el juego recarga siempre en la
  misma dirección. `SampleHash` (render.cpp) leía 4 bytes cada bytes/64 (múltiplo de 16) = sólo la mitad de ALFA de los
  bloques DXT, igual en todos los retratos -> el caché devolvía la imagen vieja. Ahora 256 muestras rotando dentro del
  bloque + último dword. El hash del caché de vertex buffers también rota el offset dentro del vértice. Probablemente
  también explique parte de (1) (imágenes viejas): verificar con el usuario.
- **(4) Renombrado (HECHO)**: carpeta de reemplazos `port\bin\override\<ruta del disco>` (files.cpp `ResolvePath`: si
  existe, se usa en vez del archivo del disco; el banco la copia). Herramienta `port\tools\mod_player_name.py` (regenera
  todo): Player.ini dentro de `Players\Gambill00/01.wad` y `GameIni.wad` (LongName "JM. Del Potro", ShortName "DPo";
  `Name = Gambill` se deja porque es la clave de sonidos/estilos), `Db.wad` (tabla TPLayerInfo: texto insertado y 2462
  offsets corridos), `ST_Profils_M.rui` x4 ("Gambill"->"Del Potro", "Jan-Michael"->"Juan Martín", textos de carrera).
  Imagen del marcador `ScoreName.dds` (128x16 DXT3) armada con letras de otros jugadores (misma fuente):
  `port\tools\DelPotroScoreName.dds/.png`, scripts en `port\tools\score_name\` (glyphs/compose/dxt3).
  Verificado: selector, head-to-head y marcador muestran JM. Del Potro. No cambiado: créditos (Base.rui), voz del
  árbitro (dice "Gambill"), modo Training (TrainingPart.wad).
- **Formato PAM_PAK (.wad) documentado** (en mod_player_name.py): cabecera magic[8], u16 nBloques, u16 nEntradas,
  u32 tamaño nombres, u32 dataStart, CRC32 de tabla de offsets (+0x14), de entradas (+0x18), de nombres (+0x1C) y de la
  cabecera[0:0x20] (+0x20). Tabla de offsets en 0x24: (u32 tamaño, u32 offset), 0xC0000000/0xFFFFFFFF = vacío. Bloque
  "PAM-ZLB": u32 partes, 3 tamaños, CRC32 de tabla de offsets de partes (+24), de tabla de CRCs de partes (+28), de
  bytes 8..32 (+32), offset de parte (+36 = 44), CRC32 del zlib (+40), zlib. El juego verifica todos los CRC y reintenta
  la lectura para siempre (o salta a Stop.xbe). Código: Game 0x8c320 (PAK), 0x8ce00 (bloque), 0x8b100 (CRC32).
- Diagnóstico nuevo: `TOPSPIN_TEXLOG=N` (todos los binds de textura de los frames N y N+1: dirección, formato, hash,
  cached/created/render target). Escenarios `zz_select` (recorre PLAYER SELECT) y `zz_delpotro` (partido con Del Potro).

Segunda parte de la sesión (estela fuerte y transición de repetición):
- **Golpes fuertes de verdad**: escenario `zz_smash` (bots `bot_lob.txt` P1 globo con Y + `bot_smash_p2.txt` P2 A+RT en
  la red). Indicación del usuario: sin globo + remate no aparece el golpe fuerte.
- **Estela de tubo de la pelota (ARREGLADA)**: BallFx (Game 0xf2920) dibuja un tubo (6 lados x 25 segmentos, FUN_00135550)
  por push buffer INLINE con FVF 0x142 (XYZ|DIFFUSE|TEX1, amarillo c2aa14, alfa 0.8 -> 0.1). Los inline con FVF se
  descartaban: `DrawInline` ahora los manda a `RenderDrawUP` (`FvfStride`). También: vs_rhw con RHW = FLT_MAX/0 daba
  w = 0 (quad recortado) -> se usa w = 1; triángulos con vértices detrás del ojo se descartan (XYZ fijo); 4 juegos de
  texcoords (TEXCOORDSIZE por juego) para las 4 muestras del DoF.
- **"Franja negra" del golpe fuerte (MITIGADA, sin causa exacta)**: son cuadrados alineados a la cámara, opacos
  (negro/oliva/durazno, ruido) que se achican a lo largo de la trayectoria = lote de sprites de FUN_0013a000 (QUADLIST
  por push buffer, vs 1017: FLOAT3 pos, SHORT2 uv, NORMSHORT2 fila de la textura 2, D3DCOLOR). El mismo sistema dibuja el
  público (impostores RT 64x128 R5G6B5, fmt 07610521) y sprites sueltos (4 vértices). Intermitente (no aparece en todas
  las corridas). Por decisión del usuario (no gastar más tiempo) los lotes de >1 sprite que no son público se OMITEN
  (render.cpp, log "ghost sprite batch skipped"); `TOPSPIN_GHOSTSPRITES=1` los dibuja para trabajar el arreglo real.
  No es el tubo, ni texturas de volumen, ni decodificación de SHORT2 (revisado). Pendiente: volcar el lote con
  `TOPSPIN_SPRITEDUMP=N` (ya filtra el público) y ver textura 0 / PS / alfa.
- **Transición "R" de la repetición (PARCIAL)**: el juego hace CopyRects(back buffer -> textura LIN_A8R8G8B8 640x480) y
  dibuja quads FVF 0x104 con RHW = FLT_MAX. Implementado `RenderCopyRects` (d3d_headless `D3DDevice_CopyRects`, copia
  por GPU con shaders vs_copy/ps_copy) y swap chain FLIP_SEQUENTIAL (el contenido del back buffer persiste como en Xbox;
  el juego nunca limpia el color durante el partido). Todavía se ve mayormente negro: sólo el cuadro chico que crece
  arriba a la izquierda muestra la imagen congelada; el quad de pantalla completa no. Cada transición usa una textura
  destino nueva (no es recreación).
- Diagnósticos nuevos (todos por variable de entorno): `TOPSPIN_POWERDUMP=N` (frames que leen back/depth como textura,
  excluye el DoF), `TOPSPIN_NOCLEARDUMP=N`, `TOPSPIN_VPDUMP=N`, `TOPSPIN_SHOTRANGE=a-b/paso` (capturas densas),
  `TOPSPIN_TRAILLOG=N`, `TOPSPIN_TRAILDUMP=N`, `TOPSPIN_INLINEDUMP=N`, `TOPSPIN_AFTERTRAIL=N` (log de todos los draws del
  frame siguiente a una estela, sin archivos), `TOPSPIN_PROBE` (en frames pdump lee el back buffer tras cada draw y
  loguea los que cambian >150 píxeles: caja y color medio; lento, y la sincronización hace desaparecer la franja),
  `TOPSPIN_SPRITEDUMP=N`. Log único de texturas de volumen ("volume texture").

Tercera parte (pedido: animaciones rápidas, luego transición R):
- **Transición "R" (ARREGLADA)**: la causa era `Clear`. En Xbox, Clear sin rects limpia SÓLO el viewport actual (y con
  rects, los rects recortados al viewport); la repetición pone un viewport chico (PiP) y limpia su color, y nosotros
  limpiábamos el target entero -> borraba la imagen congelada. `RenderClear(count, rects, ...)`: si el área es todo el
  target usa ClearRenderTargetView/ClearDepthStencilView; si no, `ClearRect` dibuja un quad (ps_clear: color + SV_Depth,
  stencil REPLACE, máscara de escritura según flags). Log "partial Clear" (también aparecen clears de media pantalla en
  la intro dividida). Cubre el "Clear con rects" de F3. Verificado con zz_power: fondo congelado + recuadro en vivo.
- **Animaciones "rápidas"** -> RESUELTO el 2026-12-04 (presentation interval, ver "Sesión 2026-12-04"). Lo de abajo
  quedó como histórico y su conclusión ("usan tiempo real") era incorrecta. Medido: el temporizador del juego (Game 0x24a90, objeto en
  `this+0x14c4`; dt en µs = QPC*1e6/QPF, +0x18 paso fijo = 0, +0xc escala = 1) da 16,7 ms por frame en tiempo real; el
  QPC/rdtsc ya está escalado a 733 MHz; no hay otros RDTSC en .text (0x172ac2/d1e/d56 son falsos positivos de DName);
  el kernel importa KeTickCount/KeQuerySystemTime (correctos). La intro (paneo del estadio) dura lo mismo en tiempo real
  a 60 y a 30 fps -> las escenas usan tiempo real, no frames. Presentación: 0x80000001 (ONE_OR_IMMEDIATE, 60 Hz).
  Herramientas: `TOPSPIN_TIMERLOG=1` (trampolín en 0x24a90, log del temporizador cada 30 frames) y
  `TOPSPIN_SWAPINTERVAL=2` (tope a 30 fps para comparar a ojo). Ghidra: Decomp.java acepta `d:0xADDR[:n]` (desensamblado).
  Falta que el usuario diga qué parte se ve rápida (cámara, movimiento de jugadores, o escenas que se cortan antes).

PRÓXIMOS PASOS (en este orden):
1. Animaciones: según la respuesta del usuario (ver arriba).
2. Arreglo real de los sprites fantasma (ver arriba) si el usuario lo pide.
3. Seguir el plan de etapa 1: F3 (Wimbledon líneas punteadas, público, cubemaps/reflejos, P8, niebla, Clear con rects),
   F6 (pausa, salir/repetir partido, guardado de opciones en E:), F7 (terminación PC: resolución/pantalla ancha,
   configuración de controles, sin consola/logs, carpeta lista para usar, errores claros). Sonido pendiente menor:
   paneo/atenuación 3D, reverb, liberar voces de videos.

## Sesión 2026-12-04 — RETOMAR ACÁ
Pedido del usuario: (1) animaciones aceleradas (entrada de jugadores, panorámica al iniciar, escenas post punto),
(2) estela negra de la pelota en tiros fuertes (saque fuerte = E/RT), (3) franja negra a la derecha en algunas escenas,
(4) pantalla completa para notebook/monitor/TV, (5) revisión general.
HECHO:
- **(1) Animaciones (ARREGLADO, causa real)**: las cinemáticas avanzan UN PASO POR CUADRO (no por tiempo; verificado:
  a 30 y a 60 fps el mismo número de cuadro muestra la misma imagen; lo anotado en la sesión anterior era incorrecto).
  En la Xbox corren a 30 fps porque el juego cambia **D3DRS_PRESENTATIONINTERVAL** (estado diferido 127, 0x1b939c en
  Game): 0x80000002/2 en panorámica, entrada y escenas entre puntos (Game 0xecc26, 0xecc6a, 0xed1a0), 0x80000001 en el
  juego (0xecb6a, 0xecd40, 0xed373) y 0x80000000 (inmediato) en la pantalla de carga (0xbc3f4). El port presentaba
  siempre a 60. Ahora `D3DDevice_Swap` pasa `RenderPresentInterval()` a `GfxPresent`, que respeta el intervalo.
- **Ritmo de cuadros independiente del monitor** (gfx.cpp `PacedPresent`): base 59,94 Hz / intervalo. Si la pantalla
  es de ~60 Hz o múltiplo exacto (120/180/240, hasta 4 refrescos por cuadro) usa vsync (Present(n*k)); si no (75, 144,
  165 Hz, TV de 50 Hz) usa un temporizador de alta resolución + Present(0). `TOPSPIN_PACER=timer` fuerza el
  temporizador (verificado: 30 fps exactos en la panorámica). `TOPSPIN_SWAPINTERVAL=n` sigue forzando el intervalo.
- **(2) Estela del golpe fuerte (ARREGLADA, causa real)**: es un efecto de refracción (UP FVF 0x140344: XYZRHW, DIFFUSE,
  3 juegos de coordenadas, el 2 y 3 de 3 componentes; PS: t0 normal map PROJECT2D, t1 DOTPRODUCT, t2 DOT_ST sobre el
  back buffer). `RenderDrawUP` guardaba sólo u,v de cada juego: el producto punto usaba z=0 y leía la pantalla en
  coordenadas basura (bloques blancos/negros detrás de la pelota). `Vtx` ahora tiene float4 por juego (z y w reales,
  w=1 si faltan) y el layout R32G32B32A32. Verificado con `zz_serve` (bots RT+A los dos): distorsión sutil, sin bloques.
  Diagnóstico nuevo `TOPSPIN_FXSHOTS=N`: al empezar un efecto de potencia / estela captura 30 cuadros (cada 2).
  El salteo de "ghost sprite batch" (render.cpp) sigue activo; en esta corrida no apareció ningún lote.
- **(3) Franja negra a la derecha (ARREGLADA)**: pantallas de carga (`Media\Loadings\*.jpg` 640x480). El juego las
  carga con D3DXCreateTextureFromFileEx (filtro NONE) y dibuja un quad del tamaño de la textura. Nuestro
  GetDeviceCaps declaraba TODOS los bits de TextureCaps, incluido SQUAREONLY (0x20) -> D3DX creaba 512x512 y
  recortaba. Ahora TextureCaps = PERSPECTIVE|POW2|ALPHA|TEXREPEATNOTSCALEDBYSIZE|PROJECTED|CUBEMAP|VOLUMEMAP|MIPMAP|
  MIPVOLUMEMAP|MIPCUBEMAP|CUBEMAP_POW2|VOLUMEMAP_POW2 (1024x512, se ve completa).
- **(4) Pantalla completa (HECHO)**: gfx.cpp reescrito. El juego dibuja en un back buffer interno propio (persistente,
  como el de la Xbox) y `Blit` lo escala a la ventana manteniendo 4:3 con barras negras (pipeline propio con
  `SwapDeviceContextState`, no toca el estado de render.cpp). Swap chain FLIP_DISCARD al tamaño de la ventana
  (ResizeBuffers en WM_SIZE). **Por defecto: pantalla completa sin bordes** en el monitor de la ventana; Alt+Enter o
  F11 alternan; `--windowed` o `TOPSPIN_WINDOWED=1` arrancan en ventana (los relanzamientos Menu<->Game heredan el modo
  elegido). Ventana redimensionable (por defecto el mayor 4:3 que entra). Puntero oculto en pantalla completa.
  Proceso DPI-aware (píxeles reales). Resolución interna automática por altura del monitor (768p/1080p -> 2x,
  1440p -> 3x, 4K -> 4x; `TOPSPIN_SCALE` la fuerza). Verificado: 1920x1080 con barras, `TOPSPIN_SHOTOUTPUT=N` captura
  lo que muestra la ventana. Los bancos de prueba arrancan en ventana.
- **(5) Revisión general**: sin consola por defecto (launcher SUBSYSTEM:WINDOWS; `TOPSPIN_CONSOLE=1` la abre; el printf
  de cada línea de log a la consola frenaba). Errores fatales en sesión de jugador (sin --timeout ni banco) muestran un
  cuadro de mensaje en español; mensajes claros si falta la carpeta `game` o default.xbe; el launcher también avisa
  con MessageBox. Sin Alt/F10 activando el menú de la ventana (eran teclas de juego).
- **(6) Controles de PlayStation / DirectInput (HECHO, pedido del usuario: tiene un DualShock 4 054C:05C4 por USB que
  no andaba; el port sólo leía XInput)**. input.cpp: hilo `PadThread` (arranca en XInitDevices) que cada 4 ms lee los
  controles físicos y guarda una foto por puerto en formato Xbox; XInputGetState del juego lee esa foto. Puertos 1-4
  por orden de conexión: XInput (probado cada 1 s en ranuras vacías) y DirectInput (EnumDevices cada 2 s, conexión en
  caliente; los dispositivos XInput se excluyen por "IG_" en el nombre de Raw Input). Mapeo Sony (VID 054C, DS4 y
  DualSense): Cruz=A, Círculo=B, Cuadrado=X, Triángulo=Y, L1=White, R1=Black, L2/R2 = gatillos analógicos (ejes
  Rx/Ry), Options=Start, Share/touchpad=Back, L3/R3, stick derecho Z/Rz, cruceta = POV. Genéricos HID: orden tipo
  Xbox (0 A, 1 B, 2 X, 3 Y, 4 LB, 5 RB, 6 Back, 7 Start). Zona muerta radial 3500 y gatillos < 8 = 0 (el DS4 reposa
  ~5% descentrado). El teclado ahora se SUMA al control del puerto 1 (antes sólo sin control). Vibración: sólo XInput.
  Verificado: detectado en el puerto 1, el Menu lo abre (XInputOpen port 0), reposo en cero. `TOPSPIN_PADLOG=1`
  loguea cada cambio de estado de los controles físicos. Falta: que el usuario confirme jugando.
- **(7) JM. Del Potro: drive a una mano, más alto y estadísticas (HECHO, falta que el usuario lo pruebe)**. Todo lo
  genera `port\tools\mod_player_name.py` (volver a correrlo regenera todos los reemplazos de `port\bin\override`).
  Pedido: drive 5 estrellas, saque 4, revés 4, volea 3; drive convencional a una mano con el brazo estirado; un poco
  más alto que los demás.
  - Estadísticas en `Db.wad` (registros TRPlayer 0xC770CCB6, hijos 0x265015C1 nombre/valor): Forehand 10 (Power 10,
    Accuracy 8, Angle 8, Fx 9), Backhand 6 (6/5/5/5, 3 estrellas desde 2026-12-07), Serve 8 (Power 9, 7/7/7, Mastery 8), Volley 6 (6/5/5/5,
    Mastery 5); perfil sin cambios. Antes: Forehand 9, Backhand 7, Serve 9, Volley 5, Style 105, Taille 190.
    Los bloques PAM-ZLB de varias partes (0x80000 c/u) ya se leen y reescriben (`read_block`/`make_block`).
  - Drive: `GamePart.wad` -> `Player.adb` (PAM_ADB, formato en mod_player_name.py): los 10 drives de fondo a dos manos
    de Gambill (Style=Gambill) toman animación y parámetros de drives a una mano de Sampras (884) y Grosjean (863-869),
    manteniendo Id/Name/Action/Style/Mode/Type/Specific. El revés a dos manos queda igual. PlayerW.adb no se toca.
  - Altura: DESCARTADA por el usuario (2026-12-04: "quedaba como un gigante", la pelota no coincidía con el golpe).
    Sin player_scale.txt el escalado de render.cpp (`RenderPlayerScale`, centro por mediana de huesos) queda inactivo;
    perfil Taille/Poids sin cambios (PROFILE vacío). No retomar salvo pedido.
  - Diagnóstico: `TOPSPIN_DUMPFRAME=N` también loguea, por shader, el desensamblado y las constantes no nulas
    (`zz_dump`).
PENDIENTE / ideas: opción de imagen estirada 16:9 o zoom (hoy 4:3 con barras), configuración de controles,
arreglo real/confirmación de los "ghost sprites", Wimbledon líneas punteadas, paneo 3D del sonido.

## Sesión 2026-12-07: rendimiento / trabas (pedido del usuario)
- **Ajustes de Windows REVERTIDOS a pedido del usuario** (`optimizacion_backup\revertir_todo.ps1`, logs `revertir_*.log`):
  servicios Dell/Windows iniciados, IFEO, HAGS, perfil multimedia, registro HKCU y plan de energía como estaban.
  Siguen los cambios del port (precarga de la caché de shaders, `-NoShaderCache`, lanzador "Jugar en la tele").
- Medición (pvp_direct 90 s, Iris Xe, caché de shaders del jugador): partido a 60 fps, ~4 ms de CPU por cuadro;
  picos sólo en cargas y al compilar shaders nuevos (sin caché: 16-25 ms/cuadro de compile y un parón de 2 s).
  OJO al medir: `ShotEvery` (900 por defecto, 600 en pvp_direct) mete un pico de ~45 ms por captura; para medir
  ritmo usar `-ShotEvery 1000000`. `run.ps1` ahora copia `bin\shadercache` (como el jugador; `-NoShaderCache` = vacía).
- `CachedCompile` (render.cpp) precarga toda la caché en memoria al primer uso (sin abrir archivos en pleno partido:
  el usuario tiene Norton + Avast). Log de purga de cachés con TOPSPIN_PROFILE (tarda ~0,1 ms; no es causa de picos).
- Traba en la tele: la notebook estaba en modo **Duplicar** (panel 60,0036 Hz + Philips HDMI 60,0000 Hz).
  `port\Jugar en la tele.ps1` (acceso directo "Top Spin en la tele" en el escritorio): pasa a "Solo segunda
  pantalla" mientras haya algún TopSpin.exe vivo (los relanzamientos Menu<->Game no cortan) y vuelve a Duplicar.
- Windows: optimizaciones del sistema y su reversión en `optimizacion_backup\` (revertir_todo.ps1).

## F4 Sonido (HECHO, aprobado por el usuario 2026-12-03)
- `port/src/audio.cpp` (nuevo; reemplaza el DirectSound silencioso de `d3d_headless.cpp`): DirectSound Xbox sobre
  XAudio2 2.9 (`xaudio2.lib`). Buffers (SetBufferData/SetFormat/SetPlayRegion/SetLoopRegion/SetCurrentPosition/Play/
  Stop/StopEx/GetStatus/GetCurrentPosition) y streams XMO (Process/Flush/FlushEx/Discontinuity/Pause/GetStatus);
  volumen (1/100 dB), pitch (absoluto: 48 kHz * 2^(p/4096); `XAudioCalculatePitch` implementado), mixbins -> estéreo
  (0 FL, 1 FR, 2 C, 4/5 traseros, 6-9 XTLK; 3 LFE y 10+ efectos se ignoran). Decodificación Xbox ADPCM (0x69, 36 bytes x
  canal -> 64 muestras; el sample del encabezado sólo inicializa el predictor) y PCM 8/16. Todo el audio del juego es
  ADPCM (44,1 kHz mono SFX/voces, 48 kHz estéreo música/público). Paquetes completados en hilos guest (AudioPump).
  Voces -> submix (medidor) -> master. `TOPSPIN_NOSOUND=1` = modo silencioso viejo; `TOPSPIN_VOLUME=0..100`;
  `TOPSPIN_AUDIOSTATS=1` = picos/RMS/voces cada 2 s, paquetes por stream y línea de tiempo por voz (P=Pause, pk=paquete,
  D=Discontinuity, F=Flush, done). El banco corre con volumen 0 salvo `run.ps1 -Sound`.
- **Voces 3D** (golpes, voces): sus mixbins sólo son reverb (10) + LFE (3); el HRTF/3D no está emulado -> se reproducen
  centradas. Calculate3D/GetVoiceData/Set3DVoiceData son no-op (sin atenuación por distancia ni paneo).
- **Timers y DPC del kernel (HECHO, clave)**: XACT procesa sus eventos (arrancar sonidos preparados, etc.) desde un DPC
  (rutina 0x1c18df en Game) programado con `KeSetTimer` (tiempo absoluto). Antes no se entregaban: los efectos quedaban
  preparados (`Pause(3)`) y sólo sonaban todos juntos al final de cada punto. `kernel.cpp`: hilo DPC con lista de
  timers (KeSetTimer/KeSetTimerEx/KeCancelTimer, periódicos, señalan el objeto timer), KeInsertQueueDpc/KeRemoveQueueDpc,
  y exclusión mutua global al elevar IRQL a DISPATCH (KeRaiseIrqlToDpcLevel/KfRaiseIrql/KfLowerIrql), que es como XACT
  se protege de su DPC (FUN_001bc3c1/1bc3e3). `Pause(3)` en DSOUND = "no activar hasta Pause(0)" (verificado en
  CMcpxStream::Pause 0x1e8c44). Streams que reciben `Discontinuity` sin paquetes = ondas vacías (XACT marca 0xdead).
- Medido (volumen 0, medidor previo al master): picos 0,2-0,9 en el partido según eventos, 6-11 voces, 0 glitches.
- **Audio de videos XMV (HECHO)**: `xmv.cpp` abre la pista AAC del MP4 con un segundo IMFSourceReader (PCM 16 bits),
  reporta 1 pista en el descriptor y `EnableAudioStream` devuelve una voz "externa" de `audio.cpp`
  (`AudioExternalCreate/Submit/QueuedMs/Stop`) que el juego maneja como su stream DirectSound; `GetNextFrame` la mantiene
  ~200 ms adelante. La intro (Microsoft, PAM, XSN, attract) pide audio; las vistas previas del menú no (decisión del juego).
- Regresión con timers/DPC + audio (2026-12-02 16:00): intro PASS, pvp_01 (menú -> partido -> menú) PASS, pvp_direct PASS;
  57-60 fps.
- Pendiente: que el usuario lo escuche (balance, golpes, árbitro, comentarios, música del menú); 3D/paneo y atenuación
  por distancia (implementar Calculate3D o dejar correr nativo el calculador de DSOUND); reverb I3DL2; liberar las voces
  XAudio2 de videos cerrados (hoy sólo se detienen).

## Marcador (HECHO, 2026-12-02)
- **Causa**: el HUD del partido (panel de puntaje entre puntos, "ATTITUDE NOW", "Y FOR REPLAY", Out/Let/Break point,
  velocidad, barra de potencia...) se dibuja con FVF (pipeline fijo) desde VERTEX BUFFERS (`DrawVertices` /
  `DrawIndexedVertices` con un FVF en SetVertexShader). `DrawProg` en `d3d_headless.cpp` descartaba en silencio todo draw
  no programable. Ahora usa el camino FVF de `RenderDrawUP` leyendo el stream 0 (+ start / BaseVertexIndex). Contador
  `draw FVF-VB:*`.
- HUD = `Media\Xpr\HUDEng.xpr` (85 texturas DXT: Score\background, Score0..40, Set0..7, Ball, Rule\*, Speed\*, Trigger\*,
  InTheZone\*) + `GamePart\Pml\HUD\*.pml`; los nombres de jugadores son `<jugador>ScoreName.dds`. `ShowHUD` ([Part] de
  GamePart.ini, default 1). Código: Game 0xfd4e5 (carga Score.pml), 0xeab40 (lee ShowHUD).
- **Primer plano entre puntos con fondo negro + recuadro arriba a la izquierda (ARREGLADO)**: el VS de vértices
  pre-transformados (XYZRHW) pasaba píxeles a NDC siempre con 2/640, 2/480; en targets offscreen (320x240 del
  desenfoque de fondo, 160x120 del golpe potente) el contenido quedaba en un cuarto. Ahora usa el tamaño del target
  actual (`g_curW/g_curH`). Se ve el estadio desenfocado detrás del jugador.
- Diagnóstico nuevo: `TOPSPIN_TEXTRACE=lo-hi` (hex) loguea binds de texturas con Data en ese rango (hasta 24/frame);
  `TOPSPIN_TRACE_IO` ahora incluye el buffer destino de cada NtReadFile (sirve para saber dónde cargó un XPR).
  `tools\ghidra_scripts\Decomp.java` + proyecto Ghidra persistente en `C:\gh\proj` (TS, Game ya importado y analizado):
  `analyzeHeadless C:\gh\proj TS -process TopSpin-Game.exe -noanalysis -scriptPath C:\gh\scripts -postScript Decomp.java
  <out> 0xADDR x:0xADDR s:texto c:0xADDR` (con `JAVA_TOOL_OPTIONS=-Dapplication.settingsdir=C:\gh\settings`).
- Escenario `zz_hud.psd1` (PvP directo 60 s, capturas cada 20 frames).

Histórico de la investigación (capturas en `tests\runs\20261201_234*`):
- En 2 min de partido PvP NO aparece ningún panel de puntaje entre puntos (sólo el cartel físico de velocidad "69 mph").
- Escena de transición de 1 frame (frame ~810): fondo negro + imagen del frame anterior en un cuadro 320x240 arriba a la
  izquierda = contenido de un target offscreen 320x240 fmt 0x1E (LIN_X8R8G8B8) que el juego llena con el back buffer
  (copia GPU). Se crea un target 320x240 nuevo en cada transición (815F3000, 81637000, 816F9000...).
- `Media\Rui\Match.rui` es el menú de PAUSA (InGameMain), no el marcador: el marcador lo dibuja el código del juego.
- Próximos pasos: volcar (`TOPSPIN_DUMPFRAME`) un frame justo después de un punto GANADO y buscar draws de texto /
  sprites del marcador que falten (texturas de fuente, targets 320x240, Clear con rects sin implementar, alpha del RT
  0x1E: hoy se crea B8G8R8X8 = alfa 1); comparar con el juego original (pedir captura al usuario si hace falta).

## Estructura
- `game/` disco extraído completo (D:). `extracted/` copia parcial de análisis.
- `tools/xdvdfs.py` (listar/extraer ISO XDVDFS), `tools/xbe_info.py` (headers XBE, `pe` convierte XBE->PE para Ghidra).
- `analysis/pe/TopSpin-*.exe` XBEs convertidos a PE (Ghidra vía REA los abre bien). `analysis/iso_listing.txt`.
- `port/` el port:
  - `src/launcher.c` -> `TopSpin.exe` (base fija 0x10000, .bss enorme para reservar 0x10000-0x813000).
  - `src/core_main.cpp` -> `TopSpinCore.dll`: CoreMain, carga XBE, parches FS, hilos, VEH, watchdog.
  - `src/kernel.cpp` tabla de 145 exports xboxkrnl (ordinal, nombre, nargs) + implementaciones, stubs de traza.
  - `src/files.cpp` sistema de archivos Xbox -> carpetas host.
  - `build.bat` (VS2019 BuildTools x86, `cl` 14.29). Compilar: `port\build.bat`.
  - Ejecutar: `port\bin\TopSpin.exe` (arranca el Menu, sin watchdog). Pruebas: `--xbe "TopSpin(Game).xbe" --timeout 25`
    -> log `port\bin\TopSpin.log`.
  - `port/bin/xboxhdd/` disco duro emulado (E=saves, X/Y/Z=cache, *.img = volúmenes crudos).

## Juego: hallazgos clave
- 12 XBEs modulares que se lanzan entre sí con XLaunchNewImage (HalReturnToFirmware + LaunchDataPage):
  default(Intro: videos) -> Menu -> Game/Career/Training/Shop/PlayerCreator/Online. `TopSpin(Stop).xbe` = CrashScreen.
- Motor "Rapid" (PAM Development), Lua 5.0 beta, GUI RUI, assets en `.wad` (formato PAM_PAK), audio XACT (.xwb), videos .xmv.
- `GamePart.ini` permite arrancar Game.xbe con cancha/jugadores fijos (útil para pruebas sin Menu).
- Main.ini tiene flags debug (CrashScreen=1, RedScreen=1, BlockOnAssert=1).
- Crash original en xemu = bug de xemu (issue #380, assert APU `segment_offset != 0`), no del juego.

## Detalles técnicos ya resueltos (etapa 1)
- Windows ocupa memoria baja antes de main -> launcher en 0x10000; la DLL hace NtUnmapViewOfSection y VirtualAlloc.
- El kernel de Windows lee el header PE en 0x10000 al crear hilos -> header híbrido: "MZ" + NT headers dentro
  de la firma RSA del XBE (WritePeStub). El juego no chequea "XBEH".
- Accesos fs: parcheados a TEB.TlsSlots: fs:[4]=StackBase/TLS (164), fs:[0x20]=PRCB (10), fs:[0x24]=IRQL (12),
  fs:[0x28]=KTHREAD (8), fs:[0x58] (2). fs:[0] (SEH) se deja nativo.
- TLS Xbox: bloque justo debajo de fs:[4]; índice TLS = -(TlsSize/4); TlsData[0]=TlsData+4; KTHREAD+0x28=TlsData.
  TlsSize hilo principal = round4(raw+zerofill)+12 (=0x114).
- XAPI lee header PE del kernel en 0x80010000 (chequea sección "INIT") -> header falso con ".text".
- Rutas con RootDirectory==(HANDLE)-3 son relativas a \??\ (ObDosDevicesDirectory).
- Cache DB en Partition0+0x800; formatea Partition5 (Z) con clusters de 64KB; NtQueryVolumeInformationFile
  debe reportar sectores/cluster reales (lee header FATX de Z.img).
- XAPI cierra el handle de hilo enseguida: se usa handle duplicado propio.
- Memoria contigua en 0x80000000 (64MB, exe LARGEADDRESSAWARE).

## Estado
- **Etapa 1 COMPLETA**: Game.xbe corre nativo hasta Direct3D init, que lee registro NV2A 0xFD001804 desde
  EIP 0x1b0507 (sección D3D). Ahí el VEH frena a propósito.
- **Etapa 2 COMPLETA**: funciones XDK identificadas (XbSymbolDatabase), capa de hooks (310 funciones en Game,
  124 con implementación), input sobre XInput, D3D/DSound headless. El juego carga cancha y jugador y presenta
  el primer frame sin GPU. Primer pendiente: corrupción de heap durante la carga (ver "Estado al cerrar la etapa 2").
- **Bloqueos pre-etapa 3 RESUELTOS (2026-11-30)**: ver "Arreglos previos a la etapa 3". Game.xbe corre headless
  estable: carga cancha/jugadores/RUI/audio, loop principal a ~30-60 fps (1200 frames en 40 s), 0 excepciones;
  termina solo por el watchdog.
- **Etapa 3 (EN CURSO)**: renderer D3D11 real. Ver "Etapa 3" abajo.

## Objetivo confirmado con el usuario (2026-11-30)
Juego de PC independiente: `TopSpin.exe` + datos del disco, sin emulador (el x86 original corre nativo; HLE reemplaza
el hardware Xbox por D3D11/XAudio2/XInput). Todo el juego (menús, partidos, modos, canchas, jugadores) sin errores;
carrera más adelante.

## Etapa 3: gráficos D3D11
Plan:
- 3a. Ventana + D3D11 + swapchain, Clear y Present. **HECHO**: `port/src/gfx.cpp` (ventana en hilo propio, 2x la
  resolución Xbox, Alt+Enter pantalla completa, cerrar = salir; Present con vsync reemplaza el Sleep de 60 Hz;
  teclado solo con foco). `TOPSPIN_HEADLESS=1` vuelve al modo sin ventana. Verificado: Intel Iris Xe, ~60 fps, 0 errores.
- 3b/3c/3d (parcial). **HECHO (2026-11-30): la pantalla de título de Menu.xbe se ve completa y correcta** (logo, tenista,
  cancha, PRESS START) y en Game.xbe se ven los diálogos de UI. Falta la escena 3D del partido (ver "Siguiente").

### Relevamiento (TOPSPIN_DRAWSTATS=1, log cada 120 frames)
- Game (partido): ~280-390 DrawIndexedVertices/frame con vertex programs cargados por LoadVertexShaderProgram +
  SelectVertexShaderDirect (handle 0 en SetVertexShader), ~26 draws de UI con CreateVertexShader, 1 quad FVF XYZRHW|TEX2
  de post-proceso (textura lineal 640x480, UV en texels), 10-30 BeginPush/EndPush por frame.
- Menu: 5 DrawIndexedVertices + ~3 DrawVerticesUP (quads) por frame, todo con CreateVertexShader (10 programas).
- Texturas: DXT1/DXT3/DXT5, A8R8G8B8/R5G6B5/A1R5G5B5 swizzled, A8, LIN_A8R8G8B8. Primitivas: 5,6,8,9.

### Implementado
- `port/src/xgfx.h`: interfaz HLE <-> renderer. `XTexDescribe` describe cualquier textura (propia o del juego).
- `port/src/render.cpp`:
  - Texturas Xbox -> D3D11 con caché (clave Data+formato+tamaño, hash muestreado para detectar cambios, se liberan si no se
    usan 10 s): des-swizzle Morton (rectangulares ok), DXT1/3/5 -> BC1/2/3, 16/32 bits, A8, L8, AL8, A8L8 -> BGRA8.
    Texturas lineales: UV en texels -> se normalizan en el shader. Sin soporte aún: P8 (paleta), cubemaps, YUV.
  - Render states leídos de la tabla del juego (`D3D_g_RenderState`); índices XDK 5558 verificados con los D3DRS_* del
    symbol table (simples 0-91, diferidos 92-135, complejos 136-165). `SetRenderState_Simple` (método NV2A) -> índice;
    setters complejos guardan en la tabla. `RenderDefaultStates()` pone los defaults Xbox (el CreateDevice original lo hacía:
    sin eso COLORWRITEENABLE=0 y no se veía nada). Blend/depth/cull/alpha test -> estados D3D11 cacheados.
    DepthClipEnable=FALSE (NV2A clampa en vez de recortar).
  - Draws FVF pre-transformados (XYZRHW) por CPU.
  - Vertex shaders programables: `CreateVertexShader` guarda declaración (stream/offset/registro/tipo, SKIP, CONST) y
    programa; vértices convertidos en CPU a float4 por registro (FLOAT1-4, D3DCOLOR, SHORT, NORMSHORT, PBYTE, NORMPACKED3,
    FLOAT2H); shader HLSL compilado por programa y cacheado; pixel shader genérico D0 * tex0(T0) + alpha test.
  - Constantes: 192 registros (índice hardware = D3D + 96). Hooks de SetVertexShaderConstant1/1Fast/4/NotInline/
    NotInlineFast (fastcall, registro ya con +96) y GetVertexShaderConstant (D3D). SetViewport escribe c-38/c-37 (=hw 58/59).
- `port/src/vsh.cpp`: decodificador del microcódigo NV2A (campos MAC/ILU/A/B/C/salidas, a0.x relativo, FINAL),
  desensamblador (se loguea al crear cada shader) y generador HLSL. Las salidas en espacio de pantalla (epílogo estándar
  Xbox: `mul oPos.xyz, r12, c-38` + `rcc r1.x, r12.w` + `mad oPos.xyz, r12, r1.x, c-37`) se vuelven a clip space usando
  C[58]/C[59].
- `D3DDevice_SetIndices` corre NATIVO (`HookKeepNative`): escribe el global sin símbolo D3D__IndexData (0x165bb4 en Menu)
  que el DrawIndexedPrimitive inline del juego suma a StartIndex; BaseVertexIndex se lee de device+0x1C.
- Diagnóstico: `TOPSPIN_SCREENSHOT=N` (BMP de los frames N y 2N en bin\), `TOPSPIN_DUMPFRAME=N` (cada draw programable del
  frame N: estados, constantes c0-c3, vértices), `TOPSPIN_DUMPTEX=1` (texturas no-DXT decodificadas a BMP),
  `TOPSPIN_DEBUG_FORCE=1` (estados neutros en draws FVF). El VEH nombra función+línea (dbghelp+PDB) cuando el AV es en
  código nuestro.
- Audio (para que Menu corra): streams con vtable XMediaObject (Process completa los paquetes al instante), GetVoiceProperties.
- Ghidra: `analysis/purge_Menu.txt` generado; `analysis/pe/TopSpin-Menu.exe` creado.

### Escena 3D del partido (HECHO parcial, 2026-11-30)
- Memoria de programa NV2A (136 instrucciones): `LoadVertexShaderProgram`/`LoadVertexShader` copian microcódigo a una
  dirección; `SelectVertexShaderDirect(pVAF, Address)`/`SelectVertexShader` ejecutan desde ahí hasta FINAL. VAF =
  16 x {StreamIndex, Offset, Format, TessType/Source} (16 bytes c/u). Cada combinación programa+VAF se cachea como shader.
- Push buffer (`EndPush`): se decodifican cabeceras NV2A (count bits 18-28, no-incremental bit 30, método bits 2-12).
  Manejados: 0x1EA4/0x0B80 (carga de constantes), 0x1E9C/0x0B00 (carga de programa), 0x17FC SET_BEGIN_END +
  0x1818 INLINE_ARRAY (draws con vértices inline: ~20K dwords/frame en el partido; layout = VAF del shader actual,
  stride = max(offset+tamaño) del stream 0). Otros métodos se cuentan en drawstats ("push methods (not handled)").
- Resultado: el estadio 3D se dibuja (tribunas, silla del umpire, cielo, marcador) pero oscuro/incompleto: falta la
  combinación de pixel shaders (ver Siguiente 1).
- Rendimiento: de ~15 fps a ~50 fps. `TOPSPIN_PROFILE=1` loguea ms/frame por categoría y texturas recreadas.
  * Caché de vertex buffers convertidos (clave layout+rango+punteros, hash muestreado de 32 puntos por stream); UP e
    inline no se cachean.
  * Texturas: camino rápido por (Data, Format, Size) del header, validadas como máximo 1 vez por frame (~1200 binds/frame;
    antes cada bind hacía VirtualQuery + hash = 20 ms/frame).
- Render targets offscreen observados: varios 64x128 R5G6B5 (probablemente sombras/impostores de jugadores); hoy esos draws
  se descartan.

### Pixel shaders y render targets (HECHO, 2026-11-30)
- `port/src/psh.cpp`: generadores HLSL ps_5_0.
  * Register combiners desde D3DPIXELSHADERDEF (60 dwords; mismo orden que D3D__RenderState[0..56] + C0/C1/final
    mapping): hasta 8 etapas RGB+alfa (entradas 8 bits: registro/canal/mapeo de 8 tipos; salidas AB/CD/SUM con dot, mux
    por r0.a, mapeos bias/shift, blue-to-alpha; r0.a arranca en t0.a), final combiner (A*B+(1-A)*C+D, G alfa,
    V1R0 con complementos/clamp, EF). Modos de textura: PROJECT2D/3D, PASSTHRU, CLIPPLANE, BUMPENVMAP(_LUM),
    DOTPRODUCT/DOT_ST/DOT_STR (con PSDotMapping/PSInputTexture). CUBEMAP se muestrea como 2D (falta cubemaps).
  * Pipeline fijo (pixel shader 0) desde D3D__TextureState[4][32] (`D3D_g_DeferredTextureState`): COLOROP/ALPHAOP con los
    valores D3DTOP de Xbox (difieren del PC desde 12), args con COMPLEMENT/ALPHAREPLICATE, RESULTARG, TEXCOORDINDEX.
  * Color key (TSS 9: alpha/rgba/kill con COLORKEYCOLOR TSS 30) y ALPHAKILL (TSS 11): el público (impostores R5G6B5
    sin alfa) depende del color key KILL.
  * Las constantes no se hornean: cbuffer b1 (constantes por etapa resueltas con PSC0/C1Mapping + SetPixelShaderConstant,
    tfactor, alpha test, uvScale, bumpenv, fog, colorKey). Shaders cacheados por configuración.
- Samplers por etapa desde TSS (address wrap/mirror/clamp/border, filtros point/linear/aniso, mip, border color).
- Hooks: CreatePixelShader (handle = copia del PSDEF), SetPixelShader, SetPixelShaderProgram, SetPixelShaderConstant,
  SetTextureState_TexCoordIndex/BumpEnv/BorderColor/ColorKeyColor. Defaults de texture stages en RenderDefaultStates.
- Render targets offscreen: cada superficie (por dirección de memoria) es un RT D3D11 (+ depth por tamaño); al usarse luego
  como textura se toma su SRV. Formatos sin alfa -> B8G8R8X8. SetRenderTarget resetea el viewport al tamaño del target
  (como la Xbox). Viewport D3D11 = rect del juego para programas, target completo para XYZRHW. Clear limpia el target
  actual. El juego usa 16x16 ARGB (x4) y ~40 de 64x128 R5G6B5 (impostores del público, en colores falsos que se
  recolorean con DOT_ST + paleta).
- Diagnóstico nuevo: `TOPSPIN_DUMPRT=N` (todos los RT a bin\rt_*.bmp), el volcado de frame incluye texturas por etapa y PS.
- Resultado: menú correcto; partido con cielo, cancha con textura, carteles, silla del umpire y público en las tribunas.

## Etapa 4 (parcial, 2026-11-30): Menu -> partido JUGABLE
- **Cómo se juega hoy**: `port\bin\TopSpin.exe` (sin argumentos arranca `TopSpin(Menu).xbe`, sin watchdog). Teclado (con la
  ventana en foco): Enter=Start, Esc/Backspace=Back, Z/X/A/S=A/B/X/Y, flechas=D-pad, IJKL=stick, Q/E gatillos; o joystick
  XInput. Arranca en pantalla completa (Alt+Enter / F11 alternan; `--windowed` en ventana). Alt+F4 sale.
- **Salto entre XBEs** (`kernel.cpp` HalReturnToFirmware + `core_main.cpp` RelaunchWithXbe): XLaunchNewImage deja el
  LaunchDataPage (ruta "\Device\CdRom0;topspin(game).xbe" + datos del menú) y llama HalReturnToFirmware(2). Se guarda la
  página en `bin\launchdata.bin`, se arranca el mismo exe con `--xbe <nuevo> --launchdata <archivo>` (conserva --game y
  --timeout) y el proceso actual termina. El nuevo restaura la página (KernelSetLaunchData, memoria contigua) antes de XAPI.
  Routine 2 sin página -> default.xbe; otra rutina -> salir.
- **Controles**: se reportan "insertados" 1,5 s después de XInitDevices vía XGetDeviceChanges (como el hardware real).
  Sin eso el menú nunca activaba un pad y PRESS START no respondía.
- **Esperas sobre handles de archivo** (XAPI GetOverlappedResult sin evento): Nt/KeWait* retornan éxito al instante para
  archivos del juego (toda la E/S es sincrónica). `FileIsGuestFile` en files.cpp.
- **Audio silencioso con ritmo real**: los paquetes de streams se completan cuando transcurre su duración (bytes/s del
  formato de DSSTREAMDESC/SetFormat), con status/evento/callback del stream; se bombea desde DirectSoundDoWork, Swap,
  Process y GetStatus (hilos del juego). Completarlos al instante dejaba a XACT en un bucle infinito leyendo el .xwb del
  público (el partido se colgaba tras START).
- **Constantes**: SetVertexShaderConstantNotInline(Fast) recibe la cantidad en DWORDS (verificado en el original:
  `count<<18 | 0xB80`, copia `count` dwords). Tomarla como vec4 pisaba la paleta de huesos -> jugadores sin cuerpo.
- Pruebas automatizadas: `TOPSPIN_INPUT_<MODULO>="ms:BOTON,..."` (MENU, GAME...; botones START BACK A B X Y UP DOWN LEFT
  RIGHT BLACK WHITE LT RT), `TOPSPIN_INPUT_HOLD=ms`, `TOPSPIN_SHOTEVERY=N` (captura cada N frames,
  bin\screenshot_<modulo>_<frame>.bmp), `port\tools_sheet.ps1` arma una hoja de contactos. Secuencia probada hasta el partido:
  `8000:START,11000:START,14000:A,17000:A,20000:A,23000:A,27000:LEFT,29000:A,32000:A,...` (Exhibition, settings, Grand Slam,
  Melbourne, control a Team One, jugadores). `bin\launchdata_exhibition.bin` permite arrancar ese partido directo:
  `TopSpin.exe --xbe "TopSpin(Game).xbe" --launchdata launchdata_exhibition.bin`.
- Resultado verificado con capturas: menú completo -> partido en Melbourne con jugadores animados, saque, rival,
  alcanzapelotas, jueces, público, marcador.
- Pendiente detectado: FVF 0x102 (XYZ|TEX1, ~10 draws/frame) y otros FVF sin XYZRHW necesitan el pipeline fijo de
  transformación (D3DTS Xbox: VIEW=0, PROJECTION=1, TEXTURE0-3=2-5, WORLD=6..9, a verificar); videos XMV (intro, attract);
  audio real (XAudio2 + decodificar Xbox ADPCM); partidas guardadas; probar los demás modos.

### Siguiente (etapa 3, en orden)
1. Calidad del partido: público en silueta oscura (revisar DOT_ST/paleta y mapeos HILO), iluminación general algo oscura,
   verificar sombras de jugadores; cubemaps (reflejos), texturas P8 (paleta), Z-bias, niebla, Clear con rects.
2. Pasar del Menu al partido con LaunchData (etapa 4) para ver a los jugadores en juego con control asignado.
3. Rendimiento restante: ~6 ms/frame en binds de texturas, ~2 ms conversión; compilación de shaders a disco (hitches).
- Nota: el juego arrancado directo (Game.xbe) pide "reconnect the controller to port 1": falta la info de control que
  pasa el Menu por LaunchData (etapa 4) o asignar el control en el arranque directo.

## Plan de etapas
1. Cargador + kernel (hecho).
2. Identificar librerías XDK dentro de cada XBE (en curso).
3. Gráficos: D3D8 Xbox -> D3D11 (primero menús).
4. Control (XInput), audio (XACT/DSound -> XAudio2), videos XMV, salto entre módulos (Menu<->Game), saves.
5. Mejoras (resolución, widescreen, FPS). Carrera al final.

## Etapa 2
Herramienta: `tools/xdk_calls.py <xbe> <out>` lista las llamadas directas (E8) desde `.text` a cada sección de
librería XDK. Resultados en `analysis/xdk_calls_Game.txt` y `analysis/xdk_calls_Menu.txt`:

| Librería | Game: funciones / llamadas | Menu: funciones / llamadas |
|---|---|---|
| D3D (D3D8) | 119 / 1879 | 115 / 1480 |
| XACTENG (audio) | 29 / 44 | 25 / 37 |
| D3DX | 8 / 14 | 7 / 13 |
| XGRPH | 10 / 30 | 10 / 18 |
| DSOUND | 7 / 7 | 5 / 5 |
| XPP (controles USB) | 8 / 13 | 11 / 18 |
| WMADEC | 1 / 2 | 3 / 4 |
| XMV (videos) | - | 8 / 11 |

### Nombres de funciones: RESUELTO con XbSymbolDatabase (usuario autorizó la descarga)
- Clonado en `third_party/XbSymbolDatabase` (MIT, commit 20eced5). CLI compilado: `third_party/xbsdb_build/build.bat`
  -> `XbSymbolDatabaseCLI.exe <xbe> -e` (nombre, calling convention, parámetros).
- Salidas: `analysis/symbols_Game.txt` (423 símbolos), `analysis/symbols_Menu.txt` (425).
- Cruce con el inventario: `tools/xref_symbols.py` -> `analysis/xdk_api_Game.txt`, `analysis/xdk_api_Menu.txt`.
- Cobertura (Game): D3D 111/119 funciones = **97% de las llamadas**; XPP 92%; XGRPH 83%; DSOUND 71%; XACTENG 43%;
  D3DX 0%; WMADEC 0%. Menu igual + XMV 0/8. Quedan 41 sin nombre en Game (la mayor: D3D 0x1B51F0, 45 llamadas).
- Más usadas: SetVertexShaderConstant1Fast (fastcall, 506), SetVertexShaderConstantNotInlineFast (226),
  SetRenderState_Simple (fastcall, 219), SetTexture (109), D3DResource_Release (108), SetPixelShaderConstant (53).
- Buena señal: el juego llama funciones (no escribe el push buffer inline) -> HLE por funciones es viable.
  (Igual verificar los ~8 D3D sin nombre y si alguna función "Fast"/inline toca D3D__PDevice directo.)

Falta (histórico) **ponerle nombre** a cada función (p.ej. 0x1A7FF0 en Game, 108 llamadas = probablemente
D3DDevice_SetRenderState o similar). Opciones:
- (A) Usar XbSymbolDatabase (base de firmas open source de Cxbx-Reloaded para XDK, incluye 5558).
  **Requiere permiso del usuario para descargarla** (pendiente de preguntar / respuesta: ver abajo).
- (B) Manual con Ghidra/REA: decompilar cada destino; la misma librería 5558 está en Menu y Game en
  otras direcciones -> nombrar en uno y transferir al otro por coincidencia de bytes.

Riesgo a verificar: el D3D de Xbox inlinea algunas escrituras al push buffer en el código del juego
(macros del XDK). Si pasa mucho, además del HLE de funciones habrá que interpretar el push buffer.
Cómo verificar: buscar en `.text` accesos al puntero global del device/pushbuffer (D3D__PDevice) fuera de la sección D3D.

### Capa de hooks: HECHA (`port/src/hooks.cpp`)
- `build.bat` copia `analysis/symbols_<N>.txt` a `port/bin/symbols/TopSpin(<N>).txt`; `HooksInstall()` (llamado en
  CoreMain tras KernelPatchThunks) lee esa tabla y pone `jmp` en la entrada de cada FUN de **D3D8 y DSOUND**
  (302 en Game). XAPI/XGRAPHC/XACT siguen nativos.
- Hoy cada hook es un stub: loguea `XDK lib::nombre` + args, devuelve eax=0 limpiando los args de pila según la
  convención, y frena tras `TOPSPIN_HOOK_LIMIT` llamadas (variable de entorno, default 0 = la primera).
- Para implementar una función: asignar `XdkSymbol::impl` (misma convención) antes del bucle de HooksInstall
  (falta una API tipo `HookImplement("D3DDevice_SetTexture", fn)` / tabla por nombre).
- Ojo: en hooks que leen la pila usar `_AddressOfReturnAddress()` (/GS copia parámetros a locales).
- Secuencia observada en Game (TOPSPIN_HOOK_LIMIT=40):
  D3D_SetPushBufferSize(0x100000, 0x8000) -> Direct3D_CreateDevice(0, 1, 0, 0x40, pParams, ppDevice) ->
  D3DDevice_GetDepthStencilSurface2() -> D3DDevice_GetBackBuffer2(0) -> luego crash en **XPP** (driver USB):
  escritura a 0x80000020 en EIP 0x21deca (init del controlador OHCI). Llamado desde 0x000c7160.. (init gráfico del juego).

### Arreglos previos a la etapa 3 (HECHO, 2026-11-30)
Cadena de bloqueos encontrados y resueltos, en orden:
1. **Corrupción del heap XAPI** (la de abajo): causa = `NtAllocateVirtualMemory`/`NtFreeVirtualMemory` del kernel HLE usaban
   VirtualAlloc/VirtualFree, que no devuelven base/tamaño redondeados a página como NT; el heap creía commits en direcciones
   no alineadas. Fix (`kernel.cpp`): llamar directo a ntdll `NtAllocateVirtualMemory`/`NtFreeVirtualMemory` (semántica NT
   exacta), filtrando flags solo-Xbox. `TOPSPIN_TRACE_VM=1` loguea cada llamada.
2. **WBINVD (0F 09) en 0x12e150**: el VEH (`core_main.cpp`) parchea a NOP in situ WBINVD/INVD/CLI/STI.
3. **Texturas "foráneas"**: el juego crea headers D3D de 0x14 bytes propios (`operator new` + `XGSetTextureHeader` +
   `D3DResource_Register`, FUN_00071a20); el HLE leía campos privados de `XRes` fuera de esos 20 bytes. Fix
   (`d3d_headless.cpp`): set `g_ownRes` de recursos propios; para foráneos todo se calcula del header Xbox
   (Data/Format/Size: niveles, pitch, DXT, cubemaps alineadas a 128). GetSurfaceLevel ahora devuelve superficies alias.
4. **`D3D_g_pDevice` (0x1b9438) nulo**: funciones D3D nativas (GetIndices 0x1a9400, etc.) lo leen. Direct3D_CreateDevice
   ahora lo apunta al device falso.
5. **Pila desbalanceada por firmas incorrectas**: XbSymbolDatabase da firmas genéricas; p.ej. `D3DDevice_GetPixelShader`
   en 5558 es `RET 4` (1 arg), no 2. Nuevo: `tools/ghidra_scripts/ExportStackPurge.java` exporta el "stack purge" real
   de cada función -> `analysis/purge_Game.txt` (build.bat lo copia a `bin/symbols/TopSpin(Game).purge.txt`).
   `HooksInstall` corrige los stubs y loguea "CHECK PC IMPLEMENTATION" si una implementación propia difiere
   (GetPixelShader sigue saliendo porque la firma del txt dice 2; la implementación ya es de 1 arg: falso aviso).
   Correr Ghidra headless (falla OSGi/Felix con el settings dir por defecto; usar otro y rutas sin espacios):
   `JAVA_TOOL_OPTIONS=-Dapplication.settingsdir=<dir>` + `analyzeHeadless <proj> X -import <exe> -scriptPath <dir sin espacios>
   -postScript ExportStackPurge.java <symbols.txt> <out.txt> -deleteProject` (falta generar `purge_Menu.txt`).
6. **Registro APU 0xFE80200C** (contador de muestras, DirectSoundGetSampleTime inline en XACT 0x1c14eb): emulado en el VEH
   (48 kHz desde el arranque, `mov eax,[moffs]` y `mov r32,[disp32]`).
7. **DSound silencioso**: CreateSoundBuffer/Stream devuelven objetos (antes NULL), GetStatus=detenido, GetCurrentPosition=0,
   XAudioCreatePcm/AdpcmFormat llenan el WAVEFORMATEX, AddRef/Release=1.
Diagnóstico nuevo en AV: escaneo de pila por direcciones de retorno (`stack scan`), volcado de pila, y
`TOPSPIN_DUMP_AT_AV=addr,addr*` (vuelca memoria; `*` = desreferenciar).
Stubs de audio aún sin implementar (inofensivos en silencio): DirectSoundDoWork, IDirectSoundBuffer_SetBufferData/SetFormat/
SetMixBins/SetOutputBuffer/Use3DVoiceData, IDirectSound_CommitDeferredSettings/SetI3DL2Listener/SetMixBinHeadroom.

### Estado al cerrar la etapa 2 (histórico, ya resuelto arriba)
- `hooks.cpp`: además de D3D8/DSOUND, hookea cualquier función con implementación registrada por nombre
  (`HookImplement(name, fn)`), expone `XdkVariable(name)` / `XdkFunction(name)`. Stubs sin implementar: loguean
  1 vez por función y devuelven 0 (no frenan; `TOPSPIN_HOOK_LIMIT=N` para frenar).
- `input.cpp`: XInitDevices/XGetDevices/XGetDeviceChanges/XInputOpen/Close/GetState/SetState/GetCapabilities sobre
  XInput (mapeo: A/B/X/Y analógicos, Black=RB, White=LB, gatillos). Sin joystick: teclado en puerto 0
  (flechas, Enter=Start, Esc/Backspace=Back, Z/X/A/S=A/B/X/Y, C/D=Black/White, Q/E=gatillos, IJKL=stick).
- `d3d_headless.cpp`: ~120 funciones D3D/DSound con objetos falsos válidos (device, superficies, texturas,
  buffers con memoria contigua real, Data = dirección virtual 0x80xxxxxx), GetDeviceCaps/GetDisplayMode realistas,
  Get2DSurfaceDesc/GetDesc decodificando Format/Size Xbox, BeginPush devuelve buffer descartable, Swap a 60 Hz.
- Watchdog: muestreo de hilos cada 5 s + recorrido de pila por EBP (guest callers) en dumps y access violations.
- **Resultado**: Game.xbe corre headless: CreateDevice 640x480, input por XInput, carga Loadings.xpr, Db.wad,
  Shaders.wad, GameIni.wad, CareerPart.wad, GamePart.ini, GamePart.wad, Players\Sampras00.Wad,
  Environments\RollGarros.Wad, presenta frame 1 y procesa ~25 s (descompresión/carga, EIP 0x8b8e0/0x7609d).
- **Bloqueo actual**: corrupción del heap XAPI. AV write 0 en 0x18f57 dentro de RtlAllocateHeap de XAPI
  (FUN_00018ac3, llamado por calloc 0x16aafb desde 0x16ab2e): un nodo de la free-list tiene puntero nulo ->
  algo escribió fuera de un bloque antes. Después t1 queda esperando para siempre (determinístico).
  Sospechosos: (1) alguna de las 8 funciones D3D sin nombre que corren nativas (sobre todo 0x1B51F0, 45 llamadas;
  también 0x1B2A20, 0x1B52A0) escribiendo en el device falso o siguiendo punteros; (2) un stub que devuelve 0 donde el
  juego espera un tamaño/puntero (revisar las líneas "XDK unimplemented" del log); (3) tamaños de recursos XPR.
  Cómo seguir: interceptar RtlAllocateHeap/RtlFreeHeap de XAPI (0x18ac3 y su free) para validar la heap tras cada
  llamada y encontrar la primera corrupción, o identificar 0x1B51F0 con Ghidra y hookearla.

Próximos pasos concretos (versión anterior de la etapa 2):
A. Hookear también el input: funciones XAPILIB ubicadas en la sección XPP (XInitDevices, XGetDevices,
   XInputOpen, XInputGetState, XInputClose, MU_Init, ...) -> implementarlas sobre XInput. Ver symbols_Game.txt
   (filtrar por dirección dentro de XPP 0x21A780-0x22213C). Tal vez basta con hookear XInitDevices/XGetDeviceChanges.
B. D3D mínimo "headless": Direct3D_CreateDevice que devuelva un device falso, Get*Surface2/GetBackBuffer2 que
   devuelvan superficies falsas (estructuras D3DSurface de Xbox: Common/Data/Lock/Format/Size), Create* que
   devuelvan objetos con memoria, y el resto no-op -> ver hasta dónde llega el loop del juego.
C. Después, etapa 3: implementar de verdad sobre D3D11 (ventana, swapchain, formatos, texturas swizzled, shaders).

Próximos pasos concretos (versión anterior):
1. ~~Decidir (A) o (B)~~ -> (A) hecho.
2. Identificar a mano los D3D sin nombre (0x1B51F0, 0x1B2A20, 0x1B52A0, ...) con Ghidra/REA
   (`analysis/pe/TopSpin-Game.exe`), y la función que toca el GPU en EIP 0x1b0507 (ver symbols_Game.txt,
   probablemente dentro de Direct3D_CreateDevice / init del device).
3. Crear en `port/src` una capa de "hooks": parchear la entrada de cada función XDK con un `jmp` a la
   implementación PC (mismo calling convention: stdcall/thiscall/fastcall según la función).
4. Verificar el riesgo del push buffer inline.


## Sesión 2026-12-08: Roger Federer (de Top Spin PS2) en lugar de Grosjean; Grosjean al lugar de Chang; Chang afuera
Fuente: `Top Spin PS2.iso` (NTSC-U, del usuario). En PS2 Federer es el registro "Sampras" renombrado
(`Players/Sampras00/01.wad`, mismas stats/perfil/estilo que el Sampras de Xbox).
HECHO (herramientas en `port\tools\federer\`, salida en `port\bin\override`):
- `ooo.py`: lector/escritor del formato de modelo Xbox `.ooo` (idéntico byte a byte en los 536 modelos). `pak.py`
  (PAM_PAK), `dff.py` + `ps2geo.py` (RenderWare 3.7 PS2: frames, skin, geometría nativa VIF), `tex.py` (Tex.pak,
  DXT1/DXT5, codificador numpy), `preview.py` (render por software para revisar), `convert.py` (DP2 -> PlayerLod00/01
  + Tex.pak), `mod_federer.py` (instala), `assets\` (lo convertido + miniaturas + ScoreName).
- Conversión: (x, y, -z) * 100/7, winding invertido. Huesos PS2 -> Men.fig por nombre; los de cara sin par ->
  hueso de cara Xbox más cercano; sólo huesos que usan las paletas de los modelos originales (B_machoire_01 no anda).
- **Paleta de huesos (7e): flag 1 = hueso ya aportado por otro objeto.** Sólo las entradas con flag 0 entran en la
  lista combinada del modelo (Game 0x85310/0x86b00); cada entrada se busca ahí (0x86b60) y si no está queda 0xffff
  -> vértices estirados al origen. Primera aparición 0, el resto 1.
- **Tex.pak bpp 8 = DXT5** (no DXT3). Texturas con alfa de PS2 -> DXT5; opacas -> DXT1.
- Slots: el orden de la grilla = orden de las tablas de registros de Db.wad. Se intercambian los punteros de Grosjean y
  Chang (3 tablas) y el registro ChangXX pasa a ser Federer (perfil/estilo/atributos del Sampras, rank de Grosjean);
  TPLayerInfo ChangXX00/01: "R. Federer"/"Sampras"/"Fed". Wads `ChangXX00/01.wad`: modelo, Tex.pak, Player.ini
  (Name = Sampras = clave de estilo/sonidos), ScoreName "R. FEDERER" (`score_name\compose_federer.py`: el ScoreName.dds de
  PS2 dice "P. SAMPRAS"). GameIni.wad: miniaturas Vignette1 (256x256) y VignetteVisage (64x64) DXT5 del PS2.
  ST_Profils_M.rui x4: "Michael"/"Chang" -> "Roger"/"Federer".
- Verificado (escenario `zz_federer`): selector, cara a cara (cabeza, pelo, vincha OK), partido y marcador "R. FEDERER".
PENDIENTE / notas: el árbitro dice el nombre de la clave de sonido (SoundScore.pml del wad, hoy "_Chang"); en PS2 la
nacionalidad de Federer quedó "Estados Unidos" (copiada tal cual). Gambill01 (2da ropa) sigue con LongName
"JM. Gambill" en TPLayerInfo (el mod de Del Potro sólo cambia la primera fila).
- Brillo (2026-12-08, pedido del usuario: Federer brillaba más que el resto): en piel/cara/ropa el alfa de la textura
  es la fuerza del reflejo (2da etapa, textura esfera 0x1892b110). Las de Federer tenían alfa 255; ahora llevan el
  promedio de los originales (piel 32, cara 50, remera 54, short 61; `REFLECT` en convert.py) en DXT5. Verificado en
  el cara a cara junto a Grosjean.

## Sesión 2026-12-22: Rafa Nadal (modelo Tripo AI del usuario) en lugar de Tukur, a la derecha de Kuerten
HECHO (herramientas en `port\tools\nadal\`; instala `mod_nadal.py`, `--undo` restaura `backup\`; ya copiado a `Top Spin (PC)`,
DLL anterior en `backup\PC\`):
- Modelo/ropa/retrato/ScoreName en `TukurXX00/01.wad`, `GameIni.wad`, `Db.wad`, `ST_Profils_M.rui` x4. Zurdo, revés a dos manos.
  Usa las manos del juego (no las del modelo). El usuario lo vio: "Quedó excelente!".
- Estilo de juego propio (según los 2 videos del usuario), en `GamePart.wad`, construido ENCIMA del drive de Del Potro:
  `src\lasso.py` (drive con látigo: raqueta por encima de la cabeza y detrás del hombro que pega; sólo cambia lo posterior
  al contacto, así no toca `Player.evx`), `src\run.py` (corrida baja, inclinada, raqueta alta junto a la cabeza; pies sin mover),
  `src\moves.py` (arma `Player.art`/`Player.adb`). 36 drives + 9 corridas nuevas; nadie más las usa. MoveSpeed y AccelSpeed 10.
- Port (`core_main.cpp`, tras LoadXbe): si existe `override\nadal_moves.txt`, la entrada de estilo 102 (0x2FC9A8) pide su propia
  corrida ("Chang" en vez de "Warren"). Log: "mod: Nadal's own running style".
FORMATOS:
- `Player.adb` (PAM_ADB): reglas de 1140 bytes; nrec 0x28; categorías, valores (40 bytes) y campos desde 0x34. El valor sin uso
  'Rookie' pasó a llamarse 'Chang'. Reglas nuevas al final con Id > 1018.
- `Player.art` (ANI-PR3): cantidad en 0x14; bloques "ANI-RA9" (30 Hz) y al final el mapa de 1083 ids -> índice (-1 = libre).
  Offsets relativos a p+0x5C; cuaterniones 3 x u16 con w >= 0; raqueta = hueso 25 (posición por cuadro).
- `Player.evx`: 2108 pares (primero, cantidad) en 0x20 y 2491 eventos de 4 floats (punto de contacto).
- Estilos en Game.xbe: tabla 0x2FC988, 16 bytes {tabla, estilo, corrida, mano}, atributo Style - 100. 102 lo usa sólo Nadal.
- Látigo en TODAS las canchas: también los drives del grupo Common (a los que recurre el juego) y los 6 deslizados de polvo.
  En polvo el juego pide primero `Style=Clay` (0xA8594 elige la tabla 0x22EA58); el port le da a Nadal una copia que pide
  `Style=Matt` (log: "mod: Nadal's own clay strokes"). OJO: el nombre de estilo tiene que ser uno de los que registra el exe
  (0x232388...): con uno inventado ("Rafa") el juego se cierra al cargar (0x900DD).
- Modelo v2 (`src\body.py`, usado por `export.py`): brazos, torso y cabeza son piezas cerradas aparte (hombro redondeado, cuello
  interno); la remera sólo sigue al torso (antes la espalda seguía a la cabeza = joroba); hombros de la remera +3,6 cm; costados
  de la cabeza pintados (vincha, patilla, oreja, pelo) en vez de la foto estirada. `src\close.py` dibuja los primeros planos.
VERIFICADO (20261222_152934): Nadal vs Federer en París (polvo), 53 s, sin cierres; látigo visible, hombros y remera bien; Robredo
está en la grilla. La cara de cerca y las poses entre puntos se revisaron en dibujos propios, casi nada dentro del juego.
PENDIENTE: el árbitro no dice "Nadal". Federer: triángulos sueltos por un error de `stripify` en `port\tools\federer\convert.py`
(el `strip.py` de nadal\src está bien).

### Nadal modelo v3 (2026-12-22, tarde): cara y brazos rehechos
- Base: cuerpo de `BlakeXX00` (único original con musculosa): remera `VET___000`, hombros `EPL`, brazos `BRS`, manos `MIN`, cabeza
  articulada `VSG` + ojos, párpados y dientes, con sus pesos y strips intactos (sólo se mueven vértices). Short, piernas, zapatillas, pelo
  y nudo de la vincha salen del modelo Tripo (v2, guardado en `nadal\src\base_v2`). Vincha y muñequeras generadas.
- `nadal\src\nadal3.py` (usa `orig.py`): `armfat` = grosor de brazos (kb izq .13, der .07); `face` + `halfway(k=1.)` = forma de la cara
  igual al modelo Tripo (el usuario pidió que sea igual, no un punto medio), más la mandíbula cuadrada (`_p`) y normales recalculadas. En
  `face_tex` la foto (`Rafa imagen.webp`) va con peso completo al frente; `bz` = cejas, `hol` = sombra de mejillas, `isl` = papada.
  Comparar con `cmp3.py` (arriba modelo del usuario, abajo el del juego) y `scenes.py` (primeros planos de la última prueba).
  Trabaja en una carpeta S (`S/x/<jugador>`, `S/out_v2`, `S/Men.fig`); deja `S/out3` -> copiar PlayerLod00/01.ooo y Tex.pak a `assets\`.
- OJO: `tex.encode` reduce en RGBA con PIL y pierde el color donde alpha ~ 0 (motas negras en los mips): usar `enc()` de nadal3.py.
- Objetos 0x79 (rígidos): vértices ya en coordenadas de la figura, el nombre del objeto es el hueso.
- Prueba de primeros planos: `zz_nadal_cerca` (arranca directo en el partido con `launchdata_nadal.bin`, 58 s). 20261222_162211 OK (cara igual al modelo).

## Sesión 2026-12-23: Novak Djokovic (modelo y foto del usuario, carpeta `Djoko\`) en lugar de Robredo, a la derecha de Nadal
HECHO (herramientas en `port\tools\djokovic\`; instala `mod_djokovic.py`, `--undo` restaura `backup\`; ya copiado a `Top Spin (PC)`):
- Grilla: Sampras Hewitt DelPotro Federer Kuerten Nadal **Djokovic** Grosjean | **Blake** (baja al lugar de Robredo) Houston ...
  Orden = tablas de Db.wad; fila = categoría (se intercambian las de Robredo y Blake).
- Stats: Forehand/Backhand/Serve 10, Volley 6 (= 5/5/5/3 estrellas), MoveSpeed 6, AccelSpeed 7. Estilo 100 (Hewitt, revés a dos manos)
  PROVISORIO: falta el video del usuario para su estilo propio (109/111/113/115 = estilos a dos manos del grupo Common sin uso).
- Modelo: `src\djoko.py <S>` = cuerpo de `Robredo00` (chomba con cuello) deformado hacia el modelo Tripo y pintado con la foto; el pelo es
  la malla del modelo. `src\art.py` = retratos y "N. DJOKOVIC"; `src\look.py` = dibujos de control. S = carpeta de trabajo (`S/x`, `S/sn`,
  `S/Men.fig`); la salida `S/out` se copia a `assets\`.
- OJO: las texturas de Tex.pak tienen que medir potencias de 2. Con 384x384 el juego dibuja el objeto con la última textura usada
  (medias negras en el menú, blancas en el partido). `enc()` ahora lo controla.
- Textos: `port\tools\rui_names.py` regenera `ST_Profils_M.rui` desde el disco. Es un ZIP con `.lua` y `.dat` (mismo texto, binario) por
  idioma; los mods anteriores reemplazaban texto sin actualizar tamaños/CRC (ZIP inválido) y dejaban los nombres viejos en el `.dat`.
  Ahora es válido y tiene los cuatro nombres (Del Potro, Federer, Nadal, Djokovic). País nuevo: "Serbia" (PAM_2666734699).
  Si se reinstala un mod anterior, volver a correr `mod_djokovic.py` al final.
VERIFICADO: `zz_djoko` (20261223_115742: grilla, estrellas, cara a cara, partido vs Blake) y `zz_djoko_cerca` (20261223_115413: vs Nadal, 58 s,
primeros planos), sin cierres.
PENDIENTE: movimientos propios (video); el árbitro no dice "Djokovic"; código de país 0x66BB8549 sigue en 189 (España). El modo carrera y la
pantalla de perfil no se probaron.

## Sesión 2026-12-26: movimientos y reglas propias de Djokovic
HECHO (ya copiado a `Top Spin (PC)`; lo anterior está en `port\bin\respaldo_antes_reglas_djokovic\`: DLL, Db.wad, GamePart.wad, LEEME):
- Style 116 (número que no existe en el juego): `djokovic.cpp` le da una entrada propia en la tabla de estilos (parche en 0xA855A), con
  estilo y corrida "Becker" y el revés a dos manos de Hewitt. En polvo usa las deslizadas del juego (`Style=Clay`).
- `port\tools\djokovic\src\moves.py`: drive con final sobre el hombro izquierdo (sin el látigo, que sigue siendo sólo de Nadal), revés a
  dos manos, corrida con la raqueta a la cintura apuntando hacia adelante (pedido del usuario; antes iba hacia atrás), espera más agachada. `src\ver.py` dibuja original y nuevo. El video no
  muestra ningún saque: animación de saque sin cambios.
- `port\src\djokovic.cpp`: 11 ganchos, activos si existe `override\djokovic_reglas.txt` (zona_linea, medidor_lento, velocidad_tiro,
  dispersion, globo_minimo). Moral siempre llena; TopSpin (B) y Safe (A) recortados dentro de la cancha; globo igual salvo calidad
  < globo_minimo; medidor de RT/LT con zona buena de 0,30 (el juego: 0,15) y 15 % más lento; saque apuntado dentro del cuadro.
  Valen también si Djokovic lo maneja la máquina. MoveSpeed 7, AccelSpeed 8.
- BOTONES confirmados con el registro: A safe, B TopSpin, X slice, Y lob, LT drop, RT risk (el supuesto anterior B = slice era falso).
- Diagnóstico: `TOPSPIN_SHOTLOG=1` escribe cada tiro y dónde pica. `port\tests\par.py` juega varios partidos a la vez con un bot
  (`BOT_<botón>`); un nombre terminado en 0 juega sin las reglas. Con 5 a la vez la CPU llega al 100 %: usar 3 o 4.
MEDIDO (pocos tiros; el usuario pidió cortar las pruebas y probar él): 11/11 ganchos, sin cierres, moral 15/1 en todos los tiros de
Djokovic; B 0 afuera de 9; globo 0 afuera de 5; LT 0 afuera (tampoco sin las reglas). RT: soltando entre 0,20 y 0,80 entra (el mismo tiro sin reglas picó
afuera); más lejos sigue yéndose entre 1 y 3 m. La última suavización de esa caída apenas ayuda: si pide más, subir zona_linea.
PENDIENTE: X (slice) no tiene recorte; saque sin medir después de achicar el blanco; golpes y corrida no se miraron de cerca en partido.
- CORREGIDO (2026-12-26, aviso del usuario): Djokovic se deslizaba también en dura. `build_adb` agregaba su estilo a las 19 reglas `Style=Clay`;
  en polvo el juego ya las pide solo, así que se sacó. El registro de tiros ahora muestra la animación (`anim`, 985..1003 = deslizadas):
  dura 0 en 15 golpes suyos, polvo sí (990). Instalado en `Top Spin (PC)`.

## Sesión 2026-12-27: saque y latigazo de Nadal
HECHO (copiado a `Top Spin (PC)`; lo anterior está en `port\tools\nadal\backup\antes_latigazo\`: DLL, Db.wad, nadal_moves.txt):
- Saque de Nadal 7 -> 8 (4 estrellas); volea sigue en 6 (3 estrellas). Visto en la pantalla de elección de jugador. Las estrellas aparecen
  con una animación: una captura tomada justo al cambiar de jugador muestra menos.
- `port\src\nadal.cpp` (nuevo): el drive con animación de látigo sale x1,15 si Nadal corrió de costado >= 3,5 m desde el tiro del rival y llegó
  apurado (>= 2,5 m/s antes del golpe, o calidad < 1). Sólo safe, TopSpin y risk. Sin ayuda de puntería: el blanco es el que elige el juego.
  Valores en `override\nadal_reglas.txt`; ids de látigo en `nadal_moves.txt` (`latigo =`). Vale también si lo maneja la máquina.
- El x1,15 es sobre la velocidad de un tiro normal: se descuenta la penalidad por llegar estirado, y la devolución de emergencia
  (0xA4D70, pace -1, unos 84 km/h) pasa a ser un golpe normal.
- Usa los ganchos de `djokovic.cpp` (NadalLaunch, NadalFrame, NadalInstall): la DLL tiene que compilar los dos archivos.
MEDIDO (Nadal manejado por la máquina, `TOPSPIN_SHOTLOG=1`): 6 latigazos con corrida, 150 a 207 km/h. De los 4 de la última corrida, 3 picaron
adentro y al otro lo devolvió Djokovic sin que el registro anotara el pique. Llegando cómodo no se aplica. Sin cierres en los partidos.
SIN PROBAR: el latigazo con una persona al control.

## Sesión 2026-12-27: Federer, voleas y backhand 5 estrellas, saque que no se va por los costados
- `port\tools\federer\stats.py` (`--pc` = también `Top Spin (PC)`): Backhand y Volley 10 (antes 7 y 9) con sus subatributos; Forehand y Serve
  siguen en 9 (4 estrellas). `mod_djokovic.py` lo llama al final, porque regenera Db.wad desde su respaldo.
- `port\src\federer.cpp`: gancho en 0x9F68B (llamada a 0x9ED70, lanzamiento del saque; this = saque, blanco x/y en +0x94/+0x98, límites de
  puntería en +0x170..+0x184). Mete el blanco 30 cm adentro del cuadro: líneas laterales, línea central y largo. El saque fuerte (RT/LT) mal
  soltado sigue fallando, porque el juego cambia el largo después (medidor > 0,65 largo, < 0,35 a la red).
  Vale también si lo maneja la máquina. Comparte Style 101 con Sampras: se lo reconoce por Backhand = Volley > Forehand = Serve
  (+0xA58, +0xA6C, +0xA44, +0xA80). SI SE CAMBIAN LAS ESTRELLAS, CAMBIAR TAMBIÉN `IsFederer`.
- Registro: "mod: Federer's serve rule on" al empezar el partido y "mod: Federer's serve kept in" en cada saque corregido.
- NO PROBADO en partido (el usuario pidió probarlo él).

## Sesión 2026-12-27: "Djoko Prime" y "Djoko 2026"
HECHO (en `port\bin\override` y en `Top Spin (PC)`):
- Djokovic pasa a llamarse **Djoko Prime** (registro Robredo, Style 116). A su derecha, **Djoko 2026** (registro y archivos Houston00/01,
  Style 117): mismo modelo, estrellas y atributos, con chomba verde, short azul marino y zapatillas blancas.
- La grilla tiene 16 lugares fijos: SALIÓ P. Houston (jugador ficticio) y Grosjean bajó a su lugar (fila de abajo, al lado de Blake).
  Fila de arriba: Sampras Hewitt DelPotro Federer Kuerten Nadal DjokoPrime Djoko2026.
- `djoko.py`, `art.py` y `look.py` aceptan `2026` como segundo argumento (salida `S/out26` -> `assets2026\`). `mod_djokovic.py` instala a los dos;
  en Db.wad los campos de Houston apuntan a los de Robredo salvo nombres, orden y Style. `TOPSPIN_OVERRIDE` = otra carpeta de salida.
- Reglas (`djokovic.cpp`, `Is26`): 2026 conserva moral llena, zona buena de 0,30 y medidor lento. Cambia sólo el tiro mal apuntado: B puede
  pasar las líneas, RT usa los límites originales del juego y LT soltado tarde se abre hacia el costado (soltado temprano va a la red, como en
  el juego). RT y LT soltados dentro de la zona naranja siempre entran (`CannotMiss`). Seguro (A) y globo (Y) quedan como en Prime.
- `par.py`: `TOPSPIN_BIN` = carpeta con otra compilación. El `meter` del registro de tiros es el ya corregido: en Prime 0,65 = apenas fuera de zona.
- `port\bin\respaldo_antes_djoko2026\`: archivos de `Top Spin (PC)` reemplazados (su Db.wad ya tenía a Djoko 2026: no sirve para volver
  atrás; para eso está `mod_djokovic.py --undo`).
VERIFICADO con lo instalado: grilla, estrellas, cara a cara, partido y marcador; 11/11 ganchos, sin cierres. Afuera, 2026: B 2 de 17,
A 0 de 9, Y 0 de 1; con la DLL final, RT y LT: en la zona naranja 0 de 6, fuera de ella 9 de 9 (uno a la red). Prime: B 0 de 5, LT 0 de 6, RT 2 de 5 (soltados lejos de la línea, igual que antes).
PENDIENTE: no se probaron el modo carrera ni la segunda ropa (es la misma) de Djoko 2026.

## Sesión 2026-12-27: retratos del selector de Nadal, Djoko Prime y Djoko 2026
HECHO (en `port\bin\override` y en `Top Spin (PC)`; sólo cambia `GameIni.wad`; lo anterior está en `port\bin\respaldo_antes_retratos\`):
- `port\tools\retratos\retratos.py <carpeta de trabajo> [nadal prime 2026] [-draft]`: dibuja `Vignette1.png` (256x256, la grande) y
  `VignetteVisage.png` (64x64, la grilla) desde el modelo del juego y los deja en `assets\` de cada jugador (`-draft` = prueba rápida, sólo en la
  carpeta de trabajo). `pose.py` = brazos, dedos, raqueta y cabeza; `render.py` = luz, sombras y oclusión. `instalar.py [--pc]` = los pone en `GameIni.wad`.
- Nadal y Prime con la raqueta al hombro (como Federer y Sampras), 2026 de brazos cruzados (como Del Potro).
- Encuadre: el recuadro del menú va de x = 45 a 203 de la imagen de 256; las originales ocupan unos 165 px de ancho y tocan el borde de abajo.
- `mod_djokovic.py` llama a `instalar.py` al final (regenera `GameIni.wad` desde su respaldo, que tiene el retrato viejo de Nadal). OJO: los
  `portrait()` de `nadal\src\art.py` y `djokovic\src\art.py` son los viejos: no copiar sus Vignette*.png a `assets\`.
- Textura por lote: ojos de Nadal = segunda textura del objeto; cuerdas de la raqueta = segunda textura, recortada por alfa.
VERIFICADO: una pasada por el selector del juego (grilla y los tres en grande), sin cierres. `mod_djokovic.py` no se volvió a correr entero.

## Sesión 2026-12-30: Juan Martín del Potro (modelo, altura y golpes propios)
HECHO (en `port\bin\override` y en `Top Spin (PC)`; lo reemplazado está en `port\bin\respaldo_antes_delpotro\`):
- `port\tools\delpotro\mod_delpotro.py [--undo]`: va ÚLTIMO (después de Federer, Nadal y Djokovic). Reemplaza a Gambill (Gambill00/01, las dos
  ropas): modelo y texturas del usuario (`src\delpo.py`), retrato (raqueta vertical al lado de la cabeza), ficha con 198 cm y Style 105 -> 118.
  Estrellas y atributos: sin cambios (el usuario los va a definir). El umpire ya no dice "Gambill".
- Altura 1,98 (`port\src\delpotro.cpp`, `override\delpotro_reglas.txt`, línea `altura`): agranda el esqueleto (x 1,07) después de `0x60190` y también
  la distancia y la altura del punto de contacto (`0x5DF50`, `0x5DEB0`), para que raqueta y pelota coincidan. No es el escalado viejo del dibujo.
- Golpes propios medidos en el video (`src\moves.py`, `src\saque.py`; 107 animaciones nuevas, estilo "Gambill" sólo de él): derecha con raqueta
  alta y armado lejos del cuerpo, bajada tardía y final sobre el hombro izquierdo; derecha a la carrera que termina por encima de la cabeza;
  revés a dos manos con final arriba de la oreja derecha; saque con más flexión, brazo izquierdo sostenido y pierna derecha hacia atrás; corrida
  erguida de zancada larga, con la raqueta alta a dos manos cuando va hacia su derecha. La pose del contacto no se toca.
- Quedan los originales de Gambill/comunes: slice, voleas, smash, globos y dejadas, y el juego en polvo de ladrillo al deslizarse.
- `src\ver.py <S> salida.png <giros> <ids>` dibuja original y nuevo. `djokovic\src\pose.py`: corregido el brazo que se veía estirado en los dibujos.
VERIFICADO: una sola corrida (`zz_delpo_golpes`, 46 s, la cortó el usuario) contra Sampras: 3 de 3 ganchos, escala 1,070, sin cierres.
PENDIENTE (lo prueba el usuario): repeticiones, menú, carrera, polvo de ladrillo, revés y derecha a la carrera en el juego, contacto de cerca.

## Sesión 2026-12-30: Federer, volea con R2 25 % más fuerte y saque de 5 estrellas
- `stats.py`: Serve 10 (antes 9) con sus subatributos; Forehand sigue en 9. Instalado en las dos copias.
- `federer.cpp`, `FedererLaunch` (la llama `LaunchPre` de djokovic.cpp): si pulsó RT/R2 y el golpe es volea, la velocidad se multiplica por
  `kPowerVolley` = 1.25. Volea = la regla de animación tiene `<Qualifier>=<Volley>` (id en 0x40CAC8; Smash 0x40CB78, Baseline 0x40CA18).
  Si llega tan estirado que el juego lo cambia por una devolución de emergencia (pace -1), no se aplica.
- CAMBIÓ cómo se lo reconoce: Backhand = Volley = Serve > Forehand (Style 101). El registro dice una vez por jugador "mod: style 101 ... Federer".
VERIFICADO (par_20261230_154311, 2 partidos de 65 s con el bot en la red): reconoce a Federer y no a Sampras; 34,0 -> 42,5 (177 km/h), sin
cierres. Las que picaron afuera fueron soltadas fuera de la zona del medidor. El saque recortado sigue sin verse en partido con una persona.
- Para probar a cualquiera sin pasar por el menú: el launchdata sólo guarda nombres (0x40C y 0x43C, ej. `ChangXX00`).


## Sesión 2026-12-30: R2 de Nadal con más top spin

- `port/src/nadal.cpp` (`NadalSolve`, `NadalLaunched`, `Answer`), llamado desde `SolvePre` y `LaunchPost` de `djokovic.cpp`. Solo tiros con efecto RISK de Nadal (Style 102).
- El efecto RISK de la pelota (ball+0x2B4, índice 5) se cambia solo durante el lanzamiento y después se restaura: +0x68 giro x1.40, +0x08 caída x1.15, +0x20/+0x24 ángulo del pique x1.20. Medido: pique de unos 125 cm a unos 150 cm (pocos tiros por caso, con mucha variación).
- Respuesta del rival: 12% menos de velocidad y 12% más de dispersión con R2 perfecto. Si el rival llega estirado (pace -1) el juego no usa la velocidad: se abre el ángulo de salida (pace[7]) para que la pelota salga más lenta a la misma distancia.
- Proporción: medidor a 0.15 o menos de la línea = 100%; baja lineal hasta 0 en los extremos.
- Se ajusta en `override/nadal_reglas.txt`: `efecto_riesgo`, `caida_riesgo`, `pique_riesgo`, `respuesta_peor`. El texto sale de `REGLAS` en `tools/nadal/mod_nadal.py`.
- Sin comprobar: que la repetición muestre el mismo pique (no se tocó ese camino).
- La DLL de `Top Spin (PC)` se compiló en una carpeta privada con el doble R2 de Del Potro apagado, porque estaba a medio hacer; las fuentes de `port/src` no tienen ese cambio. Respaldo: `tools/nadal/backup/antes_topspin/`.

## Sesión 2026-12-30: Del Potro, brazos, estrellas y doble R2
HECHO (en `port\bin\override` y en `Top Spin (PC)`; lo reemplazado está en `port\bin\respaldo_antes_doble_r2\`):
- Brazos: la cinemática inversa cuadro por cuadro daba saltos de hasta 180° en codo y muñeca. `src\brazos.py` resuelve toda la animación junta
  (Gauss-Newton con suavidad) y clava la pose del contacto. `src\moves.py` pasó a llamarse `src\golpes.py` (chocaba con el de Nadal en paralelo).
  Medido en las 107: giro máximo por cuadro igual o menor que en las originales; la raqueta se corre 0,3 cm como mucho en el contacto.
- Ficha: derecha 10, revés 6, saque 8, volea 6; MoveSpeed / AccelSpeed / Endurance copiados de Federer. El menú llega a 5 estrellas: las 2 que faltan
  de derecha van en `delpotro_reglas.txt` (`estrellas_derecha`: +10 % de velocidad y la mitad del error en tiros comunes de derecha).
- `port\src\delpotro.cpp`: R2 x1,10 de derecha y x0,80 de revés (`delpotro_moves.txt` = animaciones de revés). Doble R2: al soltar el primero en la zona
  naranja la barra vuelve a correr (gancho del dibujo en 0x9CAE3) y se toca R2 de nuevo; `input.cpp` le esconde ese toque al juego. Los dos perfectos:
  x1,40 y no puede errar; si no, suma en proporción. La máquina lo intenta con `maquina_doble`.
- El juego baja la velocidad si no hay trayectoria que pase la red y entre (x0,9 por reintento, y también dentro del cálculo con flags 0x601): sin arreglo,
  el x1,40 salía a 221 km/h. `DelPotroSolve` le da más caída a la pelota (+0x08 del efecto "risk") sólo durante su tiro.
- Pruebas: TOPSPIN_DELPOBOT=1 (los dos perfectos) o 2 (segundo toque variado); TOPSPIN_SHOTBOT=2 / 3 = pegarle siempre del mismo lado.
VERIFICADO (partidos de 52 s con bot contra Sampras): 10 de 11 R2 a la velocidad pedida (uno, 245 de 273 km/h); los dobles perfectos que registraron pique, todos adentro.
PENDIENTE: probarlo con el control real (segundo toque a mano), doble R2 perfecto de revés, la máquina manejando a Del Potro, saque y corridas a la vista.


## Sesión 2026-12-30: el top spin extra de Nadal es solo de drive
- `NadalSolve` mira la animación del golpe (player+0x548): tiene que estar en `drive = ...` de `override/nadal_moves.txt` (302 animaciones; las escribe `mod_nadal.py` con `moves.drives()`: Shoot + Forehand + Baseline de Player.adb). Revés, voleas y smash quedan como el original, sin penalizar la respuesta.
- Probado con bot: los drives llevan el efecto y los reveses no. Respaldo: `tools/nadal/backup/antes_solo_drive/`.
- La DLL de `Top Spin (PC)` se compiló en privado sin la línea de velocidad (+0x854) de `DelPotroFrame`, que la otra sesión todavía estaba ajustando. `port/bin/TopSpinCore.dll` es la anterior: falta recompilarla desde `port/src`.

## Sesión 2026-12-30: Del Potro corría más rápido que Federer
HECHO (en `port\bin` y en `Top Spin (PC)`; lo reemplazado está en `port\bin\respaldo_antes_velocidad\`):
- Causa 1: sus pasos avanzan 7 % más (`STRIDE` en golpes.py) y el avance de la animación es lo que mueve al jugador.
- Causa 2: los demás arrancan con un clip propio (422, 438, 441, 446, 452, 461, 468, 473 = id de la corrida - 1), que el juego encuentra por la lista de
  transiciones de cada animación. Sus corridas son nuevas, no están en esas listas, y salía de parado a velocidad máxima.
- `delpotro.cpp`, `Speed()`: multiplica el ritmo de reproducción (jugador+0x854, lo calcula 0xA5AE0 con MoveSpeed y el cansancio) por velocidad / 1,07 y
  por la curva de arranque medida a Federer. `delpotro_reglas.txt`: `velocidad = 0.97`. `delpotro_moves.txt`: pasos, corridas, corridas_rectas.
VERIFICADO (bot contra Federer): a fondo 655 cm/s contra unos 674 calculados de Federer; de costado el arranque es parecido al de él.
PENDIENTE: hacia adelante y atrás sale más rápido que Federer en los primeros 0,2 s (330-430 cm/s contra 30-75). Las corridas propias de Nadal
(741, 742) y Djokovic (529, 532) tampoco tienen clip de arranque: no se midió cuánto los acelera.
