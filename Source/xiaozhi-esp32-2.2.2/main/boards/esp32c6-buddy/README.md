# Asistente de Voz con IA sobre ESP32‑C6 (Xiaozhi)

**Documento técnico** — Curso de Microcontroladores y Microprocesadores

Implementación de un asistente conversacional de voz con inteligencia artificial
sobre el SoC **ESP32‑C6** (arquitectura RISC‑V), integrando un micrófono MEMS
digital **INMP441**, un amplificador Clase‑D **MAX98357A** y una pantalla
**OLED SH1106**, ejecutando el firmware **Xiaozhi 2.2.2** sobre **ESP‑IDF 5.5.2**.

---

## 1. Resumen (Abstract)

Este trabajo documenta el porte del firmware Xiaozhi —originalmente diseñado para
el ESP32‑S3 (Xtensa, doble núcleo, con PSRAM)— a una plataforma **ESP32‑C6**
(RISC‑V, un solo núcleo, **sin PSRAM**). El reto principal de ingeniería fue
adaptar el subsistema de audio: el ESP32‑S3 dispone de **dos controladores I2S**
(uno para captura, otro para reproducción), mientras que el **ESP32‑C6 solo tiene
uno**. La solución consistió en reconfigurar el bus a **I2S full‑duplex con reloj
compartido**, permitiendo que micrófono y amplificador coexistan sobre un único
periférico. El resultado es un dispositivo funcional que captura voz, la codifica
en **Opus**, la transmite cifrada a un servidor en la nube, y reproduce la
respuesta sintetizada, todo dentro de los **512 KB de SRAM** del chip.

---

## 2. Objetivos

- Portar Xiaozhi al ESP32‑C6 creando una definición de placa propia.
- Resolver la limitación de un único periférico I2S mediante full‑duplex.
- Operar sin PSRAM, ajustando el uso de memoria y desactivando el wake‑word
  local (se usa pulsación de botón como *push‑to‑talk*).
- Verificar la cadena completa: arranque → WiFi → activación → conversación.

---

## 3. Arquitectura de Hardware

### 3.1 El SoC: ESP32‑C6

| Característica | Valor |
|---|---|
| Núcleo | RISC‑V de 32 bits, **un solo núcleo**, hasta 160 MHz |
| Memoria | **512 KB SRAM** (≈367 KB útiles para heap), 320 KB ROM, **sin PSRAM** |
| Conectividad | Wi‑Fi 6 (802.11ax, 2.4 GHz), Bluetooth LE 5, 802.15.4 (Thread/Zigbee) |
| Periféricos de audio | **1× I2S**, 1× I2C, 3× SPI, 2× UART, RMT, LEDC (PWM) |
| Interfaz de depuración | USB Serial/JTAG integrado |

> **Contraste clave con el ESP32‑S3:** el S3 es Xtensa de doble núcleo a 240 MHz,
> con PSRAM y **2× I2S**. Estas tres diferencias (I2S, PSRAM, arquitectura)
> determinaron todas las decisiones de diseño de este porte.

### 3.2 Periféricos

| Módulo | Tipo | Interfaz | Rol |
|---|---|---|---|
| INMP441 | Micrófono MEMS digital (24 bits) | I2S (RX) | Captura de voz |
| MAX98357A | Amplificador Clase‑D I2S | I2S (TX) | Reproducción por altavoz |
| SH1106 | OLED monocromo 128×64 | I2C | Interfaz visual (estado, cara) |
| Botón BOOT | Pulsador | GPIO | *Push‑to‑talk* / configuración |

### 3.3 Diagrama de bloques del hardware

```mermaid
flowchart LR
    subgraph MCU["ESP32-C6 (RISC-V @160MHz)"]
        I2S["Controlador I2S0<br/>(full-duplex)"]
        I2C["Controlador I2C0"]
        GPIO["GPIO / USB-Serial-JTAG"]
        WIFI["Radio Wi-Fi 6"]
    end

    MIC["INMP441<br/>Micrófono MEMS"]
    AMP["MAX98357A<br/>Amplificador Clase-D"]
    SPK["Altavoz 4Ω"]
    OLED["OLED SH1106<br/>128x64"]
    BTN["Botón BOOT"]
    NET(("Servidor Xiaozhi<br/>en la nube"))

    I2S -- "BCLK/WS compartidos + DIN" --> MIC
    I2S -- "BCLK/WS compartidos + DOUT" --> AMP
    AMP --> SPK
    I2C -- "SDA/SCL" --> OLED
    BTN --> GPIO
    WIFI <-. "MQTT/TLS + UDP/Opus" .-> NET
```

