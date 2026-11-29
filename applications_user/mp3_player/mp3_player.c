#include <furi.h>
#include <furi_hal_speaker.h>
#include <gui/canvas.h>
#include <gui/gui.h>
#include <gui/view_port.h>
#include <input/input.h>
#include <storage/storage.h>

#include <string.h>

#define MINIMP3_IMPLEMENTATION
#define MINIMP3_ONLY_MP3
#define MINIMP3_NO_SIMD
#include "../fmtx/lib/minimp3/minimp3.h"

#define TAG "Mp3Player"

#define MP3_DIRECTORY             "/ext/apps_assets/fmtx"
#define MP3_PATH_SIZE             256
#define MP3_TRACKS_MAX            24
#define MP3_TRACK_NAME_SIZE       80
#define MP3_READ_BUFFER_SIZE      8192
#define MP3_OUTPUT_RATE           44100U
#define MP3_OUTPUT_BUFFER_SAMPLES 512
#define MP3_THREAD_STACK_SIZE     (48U * 1024U)

typedef enum {
    Mp3PlayerStatusStopped,
    Mp3PlayerStatusPlaying,
    Mp3PlayerStatusPaused,
    Mp3PlayerStatusFinished,
    Mp3PlayerStatusError,
} Mp3PlayerStatus;

typedef enum {
    Mp3PlayerMessageInput,
    Mp3PlayerMessagePlaybackFinished,
} Mp3PlayerMessageType;

typedef struct {
    Mp3PlayerMessageType type;
    uint32_t playback_generation;
    InputEvent input;
} Mp3PlayerMessage;

typedef struct {
    FuriMessageQueue* message_queue;
    Gui* gui;
    ViewPort* view_port;
    Storage* storage;
    FuriThread* playback_thread;
    char tracks[MP3_TRACKS_MAX][MP3_TRACK_NAME_SIZE];
    char playback_path[MP3_PATH_SIZE];
    size_t track_count;
    size_t selected_track;
    uint32_t playback_generation;
    volatile bool playback_active;
    volatile bool stop_requested;
    volatile bool paused;
    volatile uint8_t volume;
    volatile Mp3PlayerStatus playback_status;
} Mp3PlayerApp;

typedef struct {
    uint32_t source_rate;
    uint32_t filled;
    int64_t sum;
    int16_t output[MP3_OUTPUT_BUFFER_SAMPLES];
    size_t output_count;
} Mp3PlayerResampler;

static bool mp3_player_is_mp3(const char* name) {
    const size_t length = strlen(name);
    if(length < 4) return false;
    const char* extension = name + length - 4;
    return extension[0] == '.' &&
           (extension[1] == 'm' || extension[1] == 'M') &&
           (extension[2] == 'p' || extension[2] == 'P') &&
           (extension[3] == '3');
}

static void mp3_player_sort_tracks(Mp3PlayerApp* app) {
    for(size_t i = 1; i < app->track_count; ++i) {
        char name[MP3_TRACK_NAME_SIZE];
        memcpy(name, app->tracks[i], sizeof(name));
        size_t j = i;
        while(j > 0 && strcmp(app->tracks[j - 1], name) > 0) {
            memcpy(app->tracks[j], app->tracks[j - 1], sizeof(name));
            --j;
        }
        memcpy(app->tracks[j], name, sizeof(name));
    }
}

static void mp3_player_load_tracks(Mp3PlayerApp* app) {
    File* directory = storage_file_alloc(app->storage);
    if(!directory) return;

    if(storage_dir_open(directory, MP3_DIRECTORY)) {
        FileInfo info;
        char name[MP3_TRACK_NAME_SIZE];
        while(app->track_count < MP3_TRACKS_MAX &&
              storage_dir_read(directory, &info, name, sizeof(name))) {
            if((info.flags & FSF_DIRECTORY) || !mp3_player_is_mp3(name)) continue;
            strncpy(app->tracks[app->track_count], name, MP3_TRACK_NAME_SIZE - 1);
            app->tracks[app->track_count][MP3_TRACK_NAME_SIZE - 1] = '\0';
            ++app->track_count;
        }
    }
    storage_dir_close(directory);
    storage_file_free(directory);
    mp3_player_sort_tracks(app);
}

