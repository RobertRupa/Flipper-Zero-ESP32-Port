# SI4732 FM Radio

FM receiver FAP for the LilyGo T-Embed SI4732. Turn the encoder to tune in
100 kHz steps, click to mute, and hold the button to exit.

Build and stage it with:

```sh
FAP_EXTRA_CFLAGS=-DCONFIG_LIBC_NEWLIB=1 FAP_BOARD=lilygo_t_embed_si4732 \
  bash buildFap.sh applications_user/si4732_fm
mkdir -p sdcard/apps/Radio
cp build_t_embed_si4732_firmware/fap/si4732_fm.fap sdcard/apps/Radio/si4732_fm.fap
```