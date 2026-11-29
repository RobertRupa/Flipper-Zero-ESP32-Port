# LilyGO T-Embed SI4732 hardware profile

This profile describes the original T-Embed with the SI4732 daughterboard and a separately wired CC1101. The native ESP-IDF target boots diagnostics and uses the following pin assignments.

| Device | Signal assignments |
| --- | --- |
| ST7789, 170 × 320 | SCK GPIO12, MOSI GPIO11, CS GPIO10, DC GPIO13, RESET GPIO9, backlight GPIO15, no MISO |
| Rotary encoder | Quadrature GPIO1 and GPIO2, push switch GPIO0 |
| SI4732 | SDA GPIO18, SCL GPIO8, RESET GPIO16, audio mute GPIO17 |
| External CC1101 | SCK GPIO40, MOSI GPIO41, MISO GPIO38, CSn GPIO44, GDO0 GPIO43, GDO2 disconnected |
| microSD | SCK GPIO40, MOSI GPIO41, MISO GPIO38, CS GPIO39 |
| IR | No transmitter or receiver fitted |

Use separate SPI hosts for the LCD and the shared microSD/CC1101 bus. Keep both chip-select lines inactive when initializing the shared bus. Configure GPIO43 as an input for GDO0 and avoid UART0 console output on it. Check the role of UART0 at boot before connecting GDO0. Preserve GPIO39 for microSD.

References:
- [LilyGO baseboard schematic](https://github.com/Xinyuan-LilyGO/T-Embed/blob/main/schematic/schematic.pdf)
- [LilyGO SI4732 daughterboard schematic](https://github.com/Xinyuan-LilyGO/T-Embed/blob/main/schematic/T-Embed-SI4732.pdf)
- [ATS Mini display setup](https://github.com/esp32-si4732/ats-mini/blob/main/ats-mini/tft_setup.h)

## Build

Run `bash build_t_embed_si4732.sh` from the repository root with ESP-IDF installed. The script selects `FLIPPER_BOARD=lilygo_t_embed_si4732` and writes `build_t_embed_si4732/t_embed_si4732_diagnostics.bin` for M5Launcher.

The LCD displays color bars. USB Serial/JTAG logs show encoder states, SI4732 I²C acknowledgement, the CC1101 VERSION register, and microSD mount status. The standalone PlatformIO project remains available for comparison.
