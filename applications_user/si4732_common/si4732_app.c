#include "si4732_radio.h"

#include <furi.h>
#include <furi_hal_board_info.h>
#include <gui/canvas.h>
#include <gui/gui.h>
#include <gui/view_port.h>
#include <input/input.h>

#include <stdio.h>
#include <string.h>

#ifndef SI4732_START_FM
#define SI4732_START_FM 0
#endif

typedef struct {
    FuriMessageQueue* input_queue;
    Gui* gui;
    ViewPort* view_port;
    Si4732Radio radio;
    const char* status;
    bool running;
} Si4732App;

static void si4732_draw(Canvas* canvas, void* context) {
    const Si4732App* app = context;
    char line[40];

    canvas_clear(canvas);
    canvas_set_font(canvas, FontPrimary);
    canvas_draw_str(canvas, 0, 10, SI4732_START_FM ? "SI4732 FM Radio" : "SI4732 HAM RX");
    canvas_set_font(canvas, FontSecondary);

    if(!app->radio.active) {
        canvas_draw_str(canvas, 0, 26, app->status ? app->status : "Starting SI4732...");
        canvas_draw_str(canvas, 0, 42, "T-Embed SI4732 only");
        canvas_draw_str(canvas, 0, 60, "BACK exit");
        return;
    }

    if(app->radio.mode == Si4732ModeFm) {
        snprintf(
            line,
            sizeof(line),
            "FM  %u.%02u MHz",
            (unsigned)(app->radio.frequency / 100U),
            (unsigned)(app->radio.frequency % 100U));
    } else {
        const char* mode = app->radio.mode == Si4732ModeLsb ? "LSB" :
                           app->radio.mode == Si4732ModeUsb ? "USB" : "AM";
        snprintf(
            line,
            sizeof(line),
            "%s  %u.%03u MHz",
            mode,
            (unsigned)(app->radio.frequency / 1000U),
            (unsigned)(app->radio.frequency % 1000U));
    }
    canvas_draw_str(canvas, 0, 27, line);

    if(app->radio.mode == Si4732ModeFm) {
        snprintf(line, sizeof(line), "Step %u kHz  %s", si4732_radio_get_step(&app->radio) * 10U,
                 app->radio.muted ? "Muted" : "Audio on");
    } else {
        snprintf(line, sizeof(line), "Step %u kHz", si4732_radio_get_step(&app->radio));
    }
    canvas_draw_str(canvas, 0, 41, line);
    canvas_draw_str(canvas, 0, 53, SI4732_START_FM ? "Turn=Tune  OK=Mute" : "Turn=Tune  OK=Mode");
    if(app->status) {
        canvas_draw_str(canvas, 0, 63, app->status);
    } else {
        canvas_draw_str(canvas, 0, 63, "Hold button to exit");
    }
}

static void si4732_input(InputEvent* event, void* context) {
    (void)furi_message_queue_put(context, event, 0);
}

static void si4732_handle_input(Si4732App* app, const InputEvent* event) {
    if(event->key == InputKeyBack &&
       (event->type == InputTypeShort || event->type == InputTypeLong)) {
        app->running = false;
        return;
    }
    if(event->type != InputTypeShort || !app->radio.active) return;

    bool success = true;
    switch(event->key) {
    case InputKeyUp:
        success = si4732_radio_tune_relative(&app->radio, 1);
        break;
    case InputKeyDown:
        success = si4732_radio_tune_relative(&app->radio, -1);
        break;
    case InputKeyOk:
#if SI4732_START_FM
        success = si4732_radio_toggle_mute(&app->radio);
#else
        if(app->radio.mode == Si4732ModeAm) {
            success = si4732_radio_set_mode(&app->radio, Si4732ModeLsb);
        } else if(app->radio.mode == Si4732ModeLsb) {
            success = si4732_radio_set_mode(&app->radio, Si4732ModeUsb);
        } else {
            success = si4732_radio_set_mode(&app->radio, Si4732ModeAm);
        }
#endif
        break;
    default:
        break;
    }
    app->status = success ? NULL : "Radio command failed";
}

int32_t si4732_radio_app(void* context) {
    UNUSED(context);
    Si4732App app = {0};
    app.running = true;
    app.input_queue = furi_message_queue_alloc(8, sizeof(InputEvent));
    app.gui = furi_record_open(RECORD_GUI);
    app.view_port = view_port_alloc();
    view_port_draw_callback_set(app.view_port, si4732_draw, &app);
    view_port_input_callback_set(app.view_port, si4732_input, app.input_queue);
    gui_add_view_port(app.gui, app.view_port, GuiLayerFullscreen);

    const char* board_name = furi_hal_board_get_name();
    if(board_name && strcmp(board_name, "LilyGo T-Embed SI4732") == 0) {
        app.status = "Searching SI4732...";
        view_port_update(app.view_port);
        app.radio.active = si4732_radio_start(
            &app.radio,
            SI4732_START_FM ? Si4732ModeFm : Si4732ModeAm);
        app.status = app.radio.active ? NULL : "SI4732 not detected";
    } else {
        app.status = "Unsupported board";
    }

    InputEvent event;
    while(app.running) {
        if(furi_message_queue_get(app.input_queue, &event, 50) == FuriStatusOk) {
            si4732_handle_input(&app, &event);
        }
        view_port_update(app.view_port);
    }

    si4732_radio_stop(&app.radio);
    gui_remove_view_port(app.gui, app.view_port);
    view_port_free(app.view_port);
    furi_record_close(RECORD_GUI);
    furi_message_queue_free(app.input_queue);
    return 0;
}