#pragma once
// =====================================================================
//  Configuração de hardware — escolhida automaticamente pelo chip:
//   BOARD_JXL_S3_128 (env jxl_s3) -> placa JXL ESP32S3-128 do Felipe
//   ESP32-S3 -> Waveshare ESP32-S3-Touch-LCD-1.28
//   ESP32    -> placa genérica 1.28" (PrincipleBlockDiagram V1.02)
// =====================================================================

#if defined(BOARD_JXL_S3_128)
// ===== JXL / EC-Buying ESP32S3-128 Touch (N16R16) — a placa do Felipe =====
// Pinos extraidos do firmware de fabrica (JXL-ESP32S3-I80) + diagnostico (dez/2026).
// Tela: GC9A01 paralela 8080 8 bits — pinos no platformio.ini (env jxl_s3).
#define BOARD_NAME        "JXL ESP32S3-128 Touch"
#define PIN_TFT_BL        42      // backlight PWM (fabrica: ledc no 42)
#define PIN_TP_SDA         8      // touch CST816 0x15 (diagnostico)
#define PIN_TP_SCL         9
#define PIN_TP_INT        45      // fabrica: attachInterrupt(45, FALLING)
#define PIN_TP_RST         0      // fabrica: pinMode(0,OUTPUT) + pulso antes do touch
#define PIN_BUTTON        -1      // botoes laterais ficam no TCA6408 (ver HAS_TCA6408)
#define BUTTON_SHARES_TP_RST 0
#define PIN_BAT            1      // fabrica: leitura da bateria no GPIO1 (ADC)
#define PIN_LED           46      // fabrica: 2 LEDs WS2812 (GRB) no GPIO46
#define LED_COUNT          2
#define PIN_SPK           -1      // alto-falante: pino ainda nao identificado (testar com o falante)
#define HAS_TCA6408        1      // expansor I2C: bit3 SW cima, bit4 SW meio, bit5 SW baixo,
                                  // bit6 carregando, bit7 RTC (todos ativos em LOW)
#define BAT_DIVIDER     2.0f
#define BAT_DIODE_DROP  0.00f
#define BAT_USB_VOLTS   4.40f
#define BAT_NONE_VOLTS  1.00f
#elif defined(CONFIG_IDF_TARGET_ESP32S3)
// ===== Waveshare ESP32-S3-Touch-LCD-1.28 (ESP32-S3R2, 16 MB flash, 2 MB PSRAM) =====
#define BOARD_NAME        "Waveshare ESP32-S3-Touch-LCD-1.28"
#define PIN_TFT_BL         2      // backlight (MOSFET, ativo em nível alto)
#define PIN_TP_SDA         6      // I2C compartilhado com o IMU QMI8658
#define PIN_TP_SCL         7
#define PIN_TP_RST        13
#define PIN_TP_INT         5
#define PIN_BUTTON         0      // botão BOOT: volta ao mostrador / acorda
#define BUTTON_SHARES_TP_RST 0
#define PIN_BAT            1      // ADC1_CH0, divisor 200k/100k (x3)
#define BAT_DIVIDER     3.0f
#define BAT_DIODE_DROP  0.00f     // sem diodo; ajuste fino com multímetro
#define BAT_USB_VOLTS   4.40f
#define BAT_NONE_VOLTS  1.00f
#else
// ===== Placa ESP32 genérica 1.28" (docs em chinês): GC9A01 + CST816D =====
#define BOARD_NAME        "ESP32 1.28 GC9A01"
#define PIN_TFT_BL        32
#define PIN_TP_SDA        21
#define PIN_TP_SCL        22
#define PIN_TP_RST         4      // também ligado ao botão lateral SW1
#define PIN_TP_INT        19      // também ligado ao botão lateral SW2
#define PIN_BUTTON         4      // SW1 (compartilhado com o reset do touch)
#define BUTTON_SHARES_TP_RST 1
#define PIN_BAT           35      // ADC1_CH7, divisor 20k/10k (x3)
#define BAT_DIVIDER     3.0f
// Queda no diodo Schottky entre bateria e divisor (~0.4 V segundo o manual).
#define BAT_DIODE_DROP  0.40f
#define BAT_USB_VOLTS   4.40f     // acima disso considera "ligado no USB"
#define BAT_NONE_VOLTS  1.00f     // abaixo disso: sem bateria
#endif
// Calibração da bateria: meça com multímetro, compare com a tela "Status" e ajuste BAT_DIODE_DROP.

