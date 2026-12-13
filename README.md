<div align="center">

# WATCH

**W**earable · **A**utonomous · **T**imekeeper · **C**onnected · **H**ardware

![ESP32-S3](https://img.shields.io/badge/MCU-ESP32--S3-E7352C?logo=espressif&logoColor=white)
![PlatformIO](https://img.shields.io/badge/build-PlatformIO-F5822A?logo=platformio&logoColor=white)
![ESP-IDF](https://img.shields.io/badge/ESP--IDF-4.4%20%2B%20Arduino-E7352C?logo=espressif&logoColor=white)
![C++](https://img.shields.io/badge/C%2B%2B-firmware-00599C?logo=cplusplus&logoColor=white)
![TFT_eSPI](https://img.shields.io/badge/display-TFT__eSPI%20%C2%B7%20GC9A01-1E88E5)
![Bluetooth LE](https://img.shields.io/badge/Bluetooth-LE%20(NimBLE)-0082FC?logo=bluetooth&logoColor=white)
![Gadgetbridge](https://img.shields.io/badge/app-Gadgetbridge-3DDC84?logo=android&logoColor=white)
![Autodesk Inventor](https://img.shields.io/badge/CAD-Autodesk%20Inventor-E8A33D)
![Blender](https://img.shields.io/badge/3D-Blender-F5792A?logo=blender&logoColor=white)
![STL](https://img.shields.io/badge/case-STL%20%C2%B7%20PLA-555555)
![License](https://img.shields.io/badge/license-MIT%20%2F%20CC%20BY%204.0-blue)

<img src="docs/images/demo.gif" width="300" alt="WATCH demo">

</div>

> 🌐 **Selecione o idioma / Choose your language**

<details>
<summary><b>🇧🇷 Português (Brasil)</b></summary>

<br>

## Sobre

O **WATCH** é um smartwatch open-source feito do zero com um **ESP32-S3** e uma **tela redonda IPS de 1,28" (240×240, touch)**. O firmware mostra a hora com um mostrador limpo em fundo preto, sincroniza hora, fuso, clima e localização pelo celular (Bluetooth + Gadgetbridge), exibe notificações completas, controla a música e mede a bateria. A case é impressa em 3D em PLA.

O código foi pensado para ser **fácil de continuar**: cada tela é uma função de desenho, as configurações ficam em `config.h` e os fusos horários em `timezones.h`.

<p align="center">
  <img src="docs/images/watch_photo.jpg" width="260" alt="WATCH montado">
  <img src="docs/images/render_exploded.jpg" width="260" alt="Vista explodida">
</p>

## Funções

| | |
|---|---|
| 🕒 **Mostrador** | hora grande, dia da semana, data, clima, bateria e anel dos segundos (pode desligar) |
| 🔄 **Sincronização** | hora e fuso automáticos pelo celular; Wi-Fi/NTP opcional |
| 🔔 **Notificações** | mensagem completa com rolagem, aviso de ligação |
| 🎵 **Música** | tocar/pausar, faixa anterior/próxima e volume |
| 🌦️ **Clima e local** | Open-Meteo pela internet do celular, cidade pelo GPS do celular |
| 🔋 **Bateria** | % calibrada para LiPo e tensão; LED vermelho carregando / verde carregado |
| 🎨 **Tela** | 10 temas de cor, brilho, escurecer/apagar por tempo, modo economia |
| ✈️ **Conexões** | modo avião, Wi-Fi com portal de configuração, despertador |
| 💤 **Energia** | sono leve automático (ESP-IDF) — **~10 h** medidas com 300 mAh |

<p align="center"><img src="docs/images/screens.png" width="600" alt="Telas"></p>

## Hardware

| Item | Detalhes |
|---|---|
| Placa | JXL **ESP32-S3** com tela redonda 1,28" (versão com TCA6408), flash 16 MB — [comprar](https://pt.aliexpress.com/item/1005007942825679.html) |
| Tela | IPS 240×240, controlador **GC9A01** (barramento paralelo 8 bits), touch **CST816** |
| Na placa | RTC PCF85063, IMU QMI8658, carregador BQ25170, regulador TPS63802, LEDs RGB |
| Bateria | LiPo **602030 · 300 mAh** (6 × 20 × 30 mm), 3,7 V, com proteção (PCM) — [comprar](https://www.mercadolivre.com.br/bateria-37v-300mah-6x20x30mm-c-pcm-1c/p/MLB2126332422) |
| Conector | JST/MX 1,25 mm 2 pinos (recomendado, para trocar a bateria sem solda) |
| Case | `hardware/3d/` — base + aro, PLA preto |
| Pulseira | 22 mm, presa com parafusos M2 nas alças |

> ⚠️ O carregador da placa **não protege contra bateria invertida**. Confira a polaridade com o multímetro antes de conectar.

### Impressão da case

- Material: PLA (preto no protótipo), camada de 0,2 mm.
- `case_base_602030.stl`: base com bolso para a bateria 602030, furos dos espaçadores M2 e abertura do USB-C.
- `bezel_ring.stl`: aro que prende a borda da tela.
- Modelado no Autodesk Inventor; os modelos 3D da placa usados nas renderizações foram preparados no Blender.

## Estrutura do repositório

```
WATCH/
├── firmware/          firmware (PlatformIO: ESP-IDF 4.4 + Arduino)
│   ├── src/           relogio.cpp, config.h, fonts.h, timezones.h
│   └── tools/         make_vlw.py (gera fonts.h a partir da fonte Inter)
├── hardware/3d/       STL da case e do aro
└── docs/              imagens, diagrama e vídeo de demonstração
```

## Compilar e gravar

1. Instale o **VS Code** + extensão **PlatformIO IDE**.
2. Abra a pasta `firmware/` no VS Code.
3. Clique em **Build** (✓). A primeira compilação leva **10 a 20 min**, porque o ESP-IDF e o core do Arduino são compilados do zero.
4. Ligue o relógio pelo USB-C e clique em **Upload** (→).

Pelo terminal:
```bash
cd firmware
pio run -t upload
pio device monitor        # logs (115200)
```

> Se você mudar o `sdkconfig.defaults`, apague o arquivo gerado `sdkconfig.jxl_s3_idf` antes de compilar de novo.

## Conectar ao celular (Android)

1. Instale o **Gadgetbridge (versão Bangle.js)**.
2. Procure o dispositivo **"Bangle.js Mark 1"** e pareie.
3. Dê ao Gadgetbridge acesso às notificações e permissão de localização.
4. Nas configurações do dispositivo no Gadgetbridge, ative **Permitir acesso à internet** (clima) e o **GPS do celular** (cidade automática).

## Uso

| Botão | Ação |
|---|---|
| Cima | volta ao mostrador |
| Meio | apaga/acende a tela · **segure 3 s** para ligar/desligar |
| Baixo | abre o menu |

Na tela: toque nos botões; deslize para a direita/baixo para voltar. Menu: **Notificações · Hora e alarme · Conexões · Tela · Desligar**.

## Configuração (`firmware/src/config.h`)

| Opção | Para quê |
|---|---|
| `SCREEN_ROT` | giro da imagem (3 = pulso esquerdo, 1 = pulso direito) |
| `BLE_NAME` | nome no Bluetooth (precisa começar com `Bangle.js`) |
| `AP_PASSWORD` | senha do portal Wi-Fi — **troque antes de usar** |
| `WX_MAX_AGE_S`, `PHONE_WX_EVERY_S` | validade e intervalo de atualização do clima |
| `DEFAULT_*` | brilho, tempo de tela e intervalo de sincronização de fábrica |

## Arquitetura

<p align="center"><img src="docs/images/architecture.png" width="700" alt="Arquitetura"></p>

## Próximos passos

- [ ] Atualização sem cabo (OTA)
- [ ] Ligar sozinho ao conectar o carregador
- [ ] Mais telas (cronômetro, timer, agenda)
- [ ] Sensor de batimentos (ex.: MAX30102)

## Créditos

[TFT_eSPI](https://github.com/Bodmer/TFT_eSPI) · [NimBLE-Arduino](https://github.com/h2zero/NimBLE-Arduino) · [Adafruit NeoPixel](https://github.com/adafruit/Adafruit_NeoPixel) · [Gadgetbridge](https://gadgetbridge.org) · [Open-Meteo](https://open-meteo.com) · [OpenStreetMap Nominatim](https://nominatim.org) · fonte [Inter](https://rsms.me/inter/) (SIL OFL)

## Licença

Firmware: [MIT](LICENSE) · Modelos 3D: [CC BY 4.0](hardware/LICENSE.md)

Feito por **Felipe Pereira Furlaneto** — [github.com/FelipePF22](https://github.com/FelipePF22)

</details>

<details>
<summary><b>🇺🇸 English</b></summary>

<br>

## About

**WATCH** is an open-source smartwatch built from scratch around an **ESP32-S3** and a **1.28" round IPS touch display (240×240)**. The firmware shows the time on a clean black watch face, syncs time, time zone, weather and location from your phone (Bluetooth + Gadgetbridge), shows full notifications, controls music and measures the battery. The case is 3D-printed in PLA.

The code is built to be **easy to extend**: each screen is one drawing function, settings live in `config.h` and time zones in `timezones.h`.

<p align="center">
  <img src="docs/images/watch_photo.jpg" width="260" alt="Assembled WATCH">
  <img src="docs/images/render_exploded.jpg" width="260" alt="Exploded view">
</p>

## Features

| | |
|---|---|
| 🕒 **Watch face** | large time, weekday, date, weather, battery and seconds ring (optional) |
| 🔄 **Sync** | automatic time and time zone from the phone; optional Wi-Fi/NTP |
| 🔔 **Notifications** | full message with scrolling, incoming-call alert |
| 🎵 **Music** | play/pause, previous/next track and volume |
| 🌦️ **Weather & location** | Open-Meteo through the phone's internet, city from the phone's GPS |
| 🔋 **Battery** | LiPo-calibrated % and voltage; red LED charging / green charged |
| 🎨 **Display** | 10 color themes, brightness, dim/off timers, power-saving mode |
| ✈️ **Connectivity** | airplane mode, Wi-Fi with a setup portal, alarm clock |
| 💤 **Power** | automatic light sleep (ESP-IDF) — **~10 h** measured on 300 mAh |

<p align="center"><img src="docs/images/screens.png" width="600" alt="Screens"></p>

## Hardware

| Item | Details |
|---|---|
| Board | JXL **ESP32-S3** with 1.28" round display (TCA6408 revision), 16 MB flash — [buy](https://pt.aliexpress.com/item/1005007942825679.html) |
| Display | 240×240 IPS, **GC9A01** controller (8-bit parallel bus), **CST816** touch |
| On board | PCF85063 RTC, QMI8658 IMU, BQ25170 charger, TPS63802 regulator, RGB LEDs |
| Battery | LiPo **602030 · 300 mAh** (6 × 20 × 30 mm), 3.7 V, with protection circuit (PCM) — [buy](https://www.mercadolivre.com.br/bateria-37v-300mah-6x20x30mm-c-pcm-1c/p/MLB2126332422) |
| Connector | 1.25 mm JST/MX 2-pin (recommended, swap the battery without soldering) |
| Case | `hardware/3d/` — base + bezel, black PLA |
| Strap | 22 mm, held by M2 screws on the lugs |

> ⚠️ The board's charger **has no reverse-polarity protection**. Check the battery polarity with a multimeter before connecting it.

### Printing the case

- Material: PLA (black on the prototype), 0.2 mm layers.
- `case_base_602030.stl`: base with a pocket for the 602030 battery, M2 standoff holes and the USB-C opening.
- `bezel_ring.stl`: ring that holds the edge of the display.
- Designed in Autodesk Inventor; the board models used for the renders were prepared in Blender.

## Repository layout

```
WATCH/
├── firmware/          firmware (PlatformIO: ESP-IDF 4.4 + Arduino)
│   ├── src/           relogio.cpp, config.h, fonts.h, timezones.h
│   └── tools/         make_vlw.py (builds fonts.h from the Inter font)
├── hardware/3d/       case and bezel STL files
└── docs/              images, diagram and demo video
```

## Build and flash

1. Install **VS Code** + the **PlatformIO IDE** extension.
2. Open the `firmware/` folder in VS Code.
3. Click **Build** (✓). The first build takes **10–20 min**, because ESP-IDF and the Arduino core are compiled from scratch.
4. Plug the watch in over USB-C and click **Upload** (→).

From the terminal:
```bash
cd firmware
pio run -t upload
pio device monitor        # logs (115200)
```

> If you change `sdkconfig.defaults`, delete the generated `sdkconfig.jxl_s3_idf` file before building again.

## Pairing with your phone (Android)

1. Install **Gadgetbridge (Bangle.js flavor)**.
2. Scan for **"Bangle.js Mark 1"** and pair it.
3. Give Gadgetbridge notification access and location permission.
4. In the device settings inside Gadgetbridge, enable **Allow Internet Access** (weather) and the **phone GPS** (automatic city).

## Usage

| Button | Action |
|---|---|
| Top | back to the watch face |
| Middle | screen off/on · **hold 3 s** to power on/off |
| Bottom | opens the menu |

On screen: tap the buttons; swipe right/down to go back. Menu: **Notifications · Time & alarm · Connections · Display · Power off** (the on-watch UI is in Portuguese).

## Configuration (`firmware/src/config.h`)

| Option | Purpose |
|---|---|
| `SCREEN_ROT` | image rotation (3 = left wrist, 1 = right wrist) |
| `BLE_NAME` | Bluetooth name (must start with `Bangle.js`) |
| `AP_PASSWORD` | Wi-Fi portal password — **change it before use** |
| `WX_MAX_AGE_S`, `PHONE_WX_EVERY_S` | weather expiry and refresh interval |
| `DEFAULT_*` | factory brightness, screen timeout and sync interval |

## Architecture

<p align="center"><img src="docs/images/architecture.png" width="700" alt="Architecture"></p>

## Roadmap

- [ ] Over-the-air updates (OTA)
- [ ] Auto power-on when the charger is plugged in
- [ ] More screens (stopwatch, timer, calendar)
- [ ] Heart-rate sensor (e.g. MAX30102)

## Credits

[TFT_eSPI](https://github.com/Bodmer/TFT_eSPI) · [NimBLE-Arduino](https://github.com/h2zero/NimBLE-Arduino) · [Adafruit NeoPixel](https://github.com/adafruit/Adafruit_NeoPixel) · [Gadgetbridge](https://gadgetbridge.org) · [Open-Meteo](https://open-meteo.com) · [OpenStreetMap Nominatim](https://nominatim.org) · [Inter](https://rsms.me/inter/) font (SIL OFL)

## License

Firmware: [MIT](LICENSE) · 3D models: [CC BY 4.0](hardware/LICENSE.md)

Made by **Felipe Pereira Furlaneto** — [github.com/FelipePF22](https://github.com/FelipePF22)

</details>
