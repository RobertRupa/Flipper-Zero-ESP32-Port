# SI4732 HAM Receiver

AM/shortwave receiver with LSB and USB modes for the LilyGo T-Embed SI4732.
Turn the encoder to tune in 1 kHz steps, click to cycle AM → LSB → USB, and
hold the button to exit. The first SSB selection uploads the included
8-byte-chunk SI4732 patch and may take a short time.

Build and stage it with:

```sh
FAP_EXTRA_CFLAGS=-DCONFIG_LIBC_NEWLIB=1 FAP_BOARD=lilygo_t_embed_si4732 \
  bash buildFap.sh applications_user/si4732_ham
mkdir -p sdcard/apps/Radio
cp build_t_embed_si4732_firmware/fap/si4732_ham.fap sdcard/apps/Radio/si4732_ham.fap
```