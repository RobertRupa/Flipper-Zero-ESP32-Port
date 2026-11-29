# MP3 Player

This FAP plays the MP3 tracks stored in `/ext/apps_assets/fmtx/` through the
T-Embed speaker. It uses the minimp3 decoder already vendored by the FMTX app
and the firmware PCM speaker API.

- Up/Down: select a track
- OK: play or pause
- Left/Right: lower or raise volume
- Back: stop playback and exit

Build it with `bash buildFap.sh applications_user/mp3_player`, then copy
`build_t_embed/fap/mp3_player.fap` to `sdcard/apps/Media/mp3_player.fap`.