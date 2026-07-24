#ifndef BOARD_CONFIG_H_
#define BOARD_CONFIG_H_

#include <driver/gpio.h>

// ============================================================
//  ESP32-C6 Xiaozhi Desk Buddy  (INMP441 + MAX98357A + OLED)
// ============================================================
//
//  IMPORTANTE: El ESP32-C6 SOLO tiene 1 controlador I2S (I2S0).
//  Por eso NO se puede usar el modo SIMPLEX (2 buses) como en el
//  ESP32-S3. Aqui se usa I2S FULL-DUPLEX: el microfono (RX) y el
//  amplificador (TX) COMPARTEN el mismo BCLK y el mismo WS/LRCK.
//
//  --> Cableado obligatorio (compartir reloj):
//        BCLK (GPIO3)  ->  MAX98357A BCLK  +  INMP441 SCK
//        WS   (GPIO2)  ->  MAX98357A LRC   +  INMP441 WS
//        DOUT (GPIO0)  ->  MAX98357A DIN
//        DIN  (GPIO1)  <-  INMP441 SD
//
//  Los pines GPIO4 y GPIO5 (SCK/WS originales del mic) quedan libres.
// ============================================================

// Audio sample rates
#define AUDIO_INPUT_REFERENCE   false
#define AUDIO_INPUT_SAMPLE_RATE  16000
#define AUDIO_OUTPUT_SAMPLE_RATE 24000

// NO definir AUDIO_I2S_METHOD_SIMPLEX  ->  se usa NoAudioCodecDuplex

// I2S full-duplex (reloj compartido entre mic y amplificador)
#define AUDIO_I2S_GPIO_BCLK  GPIO_NUM_3   // BCLK compartido (amp BCLK + mic SCK)
#define AUDIO_I2S_GPIO_WS    GPIO_NUM_2   // WS/LRCK compartido (amp LRC + mic WS)
#define AUDIO_I2S_GPIO_DOUT  GPIO_NUM_0   // Salida de datos  -> MAX98357A DIN
#define AUDIO_I2S_GPIO_DIN   GPIO_NUM_1   // Entrada de datos <- INMP441 SD

// OLED I2C
#define DISPLAY_SDA_PIN   GPIO_NUM_6
#define DISPLAY_SCL_PIN   GPIO_NUM_7
#define DISPLAY_WIDTH     128

#if CONFIG_OLED_SSD1306_128X32
#define DISPLAY_HEIGHT 32
#elif CONFIG_OLED_SSD1306_128X64
#define DISPLAY_HEIGHT 64
#elif CONFIG_OLED_SH1106_128X64
#define DISPLAY_HEIGHT 64
#define SH1106
#else
#error "OLED screen type not selected"
#endif

// Muchos modulos OLED de 0.96\" necesitan espejo; ajusta si se ve invertido
#define DISPLAY_MIRROR_X true
#define DISPLAY_MIRROR_Y true

// Boton BOOT integrado del ESP32-C6-DevKitC-1
#define BOOT_BUTTON_GPIO  GPIO_NUM_9

#endif  // BOARD_CONFIG_H_