static void mp3_player_draw(Canvas* canvas, void* context) {
    const Mp3PlayerApp* app = context;
    char line[MP3_TRACK_NAME_SIZE + 12];

    canvas_clear(canvas);
    canvas_set_font(canvas, FontPrimary);
    canvas_draw_str(canvas, 0, 10, "MP3 Player");
    canvas_set_font(canvas, FontSecondary);

    if(app->track_count == 0) {
        canvas_draw_str(canvas, 0, 27, "No MP3 tracks found");
        canvas_draw_str(canvas, 0, 39, "in apps_assets/fmtx");
    } else {
        const char* status = "Stopped";
        switch(app->playback_status) {
        case Mp3PlayerStatusPlaying:
            status = "Playing";
            break;
        case Mp3PlayerStatusPaused:
            status = "Paused";
            break;
        case Mp3PlayerStatusFinished:
            status = "Finished";
            break;
        case Mp3PlayerStatusError:
            status = "Playback error";
            break;
        default:
            break;
        }

        snprintf(
            line,
            sizeof(line),
            "%u/%u %s",
            (unsigned)(app->selected_track + 1),
            (unsigned)app->track_count,
            app->tracks[app->selected_track]);
        canvas_draw_str(canvas, 0, 25, line);
        snprintf(line, sizeof(line), "%s  Vol:%u%%", status, (unsigned)app->volume);
        canvas_draw_str(canvas, 0, 39, line);
    }

    canvas_draw_str(canvas, 0, 53, "UP/DN track  OK play/pause");
    canvas_draw_str(canvas, 0, 63, "LEFT/RIGHT volume  BACK exit");
}

static void mp3_player_input(InputEvent* event, void* context) {
    Mp3PlayerMessage message = {
        .type = Mp3PlayerMessageInput,
        .input = *event,
    };
    furi_message_queue_put(context, &message, 0);
}

static bool mp3_player_skip_id3(File* file) {
    uint8_t header[10];
    const size_t read = storage_file_read(file, header, sizeof(header));
    if(read < sizeof(header)) {
        if(read >= 3 && memcmp(header, "ID3", 3) == 0) return false;
        return storage_file_seek(file, 0, true);
    }

    if(memcmp(header, "ID3", 3) != 0) return storage_file_seek(file, 0, true);
    for(size_t i = 6; i < sizeof(header); ++i) {
        if(header[i] & 0x80U) return false;
    }

    uint32_t size = ((uint32_t)header[6] << 21) | ((uint32_t)header[7] << 14) |
                    ((uint32_t)header[8] << 7) | header[9];
    if(size > UINT32_MAX - 10U) return false;
    size += 10U;
    if(header[5] & 0x10U) {
        if(size > UINT32_MAX - 10U) return false;
        size += 10U;
    }
    if(size > storage_file_size(file)) return false;
    return storage_file_seek(file, size, true);
}

static bool mp3_player_flush_output(Mp3PlayerApp* app, Mp3PlayerResampler* resampler) {
    if(resampler->output_count == 0) return true;
    if(app->stop_requested) {
        resampler->output_count = 0;
        return true;
    }

    const bool success = furi_hal_speaker_write_pcm(resampler->output, resampler->output_count);
    resampler->output_count = 0;
    return success;
}

static bool mp3_player_emit_sample(
    Mp3PlayerApp* app,
    Mp3PlayerResampler* resampler,
    int16_t sample) {
    if(app->stop_requested) return false;

    const int32_t scaled = ((int32_t)sample * app->volume) / 100;
    resampler->output[resampler->output_count++] = (int16_t)scaled;
    if(resampler->output_count == MP3_OUTPUT_BUFFER_SAMPLES) {
        return mp3_player_flush_output(app, resampler);
    }
    return true;
}

static bool mp3_player_resample(
    Mp3PlayerApp* app,
    Mp3PlayerResampler* resampler,
    int16_t sample,
    uint32_t source_rate) {
    if(source_rate == 0 || source_rate > 48000U) return false;

    if(resampler->source_rate != source_rate) {
        if(resampler->filled != 0) {
            if(!mp3_player_emit_sample(
                   app, resampler, (int16_t)(resampler->sum / resampler->filled)))
                return false;
        }
        resampler->source_rate = source_rate;
        resampler->filled = 0;
        resampler->sum = 0;
    }

    uint32_t remaining = MP3_OUTPUT_RATE;
    while(remaining != 0) {
        const uint32_t room = source_rate - resampler->filled;
        const uint32_t weight = remaining < room ? remaining : room;
        resampler->sum += (int64_t)sample * weight;
        resampler->filled += weight;
        remaining -= weight;

        if(resampler->filled == source_rate) {
            if(!mp3_player_emit_sample(
                   app, resampler, (int16_t)(resampler->sum / (int32_t)source_rate)))
                return false;
            resampler->filled = 0;
            resampler->sum = 0;
        }
    }
    return true;
}

static void mp3_player_send_finished(Mp3PlayerApp* app, uint32_t generation) {
    Mp3PlayerMessage message = {
        .type = Mp3PlayerMessagePlaybackFinished,
        .playback_generation = generation,
    };
    furi_message_queue_put(app->message_queue, &message, 0);
}

