# MultiStream for Linux

**[🇬🇧 English](README.md) · 🇪🇸 Español**

Plugin nativo de **OBS Studio** para **transmitir a varias plataformas a la vez**
con **una sola codificación**, elegir **canvas horizontal o vertical** por canal,
y —lo más importante— **hacer directo a TikTok iniciando sesión con tu cuenta**,
sin pelearte con claves ni servidores.

> Hecho para **Linux**. Funciona igual en **Wayland y X11** — no te saca de tu
> zona de confort.

![MultiStream for Linux — dock dentro de OBS](docs/screenshot.png)

<sub>Mockup del dock: logos reales de cada red, botón activo/inactivo por canal,
y el punto verde 🟢 que indica la cuenta de TikTok conectada.</sub>

---

## ⭐ Directo a TikTok sin complicaciones

La mayoría de plugins te obligan a copiar y pegar una clave RTMP a mano. Aquí no:

- Pulsas **🔗 Conectar con mi navegador** y el plugin **reutiliza tu sesión de
  TikTok** del navegador en el que **ya iniciaste sesión** (Firefox o Chrome/
  Chromium/Brave/Edge).
- Si no hay sesión, te **abre `tiktok.com/login`**; entras normal y vuelves a
  pulsar el botón. Listo.
- El plugin obtiene el **servidor y la clave RTMP automáticamente** usando el
  flujo **TikTok LIVE Studio**, crea la sala con tu título y manda el
  *heartbeat*. **Nunca ve tu contraseña.**
- En el dock, un **punto verde** 🟢 junto al canal indica que la cuenta está
  conectada.

Y por supuesto también puedes transmitir a **Twitch, Kick, YouTube, Facebook,
X, Instagram y Custom RTMP** — cada uno con su logo en la lista.

---

## Qué hace

- **Dock "MultiStream for Linux"** dentro de OBS con la lista de canales y el
  logo real de cada red.
- **Agregar canales**: Twitch, Kick, YouTube, Facebook, **TikTok**, X, Instagram
  y **Custom RTMP**. El servidor RTMP se rellena solo donde es fijo.
- **Botón activo/inactivo por canal** para incluirlo o no en la transmisión.
- **Canvas por canal**: Horizontal (predeterminado) o **Vertical** (usa el canvas
  de **Aitum Vertical**, se detecta solo).
- **Una sola codificación**: el video horizontal se codifica **una vez**
  (heredando los ajustes de tu perfil de OBS) y se reparte a todos los canales
  horizontales. El vertical usa un segundo encoder con su propia resolución para
  que **no salga deformado**. El audio se codifica una sola vez.
- **Botón "Iniciar Live"**: abre una ventana para editar el título antes de
  arrancar, repasar qué canales salen y en qué formato, con la subida estimada.
- **Iniciar / Terminar por canal** y **"Terminar todas"**.
- **Reconexión automática** por canal, sin afectar a los demás.

---

## Requisitos

