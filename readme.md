# Camera_IoT_Vigilancia

Base arquitectónica para construir un sistema de videovigilancia IoT multicámara utilizando **ESP32-CAM (AI-Thinker)** o **ESP32-S3 CAM**, diseñado para operar en **redes con aislamiento de clientes (*AP Isolation*)** y computadoras **Windows sin permisos de administrador**.

Este repositorio proporciona una implementación funcional mínima (captura, túnel seguro por puerto `443`, grabación local en H.264 y panel web) concebida como punto de partida modular para integrar posteriormente autenticación, visión artificial en el servidor (YOLO) o inferencia en el borde (TinyML).

## Arquitectura del Sistema

```text
[ ESP32-CAM (cam1) ] ──┐                                  ┌──► [ Panel Web (127.0.0.1:8000) ]
                       ├──► (WSS / Puerto 443) ──► [ Cloud Relay ] ──► [ NVR Local (Python) ]
[ ESP32-S3  (cam2) ] ──┘       Render.com           (FastAPI)           ├── Stream en vivo (MJPEG)
                                                                        ├── Grabación H.264 (.mp4)
                                                                        └── Buffer OpenCV (YOLO)
```

Al utilizar conexiones salientes **WebSockets sobre TLS (`wss://`)** en el puerto estándar `443`, tanto las cámaras como la computadora receptora evaden el bloqueo de comunicación LAN local sin requerir VPNs, drivers de red ni contenedores Docker.

## Estructura del Repositorio

```text
Camera_IoT_Vigilancia/
├── cloud-relay/              # Servidor intermediario para despliegue en Render
│   ├── main.py               # Enrutador multicámara WebSocket (FastAPI)
│   └── requirements.txt
├── esp32-firmware/           # Proyecto PlatformIO (soporta ESP32-CAM y ESP32-S3)
│   ├── platformio.ini
│   └── src/
│       └── main.cpp          # Captura OV2640 y cliente WSS nativo (RFC 6455)
├── local-nvr/                # Receptor, grabador y visor web local
│   ├── nvr_local.py          # Autodescubrimiento, ingesta y grabación H.264
│   ├── requirements.txt
│   ├── recordings/           # Grabaciones segmentadas por cámara (<cam_id>/*.mp4)
│   └── static/
│       └── index.html        # Interfaz web multicámara
└── scripts/                  # Lanzadores portables para Windows (sin admin)
    ├── abrir_vscode_pio.bat  # Monta unidad P: y abre VS Code + PlatformIO offline
    └── iniciar_nvr.bat       # Monta unidad P: e inicia el NVR con WinPython
```

## Diferencias de Hardware: ESP32-CAM (AI-Thinker) vs. ESP32-S3 CAM (N16R8)

El firmware soporta ambas placas mediante entornos separados en `esp32-firmware/platformio.ini`, pero presentan diferencias críticas de arquitectura, memoria y pines que debes considerar antes de compilar:

| Característica | ESP32-CAM (AI-Thinker) | ESP32-S3 CAM (N16R8) |
| :--- | :--- | :--- |
| **Arquitectura / Entorno PIO** | Xtensa LX6 (`[env:esp32cam]`) | Xtensa LX7 (`[env:esp32s3_n16r8]`) |
| **Memoria Flash y PSRAM** | 4 MB Flash + 4 MB PSRAM (`huge_app.csv`) | 16 MB Flash (QIO) + 8 MB PSRAM Octal (`qio_opi`, `default_16MB.csv`) |
| **Flags de compilación** | Requiere `-mfix-esp32-psram-cache-issue` | **NO usar** ese flag (rompe la compilación). Requiere `-DBOARD_HAS_PSRAM` y `-DCAMERA_MODEL_ESP32S3_EYE` |
| **Conexión USB / Flasheo** | Requiere adaptador USB-Serial externo (FTDI/CH340) y puente `IO0 -> GND` | USB-C integrado (nativo y/o UART). Usa `-DARDUINO_USB_CDC_ON_BOOT=1` para puerto USB nativo o `=0` para UART |
| **Mapeo de pines (OV2640)** | Pines fijos AI-Thinker (`XCLK=0`, `SIOD=26`, `SIOC=27`, etc.) | Pines S3 (`XCLK=15`, `SIOD=4`, `SIOC=5`, etc.). *Nota: nunca usar GPIO 35–37 (reservados para PSRAM Octal)* |
| **Capacidad para IA en borde** | Limitada (sin aceleración vectorial) | Aceleración vectorial SIMD ideal para **TinyML** |

> **Cómo alternar entre placas:** En VS Code, haz clic en el selector de entorno de la barra inferior de PlatformIO (`env:esp32cam` o `env:esp32s3_n16r8`) antes de compilar. En `src/main.cpp`, la directiva `#if defined(CAMERA_MODEL_ESP32S3_EYE)` selecciona automáticamente los pines correspondientes.

## Guía Rápida de Descarga y Ejecución

