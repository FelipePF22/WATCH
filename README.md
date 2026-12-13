# WATCH

**W**earable · **A**utonomous · **T**imekeeper · **C**onnected · **H**ardware

Smartwatch open-source feito do zero com ESP32-S3 e tela redonda de 1,28".

![demo](docs/images/demo.gif)

> README em construção — o conteúdo completo será adicionado em breve.

## Estrutura do repositório

| Pasta | Conteúdo |
|---|---|
| `firmware/` | Firmware (PlatformIO, ESP-IDF 4.4 + Arduino) |
| `firmware/src/` | Código-fonte (`relogio.cpp`, `config.h`, fontes, fusos) |
| `firmware/tools/` | `make_vlw.py`: gera `fonts.h` a partir da fonte Inter |
| `hardware/3d/` | Case e aro em STL (impressão 3D, PLA) |
| `docs/` | Fotos, renders, telas e vídeo de demonstração |

## Licença

- Firmware: [MIT](LICENSE)
- Modelos 3D: [CC BY 4.0](hardware/LICENSE.md)
- Fonte Inter: SIL Open Font License