### 3.4 Mapa de pines (cableado)

| Señal | GPIO C6 | Conectado a |
|---|:---:|---|
| I2S **BCLK** (reloj de bits) | GPIO3 | MAX98357A `BCLK` **+** INMP441 `SCK` |
| I2S **WS/LRCK** (word select) | GPIO2 | MAX98357A `LRC` **+** INMP441 `WS` |
| I2S **DOUT** (datos → altavoz) | GPIO0 | MAX98357A `DIN` |
| I2S **DIN** (datos ← micrófono) | GPIO1 | INMP441 `SD` |
| I2C **SDA** | GPIO6 | OLED `SDA` |
| I2C **SCL** | GPIO7 | OLED `SCL` |
| Botón | GPIO9 | Botón BOOT (integrado) |

### 3.5 El reto técnico central: un solo I2S → full‑duplex

El protocolo I2S usa tres líneas: **BCLK** (reloj de bits), **WS/LRCK** (selección
de canal izquierdo/derecho) y **datos**. En modo *simplex* (como en el ESP32‑S3),
cada dispositivo tiene su propio par de relojes:

```
ESP32-S3 (2 controladores I2S):
   I2S0 ──BCLK0,WS0──► Altavoz
   I2S1 ──BCLK1,WS1──► Micrófono      (relojes independientes)
```

En el ESP32‑C6 esto es **imposible** con un único controlador. La solución es el
modo **full‑duplex**: el mismo periférico genera **un solo BCLK y un solo WS**,
compartidos por ambos dispositivos; solo se separan las líneas de datos
(entrada `DIN` y salida `DOUT`):

```mermaid
flowchart LR
    I2S["ESP32-C6 · I2S0 (MASTER, full-duplex)"]
    I2S -- "BCLK (GPIO3)" --> BUS(("reloj<br/>compartido"))
    I2S -- "WS (GPIO2)" --> BUS
    BUS --> MIC["INMP441 (RX)"]
    BUS --> AMP["MAX98357A (TX)"]
    MIC -- "SD → DIN (GPIO1)" --> I2S
    I2S -- "DOUT (GPIO0) → DIN" --> AMP
```

**Implicación de diseño:** como TX y RX comparten reloj, ambos operan a la misma
frecuencia de muestreo de hardware (24 kHz). El firmware **remuestrea** por
software la señal del micrófono de 24 kHz a los 16 kHz que espera el motor de voz
(y a la inversa en la salida). En el código esto corresponde a la clase
`NoAudioCodecDuplex`, que instancia el canal I2S con **manejadores TX y RX simultáneos**
sobre `I2S_NUM_0`, ranuras de 32 bits, modo mono, canal izquierdo.

---

## 4. Arquitectura de Software

### 4.1 Pila de software (capas)

```mermaid
flowchart TB
    APP["Aplicación Xiaozhi<br/>(máquina de estados, MCP, UI)"]
    subgraph FW["Frameworks y librerías"]
        LVGL["LVGL 9.4<br/>(GUI)"]
        OPUS["Opus<br/>(códec de voz)"]
        SR["esp-sr / dl-fft<br/>(procesado de audio)"]
        LCD["esp_lcd + SH1106<br/>(driver display)"]
    end
    subgraph IDF["ESP-IDF 5.5.2"]
        DRV["Drivers: i2s_std, i2c_master, gpio"]
        NET["Pila de red: lwIP, mbedTLS, MQTT, WebSocket"]
        RTOS["FreeRTOS (planificador, tareas)"]
    end
    HAL["HAL / ROM"]
    HW["Hardware ESP32-C6"]

    APP --> FW --> IDF --> HAL --> HW
```

### 4.2 Abstracción de placa (patrón de herencia)

Xiaozhi define un contrato `Board` del que heredan implementaciones concretas.
La placa de este proyecto, `Esp32C6BuddyBoard`, hereda de `WifiBoard` y provee
el códec de audio y la pantalla. El macro `DECLARE_BOARD` la registra en tiempo
de compilación.

```mermaid
classDiagram
    class Board {
        <<abstract>>
        +GetAudioCodec() AudioCodec
        +GetDisplay() Display
        +GetLed() Led
    }
    class WifiBoard {
        +StartNetwork()
        +EnterWifiConfigMode()
    }
    class Esp32C6BuddyBoard {
        -InitDisplayI2C()
        -InitializeOledDisplay()
        -InitButtons()
        +GetAudioCodec() AudioCodec
        +GetDisplay() Display
    }
    class AudioCodec {
        <<abstract>>
    }
    class NoAudioCodec
    class NoAudioCodecDuplex {
        +I2S0 full-duplex
    }

    Board <|-- WifiBoard
    WifiBoard <|-- Esp32C6BuddyBoard
    AudioCodec <|-- NoAudioCodec
    NoAudioCodec <|-- NoAudioCodecDuplex
    Esp32C6BuddyBoard ..> NoAudioCodecDuplex : crea
```