| Para... | Necesitas |
|---|---|
| **Lo básico (varias plataformas, TikTok, horizontal)** | OBS Studio 30+ |
| **Canal vertical sin deformar** | El plugin **[Aitum Vertical](https://aitum.tv/vertical)** instalado (se detecta solo) |
| **No cargar la CPU mientras juegas** | Encoder por hardware (**NVENC / AMF / QSV**) en tu perfil de OBS — se hereda automáticamente |
| **TikTok** | Haber iniciado sesión en TikTok en tu navegador (Firefox o Chromium) |

Notas importantes:

- **Mismo bitrate/resolución para todos los canales horizontales** (comparten
  encoder). Usa valores que acepten todas tus plataformas (p. ej. 6000 kbps,
  keyframe 2 s, CBR).
- **Subida**: cada canal envía su propia copia. 5 canales a 6000 kbps ≈ 30 Mbps.
  La ventana "Iniciar Live" te muestra la estimación antes de arrancar.
- **Vertical** sólo transmite si **Aitum Vertical** está instalado y activo.

---

## Instalación

### OBS de Flatpak (recomendado en Linux)

```bash
git clone https://github.com/p0l4rT/MultiStream-for-Linux.git
cd MultiStream-for-Linux
bash scripts/build-flatpak.sh
```

El script compila dentro del SDK que coincide con el runtime de OBS
(`org.freedesktop.Sdk`) y contra las libs del propio OBS, e **instala** el plugin
en:

```
~/.var/app/com.obsproject.Studio/config/obs-studio/plugins/obs-multistream/
```

Reinicia OBS y activa el dock **MultiStream for Linux** desde el menú *Docks*.

### OBS nativo (paquete del sistema)

Requiere las cabeceras/libs de OBS (libobs + obs-frontend-api), Qt6, libcurl y
SQLite3.

```bash
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo
cmake --build build
cmake --install build --prefix ~/.config/obs-studio/plugins
```

---

## Uso rápido

1. Abre el dock **MultiStream for Linux**.
2. **＋ Agregar canal** → elige la plataforma y el canvas (H/V).
   - **TikTok**: modo *LIVE Studio* → **🔗 Conectar con mi navegador**.
   - **Otras**: pega el server/clave, o déjalo en el preset.
3. Activa los canales que quieras con su botón.
4. **● Iniciar Live** → escribe el título → **Transmitir**.
5. Para / termina por canal, o **Terminar todas**.

---

## TikTok: cómo funciona por dentro

El canal de TikTok obtiene servidor y clave automáticamente usando **tu propia
sesión**, igual que la app oficial LIVE Studio:

1. Lee tu sesión del navegador (Firefox guarda las cookies en texto plano; en
   Chromium descifra el almacén local). **Nunca pide ni ve tu contraseña.**
2. Habla con la API de TikTok LIVE Studio: crea la sala con tu título, recibe la
   clave RTMP, arranca la salida y manda el *heartbeat* cada 5 s.
3. Al terminar, cierra la sala en TikTok.

> **Responsabilidad**: usar la API de LIVE Studio desde un cliente no oficial
> puede ir contra los Términos de Servicio de TikTok, y TikTok puede cambiar o
> bloquear esa API en cualquier momento. Tu cuenta es tu responsabilidad.
> Alternativa siempre disponible: modo manual con la clave que TikTok te da en
> LIVE Studio / LIVE Access.

---

## Estructura

```
src/
  plugin-main.cpp        Carga del módulo, registro del dock
  config.{hpp,cpp}       Modelo de canales y persistencia (JSON)
  profile-encoder.*      Lee el encoder del perfil de OBS (una sola codificación)
  stream-engine.*        Encoders compartidos + una salida RTMP por canal
  vertical.*             Detección del canvas de Aitum Vertical
  tiktok/
    tiktok-api.*         Cliente de la API webcast de LIVE Studio
    tiktok-session.*     Sesión/cookies por canal
    tiktok-browser.*     Handshake: importa la sesión del navegador del usuario
    tiktok-login.*       Descifrado del almacén de cookies de Chromium
    tiktok-live.*        Orquestación: crear sala, clave, heartbeat, finalizar
  ui/
    multistream-dock.*   Panel principal (logos, botones activo/inactivo)
    channel-dialog.*     Agregar/editar canal
    golive-dialog.*      Ventana "Iniciar Live"
data/icons/              Logos de las plataformas (PNG)
```

---

## Licencia

**GPLv2** (compatible con OBS). La lógica de la API de TikTok se inspira en el
proyecto MIT [`averagenative/tiktok-live-studio-linux`](https://github.com/averagenative/tiktok-live-studio-linux);
no incluye código ni recursos de TikTok/ByteDance. Los iconos de marca proceden
de [Simple Icons](https://simpleicons.org) y pertenecen a sus respectivos dueños;
se usan sólo para identificar cada plataforma.