static int32_t mp3_player_playback_thread(void* context) {
    Mp3PlayerApp* app = context;
    const uint32_t generation = app->playback_generation;
    File* file = storage_file_alloc(app->storage);
    uint8_t* input = malloc(MP3_READ_BUFFER_SIZE);
    mp3d_sample_t* pcm = malloc(MINIMP3_MAX_SAMPLES_PER_FRAME * sizeof(mp3d_sample_t));
    mp3dec_t* decoder = malloc(sizeof(*decoder));
    Mp3PlayerResampler* resampler = calloc(1, sizeof(*resampler));
    size_t offset = 0;
    size_t buffered = 0;
    size_t skipped = 0;
    uint32_t decoded_frames = 0;
    bool eof = false;
    bool speaker_owned = false;
    bool success = false;

    if(!file || !input || !pcm || !decoder || !resampler) {
        FURI_LOG_E(TAG, "Could not allocate playback buffers");
        goto done;
    }
    if(!furi_hal_speaker_acquire(1000)) {
        FURI_LOG_E(TAG, "Speaker is busy");
        goto done;
    }
    speaker_owned = true;

    if(!storage_file_open(file, app->playback_path, FSAM_READ, FSOM_OPEN_EXISTING)) {
        FURI_LOG_E(TAG, "Could not open %s", app->playback_path);
        goto done;
    }
    if(!mp3_player_skip_id3(file)) {
        FURI_LOG_E(TAG, "Invalid ID3 tag in %s", app->playback_path);
        goto done;
    }

    mp3dec_init(decoder);
    while(!app->stop_requested) {
        while(app->paused && !app->stop_requested) furi_delay_ms(10);
        if(app->stop_requested) break;

        if(!eof && buffered <= MP3_READ_BUFFER_SIZE / 2) {
            if(offset != 0 && buffered != 0) memmove(input, input + offset, buffered);
            offset = 0;
            const size_t read = storage_file_read(
                file, input + buffered, MP3_READ_BUFFER_SIZE - buffered);
            buffered += read;
            if(read == 0) {
                if(!storage_file_eof(file) && storage_file_get_error(file) != FSE_OK) {
                    FURI_LOG_E(TAG, "Error reading %s", app->playback_path);
                    goto done;
                }
                eof = true;
            }
        }
        if(buffered == 0) break;

        mp3dec_frame_info_t info = {0};
        const int samples = mp3dec_decode_frame(decoder, input + offset, buffered, pcm, &info);
        if(samples > 0) {
            if(info.frame_bytes <= 0 || (size_t)info.frame_bytes > buffered ||
               info.frame_offset < 0 || info.frame_offset > info.frame_bytes || info.hz <= 0 ||
               (info.channels != 1 && info.channels != 2)) {
                FURI_LOG_E(TAG, "Invalid MP3 frame in %s", app->playback_path);
                goto done;
            }

            for(int i = 0; i < samples && !app->stop_requested; ++i) {
                int32_t mono = pcm[i * info.channels];
                if(info.channels == 2) {
                    mono = ((int32_t)pcm[i * 2] + (int32_t)pcm[i * 2 + 1]) / 2;
                }
                if(!mp3_player_resample(app, resampler, (int16_t)mono, (uint32_t)info.hz)) {
                    if(!app->stop_requested) FURI_LOG_E(TAG, "PCM output failed");
                    goto done;
                }
            }

            offset += (size_t)info.frame_bytes;
            buffered -= (size_t)info.frame_bytes;
            ++decoded_frames;
            skipped = 0;
        } else {
            const size_t skip = info.frame_bytes > 0 ? (size_t)info.frame_bytes : 1U;
            if(skip > buffered) goto done;
            skipped += skip;
            if(skipped > (decoded_frames == 0 ? 65536U : 8192U)) {
                FURI_LOG_E(TAG, "No MP3 frame found in %s", app->playback_path);
                goto done;
            }
            offset += skip;
            buffered -= skip;
        }
        if(buffered == 0) offset = 0;
    }

    if(!app->stop_requested && decoded_frames != 0) {
        if(resampler->filled != 0) {
            if(!mp3_player_emit_sample(
                   app,
                   resampler,
                   (int16_t)(resampler->sum / (int32_t)resampler->filled)))
                goto done;
        }
        if(!mp3_player_flush_output(app, resampler)) {
            FURI_LOG_E(TAG, "PCM output failed at end of track");
            goto done;
        }
        success = true;
    }

done:
    if(file) {
        storage_file_close(file);
        storage_file_free(file);
    }
    free(pcm);
    free(decoder);
    free(resampler);
    free(input);
    if(speaker_owned) {
        furi_hal_speaker_stop();
        furi_hal_speaker_release();
    }

    if(app->stop_requested) {
        app->playback_status = Mp3PlayerStatusStopped;
    } else if(success) {
        app->playback_status = Mp3PlayerStatusFinished;
    } else {
        app->playback_status = Mp3PlayerStatusError;
    }
    app->playback_active = false;
    mp3_player_send_finished(app, generation);
    return 0;
}