### 4.3 Pipeline de audio (flujo de datos)

```mermaid
flowchart LR
    subgraph CAP["Captura (subida)"]
        M["INMP441"] --> R1["I2S RX 24kHz"] --> RS1["Resample →16kHz"] --> EN["Opus encoder"] --> TX["UDP cifrado AES-CTR"]
    end
    subgraph PLAY["Reproducción (bajada)"]
        RX["UDP cifrado"] --> DE["Opus decoder"] --> RS2["Resample →24kHz"] --> T1["I2S TX 24kHz"] --> A["MAX98357A → Altavoz"]
    end
    TX -.-> NUBE(("Servidor IA")) -.-> RX
```

### 4.4 Máquina de estados del dispositivo

```mermaid
stateDiagram-v2
    [*] --> starting
    starting --> wifi_configuring : sin WiFi guardado
    wifi_configuring --> starting : WiFi configurado (AP + portal)
    starting --> activating : WiFi conectado
    activating --> idle : "Activation done" (MQTT ok)
    idle --> listening : botón BOOT
    listening --> speaking : respuesta del servidor
    speaking --> idle : fin de reproducción
    listening --> idle : botón BOOT (cancelar)
```

### 4.5 Secuencia de arranque y activación

Reconstruida a partir del log real de la placa:

```mermaid
sequenceDiagram
    participant C6 as ESP32-C6
    participant AP as WiFi (Papitaa)
    participant OTA as api.tenclass.net (HTTPS)
    participant MQ as mqtt.xiaozhi.me (TLS)
    participant UDP as Canal de audio UDP

    C6->>C6: Init OLED (SH1106), I2S duplex, códec
    C6->>AP: Conexión STA (WPA3-SAE)
    AP-->>C6: IP asignada (DHCP)
    C6->>OTA: Consulta de versión / activación
    OTA-->>C6: "Current is the latest version"
    C6->>MQ: Conexión MQTT sobre TLS
    MQ-->>C6: Conectado → "Activation done"
    C6->>C6: Estado → idle
    Note over C6,UDP: Al hablar: MQTT negocia sesión y<br/>abre canal UDP para Opus cifrado
```

### 4.6 Protocolo de comunicación

El firmware separa **señalización** y **audio en tiempo real**:

- **Señalización — MQTT sobre TLS** (`mqtt.xiaozhi.me`): mensajes JSON de control
  (inicio/fin de escucha, parámetros de sesión, negociación del canal de audio,
  llamadas a herramientas MCP).
- **Audio — UDP** con paquetes **Opus cifrados en AES‑128‑CTR** (nonce por
  paquete). Baja latencia; la pérdida ocasional de un datagrama es tolerable en voz.
- **Activación/OTA — HTTPS** (`api.tenclass.net`): verifica versión de firmware y
  registra el dispositivo (identificado por su UUID).
- Existe además una implementación alternativa por **WebSocket** (`websocket_protocol`).

### 4.7 Control por herramientas (MCP)

El asistente expone funciones controlables por el modelo mediante **MCP
(Model Context Protocol)**. En el arranque se registran, entre otras:
`self.get_device_status`, `self.audio_speaker.set_volume`,
`self.screen.set_theme`, `self.reboot`, `self.upgrade_firmware`. Esto permite que
la IA ejecute acciones sobre el hardware (subir volumen, reiniciar, etc.).

---

## 5. Gestión de Memoria y Recursos (medidas reales)

| Métrica | Valor medido |
|---|---|
| SRAM disponible para heap al arrancar | ≈ 367 KB |
| SRAM libre en reposo (*idle*) | ≈ 187 KB |
| SRAM mínima observada (pico de uso) | ≈ 158 KB |
| Frecuencia de CPU | 160 MHz (un núcleo) |
| Tamaño del binario `xiaozhi.bin` | ≈ 2.32 MB |
| Ocupación de la partición de app (3 MB) | 76 % (24 % libre) |

> Operar en ≈187 KB libres sin PSRAM es lo que obliga a **desactivar el wake‑word
> local** (los modelos WakeNet + AFE requieren memoria adicional). Se sustituye por
> *push‑to‑talk* con el botón BOOT.