### Paso 1: Desplegar el Cloud Relay en Render (Una sola vez)

1. Crea un **Web Service** en [Render](https://render.com) conectado a este repositorio.
2. Configura los parámetros de compilación:
   * **Root Directory:** `cloud-relay`
   * **Build Command:** `pip install -r requirements.txt`
   * **Start Command:** `uvicorn main:app --host 0.0.0.0 --port $PORT`
3. En la pestaña **Environment → Environment Variables**, agrega las siguientes **variables secretas** (si tu versión de `cloud-relay` incluye el módulo de seguridad; puedes generar tokens aleatorios con `python -c "import secrets; print(secrets.token_urlsafe(32))"`):

| Variable | Descripción |
| :--- | :--- |
| `CAM_TOKEN` | Token exclusivo para autorizar la publicación desde los ESP32 (`/ws/cam/{cam_id}`). |
| `NVR_TOKEN` | Token exclusivo para que `nvr_local.py` consulte `/api/cameras` y consuma `/ws/viewer/{cam_id}`. |
| `MOBILE_USER` | Usuario de inicio de sesión para el visor móvil (`/mobile`). |
| `MOBILE_PASS` | Contraseña de inicio de sesión para el visor móvil (`/mobile`). |
| `SESSION_SECRET` | Clave secreta interna para firmar la cookie `HttpOnly` de sesión móvil (HMAC-SHA256). |

4. Guarda los cambios, espera a que el despliegue muestre estado **Live** y copia el dominio asignado (ej. `mi-relay.onrender.com`).

### Paso 2: Obtener el Sistema

Elige la opción según el tipo de computadora que estés utilizando:

#### Opción A: PC Pública o sin Administrador (Kit Portable)

1. Ve a la pestaña **Releases** de este repositorio y descarga `Kit_Vigilancia_IoT.7z`.
2. **Antes de descomprimir:** haz clic derecho en el archivo `.7z` → **Propiedades** → marca **Desbloquear** → **Aceptar** *(evita que Windows bloquee los scripts `.bat` por provenir de Internet)*.
3. Descomprime el archivo en el Escritorio o Documentos.

#### Opción B: PC Personal (Con Python 3.12 y VS Code instalados)

```bash
git clone https://github.com/<tu-usuario>/Camera_IoT_Vigilancia.git
cd Camera_IoT_Vigilancia/local-nvr
pip install --only-binary :all: -r requirements.txt
```

### Paso 3: Configurar y Ejecutar

1. **Programar la Cámara (ESP32-CAM o ESP32-S3):**
   * **En Kit Portable:** ejecuta `scripts\abrir_vscode_pio.bat`. *(En PC personal, abre `esp32-firmware/` directo en VS Code).*
   * Edita `CAMERA_ID`, `WIFI_SSID`, `WIFI_PASS`, `RELAY_HOST` y `CAM_TOKEN` (en `esp32-firmware/src/main.cpp` o `src/secrets.h`).
   * Selecciona el entorno de tu placa en PlatformIO (`esp32cam` o `esp32s3_n16r8`), compila y sube el firmware.
2. **Iniciar el NVR Local:**
   * Actualiza `RELAY_HOST` en `local-nvr/nvr_local.py` con tu dominio de Render.
   * **En Kit Portable:** ejecuta `scripts\iniciar_nvr.bat` e ingresa tu `NVR_TOKEN` cuando la consola lo solicite.
   * **En PC personal:** define la variable `NVR_TOKEN` en tu terminal y ejecuta `python nvr_local.py` dentro de `local-nvr/`.
3. **Ver Cámaras y Grabaciones:**
   * **En PC (NVR Local):** abre **`http://127.0.0.1:8000`**.
   * **En Móvil (Android/iOS):** abre **`https://<tu-dominio>.onrender.com/mobile`** e inicia sesión con `MOBILE_USER` y `MOBILE_PASS`.

*(Nota: Los lanzadores `.bat` mapean automáticamente la carpeta del kit a la unidad virtual `P:` mediante `subst` para que PlatformIO y WinPython funcionen de forma 100% portable sin permisos de administrador).*

## Funcionamiento y Explicación del Código

### 1. Firmware del ESP32 (`esp32-firmware/src/main.cpp`)

Implementado en PlatformIO sobre el framework Arduino sin depender de librerías externas de WebSockets para mantener control total sobre la memoria RAM y la negociación TLS con el proxy de Render.

* **Identificación de cámara (`CAMERA_ID`):** Cada placa define un identificador único (ej. `#define CAMERA_ID "cam1"`) que se concatena en la ruta `/ws/cam/cam1`, permitiendo conectar múltiples dispositivos al mismo servidor simultáneamente.
* **Captura optimizada (`initCamera()`):** Configura el sensor OV2640 en formato `PIXFORMAT_JPEG` (`FRAMESIZE_VGA`, `jpeg_quality = 16`) alojando los buffers en la PSRAM (`CAMERA_FB_IN_PSRAM`). El reloj `xclk_freq_hz` se fija en **10 MHz** con `CAMERA_GRAB_WHEN_EMPTY` para evitar saturación del bus DMA y prevenir errores de desbordamiento (`FB-OVF`) mientras opera el Wi-Fi/TLS.
* **Activación del servicio (`wakeRenderService()`):** Antes de abrir el WebSocket, ejecuta una petición `GET /` sobre HTTPS para despertar la instancia gratuita de Render si se encontraba suspendida por inactividad.
* **Cliente WebSocket nativo (`connectWebSocket()` y `sendWsBinaryFrame()`):** Realiza el *handshake* HTTP `101 Switching Protocols` directamente sobre `WiFiClientSecure` y transmite cada fotograma JPEG como una trama binaria RFC 6455 (`0x82`). El enmascaramiento XOR obligatorio del cliente se aplica en bloques de `1024 bytes` para no duplicar el tamaño del fotograma en memoria RAM.

### 2. Servidor Intermediario (`cloud-relay/main.py`)

Aplicación ligera en **FastAPI** que actúa como túnel ciego en la nube (Render.com) sin almacenar video en disco.

* **Gestor multicámara (`MultiCameraManager`):** Mantiene dos diccionarios en memoria indexados por `cam_id`:
  * `self.cameras`: almacena la conexión WebSocket activa de cada cámara (si una cámara se reconecta con el mismo ID, cierra limpiamente la sesión anterior).
  * `self.viewers`: almacena el conjunto de clientes suscritos a cada cámara.
* **Retransmisión no bloqueante (`broadcast()`):** Envía los bytes JPEG recibidos a todos los visores suscritos a ese `cam_id` aplicando un *timeout* de `0.5s` por cliente, evitando que un visor lento congele el flujo de la cámara.
* **Endpoints principales:**
  * `WS /ws/cam/{cam_id}`: Punto de entrada de fotogramas desde el ESP32.
  * `WS /ws/viewer/{cam_id}`: Punto de suscripción para el NVR local u otros visores.
  * `GET /api/cameras`: Devuelve la lista JSON de cámaras conectadas en tiempo real para el autodescubrimiento.

### 3. NVR Local e Interfaz Web (`local-nvr/nvr_local.py`)

Servidor local en Python que se ejecuta sobre `127.0.0.1:8000` (sin alertas del Firewall de Windows ni permisos de administrador) para procesar, grabar y mostrar el video.

* **Autodescubrimiento (`discovery_loop()`):** Consulta cada 5 segundos el endpoint `/api/cameras` de Render. Por cada nueva cámara detectada, lanza automáticamente una tarea asíncrona independiente (`ingest_camera(cam_id)`).
* **Ingesta y estado (`CameraState` e `ingest_camera()`):** Recibe los bytes JPEG del Relay, los decodifica con OpenCV (`cv2.imdecode`) y actualiza dos atributos en memoria:
  * `latest_jpeg`: servido directamente por `/live/{cam_id}` como flujo MJPEG hacia el navegador.
  * `latest_bgr`: matriz `numpy.ndarray` lista para ser consumida por modelos de visión artificial (ej. YOLO/ONNX) sin decodificar dos veces.
* **Grabación compatible con navegadores (`H264SegmentRecorder`):** Utiliza el binario portable de FFmpeg provisto por `imageio-ffmpeg` para codificar los fotogramas en **H.264 (`libx264`, `yuv420p`)** con el flag `-movflags +faststart`. Cada bloque (`SEGMENT_SECONDS`) se escribe en un archivo temporal `.tmp` dentro de `recordings/<cam_id>/` y se renombra atómicamente a `.mp4` solo al cerrarse, evitando archivos corruptos o errores de metadatos en Firefox/Chrome.
* **Panel Web (`static/index.html`):** Consulta `/api/cameras` y `/api/recordings/{cam_id}` periódicamente, muestra el estado en línea/desconectado por pestañas y libera el socket MJPEG anterior antes de cambiar de cámara o reproducir un `.mp4`.

## Extensiones Previstas sobre esta Base

Al ser una arquitectura base abierta, está estructurada para extenderse en tres direcciones directas:

* **Seguridad:** Añadir validación de tokens por cabecera (`X-API-Token`) en `/ws/cam/{cam_id}`, `/ws/viewer/{cam_id}` y `/api/cameras`, y autenticación de usuario/contraseña para el visor móvil mediante variables de entorno en Render.
* **Detección en Servidor (YOLO):** Consumir `cameras[cam_id].latest_bgr` dentro de `local-nvr/nvr_local.py` con `ultralytics` / `onnxruntime` en un hilo secundario (`asyncio.to_thread`) para detectar objetos sin bloquear el streaming.
* **Inferencia en el Borde (TinyML):** Integrar un modelo cuantizado (`INT8`) en el ESP32 (especialmente aprovechando las instrucciones vectoriales del ESP32-S3) para abrir el túnel WebSocket solo al detectar presencia.