static void mp3_player_join_thread(Mp3PlayerApp* app) {
    if(!app->playback_thread) return;
    furi_thread_join(app->playback_thread);
    furi_thread_free(app->playback_thread);
    app->playback_thread = NULL;
    app->playback_active = false;
}

static void mp3_player_stop(Mp3PlayerApp* app) {
    if(app->playback_thread) {
        app->stop_requested = true;
        app->paused = false;
        mp3_player_join_thread(app);
    }
    app->playback_status = Mp3PlayerStatusStopped;
}

static void mp3_player_start(Mp3PlayerApp* app) {
    if(app->track_count == 0) return;
    mp3_player_join_thread(app);

    const int length = snprintf(
        app->playback_path,
        sizeof(app->playback_path),
        "%s/%s",
        MP3_DIRECTORY,
        app->tracks[app->selected_track]);
    if(length < 0 || (size_t)length >= sizeof(app->playback_path)) {
        app->playback_status = Mp3PlayerStatusError;
        return;
    }

    app->stop_requested = false;
    app->paused = false;
    app->playback_active = true;
    app->playback_status = Mp3PlayerStatusPlaying;
    ++app->playback_generation;
    app->playback_thread = furi_thread_alloc_ex(
        "Mp3Playback", MP3_THREAD_STACK_SIZE, mp3_player_playback_thread, app);
    furi_thread_start(app->playback_thread);
}

static void mp3_player_select_track(Mp3PlayerApp* app, int direction) {
    if(app->track_count == 0) return;
    mp3_player_stop(app);
    if(direction > 0) {
        app->selected_track = (app->selected_track + 1) % app->track_count;
    } else {
        app->selected_track = (app->selected_track + app->track_count - 1) % app->track_count;
    }
}

static void mp3_player_handle_input(Mp3PlayerApp* app, const InputEvent* event, bool* running) {
    if(event->key == InputKeyBack &&
       (event->type == InputTypeShort || event->type == InputTypeLong)) {
        *running = false;
        return;
    }
    if(event->type != InputTypeShort) return;

    switch(event->key) {
    case InputKeyUp:
        mp3_player_select_track(app, 1);
        break;
    case InputKeyDown:
        mp3_player_select_track(app, -1);
        break;
    case InputKeyLeft:
        if(app->volume >= 10) app->volume -= 10;
        else app->volume = 0;
        break;
    case InputKeyRight:
        if(app->volume <= 90) app->volume += 10;
        else app->volume = 100;
        break;
    case InputKeyOk:
        if(app->playback_active) {
            app->paused = !app->paused;
            app->playback_status = app->paused ? Mp3PlayerStatusPaused : Mp3PlayerStatusPlaying;
        } else {
            mp3_player_start(app);
        }
        break;
    default:
        break;
    }
}

int32_t mp3_player_app(void* context) {
    UNUSED(context);
    Mp3PlayerApp app = {0};
    app.volume = 80;
    app.playback_status = Mp3PlayerStatusStopped;
    app.message_queue = furi_message_queue_alloc(16, sizeof(Mp3PlayerMessage));
    app.storage = furi_record_open(RECORD_STORAGE);
    app.gui = furi_record_open(RECORD_GUI);

    mp3_player_load_tracks(&app);
    app.view_port = view_port_alloc();
    view_port_draw_callback_set(app.view_port, mp3_player_draw, &app);
    view_port_input_callback_set(app.view_port, mp3_player_input, app.message_queue);
    gui_add_view_port(app.gui, app.view_port, GuiLayerFullscreen);
    view_port_update(app.view_port);

    bool running = true;
    Mp3PlayerMessage message;
    while(running &&
          furi_message_queue_get(app.message_queue, &message, FuriWaitForever) == FuriStatusOk) {
        if(message.type == Mp3PlayerMessageInput) {
            mp3_player_handle_input(&app, &message.input, &running);
        } else if(message.type == Mp3PlayerMessagePlaybackFinished &&
                  message.playback_generation == app.playback_generation) {
            mp3_player_join_thread(&app);
        }
        view_port_update(app.view_port);
    }

    mp3_player_stop(&app);
    gui_remove_view_port(app.gui, app.view_port);
    view_port_free(app.view_port);
    furi_record_close(RECORD_GUI);
    furi_record_close(RECORD_STORAGE);
    furi_message_queue_free(app.message_queue);
    return 0;
}