---

## 6. Mapa de Memoria Flash (8 MB)

Tabla de particiones (`partitions/v2/8m.csv`), modo QIO:

| Partición | Tipo | Offset | Tamaño |
|---|---|---|---|
| nvs | data/nvs | 0x9000 | 16 KB |
| otadata | data/ota | 0xD000 | 8 KB |
| phy_init | data/phy | 0xF000 | 4 KB |
| **ota_0** (app) | app | 0x20000 | ≈ 3 MB |
| **ota_1** (app OTA) | app | — | ≈ 3 MB |
| assets | data/spiffs | 0x600000 | 2 MB |

El esquema **doble OTA** (ota_0 / ota_1) permite actualización de firmware por aire
con reversión segura (*rollback*).

---

## 7. Cadena de Construcción (Toolchain)

```mermaid
flowchart LR
    SRC["Código C/C++<br/>+ sdkconfig"] --> CM["CMake + Ninja"]
    CM --> GCC["riscv32-esp-elf-gcc"]
    GCC --> ELF["xiaozhi.elf"]
    ELF --> BIN["esptool → xiaozhi.bin"]
    BIN --> FLASH["Flasheo por USB (COM13)"]
    FLASH --> C6["ESP32-C6"]
```

- **Framework:** ESP‑IDF v5.5.2 (obligatorio ≥5.5.2; versiones 5.2.x y 6.0.x son
  incompatibles con esta versión del proyecto).
- **Compilador:** GCC para RISC‑V (`riscv32-esp-elf`).
- **Comandos:** `idf.py set-target esp32c6` → `idf.py build` → `idf.py -p COM13 flash`.

---

## 8. Resultados y Verificación

Verificado sobre hardware real mediante el log de arranque por UART (115200 bps):

- ✅ Placa reconocida: `SKU=esp32c6-buddy`, `Init Esp32C6BuddyBoard (I2S full-duplex)`.
- ✅ Pantalla: `OledDisplay: Adding OLED display` (driver SH1106, sin errores).
- ✅ Audio: `NoAudioCodec: Duplex channels created` → `Audio codec started`.
- ✅ Red: conexión WPA3‑SAE, IP por DHCP.
- ✅ Nube: `MQTT: Connected to endpoint` → `Application: Activation done`.
- ✅ Estado final: `activating → idle` (listo para conversar).

---

## 9. Limitaciones y Trabajo Futuro

- **Sin cancelación de eco (AEC):** al no haber AFE, conviene evitar que el micrófono
  capte directamente el altavoz (separación física o *push‑to‑talk*).
- **Sin wake‑word local:** activación por botón. Una vía futura es habilitar
  `USE_ESP_WAKE_WORD` (WakeNet sin AFE), evaluando el margen de memoria.
- **Remuestreo por software:** consume CPU; en un núcleo a 160 MHz es aceptable pero
  medible.
- **Dependencia de servidor en la nube** para el procesamiento de IA (STT/LLM/TTS).

---

## 10. Referencias

- Firmware Xiaozhi: https://github.com/78/xiaozhi-esp32
- Proyecto base (ESP32‑S3): https://github.com/TechTalkies/Xiaozhi-for-XiaoESP32S3
- ESP‑IDF (I2S full‑duplex, esp_lcd): https://docs.espressif.com/projects/esp-idf/
- Códec Opus: https://opus-codec.org/
- Hoja de datos ESP32‑C6, INMP441, MAX98357A, SH1106 (fabricantes).

---

## Apéndice A — Cableado detallado

```
 BCLK (GPIO3) ── MAX98357A BCLK ── INMP441 SCK     (reloj de bits compartido)
 WS   (GPIO2) ── MAX98357A LRC  ── INMP441 WS      (word select compartido)
 DOUT (GPIO0) ── MAX98357A DIN                     (datos hacia el altavoz)
 DIN  (GPIO1) ── INMP441 SD                        (datos desde el micrófono)
 SDA  (GPIO6) ── OLED SDA                          (I2C)
 SCL  (GPIO7) ── OLED SCL                          (I2C)
 INMP441 L/R → GND (canal izquierdo) · MAX98357A VIN → 5V · resto VCC/GND
```

> **Nota de configuración del display:** si en lugar de texto aparecen bandas
> horizontales, el panel es un **SH1106** manejado como SSD1306 (o viceversa).
> Se selecciona el controlador correcto con `CONFIG_OLED_SH1106_128X64=y` o
> `CONFIG_OLED_SSD1306_128X64=y` en `sdkconfig.defaults.esp32c6`.