#define TP_ADDR         0x15

// Se o toque sair espelhado/girado em relação à tela, ajuste aqui:
#define TOUCH_SWAP_XY      0
#if defined(BOARD_JXL_S3_128)
#define TOUCH_INVERT_X     1      // JXL: o toque vem espelhado na horizontal
#else
#define TOUCH_INVERT_X     0
#endif
#define TOUCH_INVERT_Y     0

// Giro da imagem na tela (o toque gira junto automaticamente):
//   0 = original (USB para baixo)
//   1 = 90 graus horario
//   2 = 180 graus
//   3 = 90 graus anti-horario -> pulso ESQUERDO (testado no pulso)
// Se a imagem ficar de cabeca para baixo no pulso, troque 3 por 1.
#define SCREEN_ROT         3

// ---- Rede ----
#define AP_PASSWORD      "relogio123"   // senha do ponto de acesso de configuração
#define MAX_WIFI_NETS     5
#define WIFI_CONNECT_TIMEOUT_MS  15000
#define NTP_TIMEOUT_MS           12000
#define PORTAL_TIMEOUT_MS        (10UL * 60UL * 1000UL)
#define NTP_SERVER_1     "a.st1.ntp.br"
#define NTP_SERVER_2     "pool.ntp.org"
#define NTP_SERVER_3     "time.google.com"
// Geolocalização por IP (ip-api.com: gratuito, sem chave, só HTTP, até 45 consultas/min)
#define GEO_URL "http://ip-api.com/json/?fields=status,country,regionName,city,lat,lon,timezone,offset&lang=pt-BR"
// Clima e busca de cidade: Open-Meteo (gratuito, sem chave)
#define WX_URL  "http://api.open-meteo.com/v1/forecast"   // http: sem TLS (o TLS esgotava a memória junto com o Bluetooth)
#define GEOCODE_URL "http://geocoding-api.open-meteo.com/v1/search"
#define WX_MAX_AGE_S  (70 * 60)   // esconde o clima se ficar mais velho que isso (~1 h)
#define PHONE_WX_EVERY_S  (30 * 60)              // clima pela internet do celular: a cada 30 min
#define PHONE_WX_RETRY_MS (10UL * 60UL * 1000UL) // sem resposta do celular: tenta de novo em 10 min
// Nome no Bluetooth. O Gadgetbridge só reconhece nomes que começam com "Bangle.js".
#define BLE_NAME "Bangle.js Mark 1"
#define PHONE_FRESH_S (90 * 60)   // dados do celular mais novos que isso: dispensa o Wi-Fi

// ---- Energia ----
// Com a tela apagada o ESP32 entra em light sleep e acorda pelo toque ou pelo botão.
// ATENÇÃO (ESP32-S3): o light sleep derruba a USB nativa (porta /dev/ttyACM some),
// o que impede gravar e ver o Serial. Deixe 0 durante o desenvolvimento.
#define ENABLE_LIGHT_SLEEP 0

// ---- Padrões de fábrica (podem ser mudados no relógio) ----
#define DEFAULT_BRIGHTNESS      160   // 0-255
#define DEFAULT_SCREEN_TIMEOUT   15   // segundos (0 = sempre ligada)
#define DEFAULT_SYNC_MINUTES     60   // intervalo de sincronização / atualização de local

// ---- Cores (RGB565) ----
#define C_BG        0x0000
#define C_WHITE     0xF79D   // branco levemente quente
#define C_TEXT      0xCE59   // cinza claro
#define C_GREY      0x8C71   // cinza médio
#define C_DIM       0x52AA   // marcas das horas
#define C_DARK      0x2965   // marcas dos minutos
#define C_PANEL     0x18E3   // fundo de botões
#define C_GOLD      0xE58C   // destaque dourado (#E0B060)
#define C_GOLD_DK   0x6AA6
#define C_GREEN     0x6E4F
#define C_RED       0xE208
