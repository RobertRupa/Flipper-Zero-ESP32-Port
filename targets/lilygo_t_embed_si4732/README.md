# LilyGO T-Embed SI4732 hardware profile

This profile describes the original T-Embed with the SI4732 daughterboard and a separately wired CC1101. It builds the standard Flipper ESP32 firmware with the following pin assignments.

| Device | Signal assignments |
| --- | --- |
| ST7789, 170 × 320 | SCK GPIO12, MOSI GPIO11, CS GPIO10, DC GPIO13, RESET GPIO9, backlight GPIO15, no MISO |
| Rotary encoder | Quadrature GPIO1 and GPIO2, push switch GPIO0 |
| SI4732 | SDA GPIO18, SCL GPIO8, RESET GPIO16, audio mute GPIO17 |
| Audio | MAX98357A speaker: BCLK GPIO7, WS GPIO5, DOUT GPIO6; ES7210 capture: I2C 0x40 on GPIO18/8, I2S MCLK GPIO48, BCLK GPIO47, WS GPIO21, DIN GPIO14, mono 16 kHz |
| External CC1101 | SCK GPIO40, MOSI GPIO41, MISO GPIO38, CSn GPIO44, GDO0 GPIO43, GDO2 disconnected |
| microSD | SCK GPIO40, MOSI GPIO41, MISO GPIO38, CS GPIO39 |
| IR | No transmitter or receiver fitted |

The LCD uses SPI2; microSD and CC1101 share SPI3. GPIO43 is the CC1101 GDO0 input, so the profile uses USB Serial/JTAG rather than UART0. GPIO39 remains dedicated to the microSD chip select.
GPIO46 is asserted during early initialization to power the board peripherals. Microphone capture is exposed through `furi_hal_microphone_*`; LilyGO's example warns that an attached CC1101 shield can prevent the ES7210 microphone from working.

References:
- [LilyGO baseboard schematic](https://github.com/Xinyuan-LilyGO/T-Embed/blob/main/schematic/schematic.pdf)
- [LilyGO SI4732 daughterboard schematic](https://github.com/Xinyuan-LilyGO/T-Embed/blob/main/schematic/T-Embed-SI4732.pdf)
- [ATS Mini display setup](https://github.com/esp32-si4732/ats-mini/blob/main/ats-mini/tft_setup.h)

## Build

Run `bash build_t_embed_si4732.sh` from the repository root with ESP-IDF 5.4.1 installed. This build-only script selects `FLIPPER_BOARD=lilygo_t_embed_si4732`, uses an isolated `build_t_embed_si4732_firmware/sdkconfig`, and does not flash the device. To select a specific installation, set `ESP_IDF_EXPORT_SCRIPT` to its `export.sh`; the script verifies the SDK version before configuring the build.
