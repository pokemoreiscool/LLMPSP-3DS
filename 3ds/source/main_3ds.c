#include "falcon_h1.h"
#include "platform.h"

#include <3ds.h>
#include <errno.h>
#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#define APP_DIR "sdmc:/3ds/llmpsp"
#define MODEL_PATH APP_DIR "/model.fhq4"
#define LOG_PATH APP_DIR "/llmpsp_log.txt"
#define OUTPUT_PATH APP_DIR "/llmpsp_output.txt"
#define TOKEN_CAPACITY 512
#define PROMPT_CAPACITY 256
#define SCREEN_REPLY_BYTES 1100
#define MEMORY_HEADROOM_MAX (2u * 1024u * 1024u)
#define MEMORY_HEADROOM_MIN (512u * 1024u)

typedef struct {
    const char *label;
    const char *text;
} PresetPrompt;

static const PresetPrompt prompts[] = {
    {"Say hello", "Hi!"},
    {"Explain AI", "What is artificial intelligence?"},
    {"Write a short poem", "Write a short poem about the moon."},
    {"Tell a story", "Tell me a very short story about a curious fox."},
    {"What is 2 + 2?", "What is 2 + 2?"}
};

static FILE *log_file;
static FILE *output_file;
static PrintConsole top_console;
static PrintConsole bottom_console;
static volatile int cancel_generation;
static volatile int exit_requested;
static char generation_reply[SCREEN_REPLY_BYTES + 1];
static size_t generation_reply_length;
static const char *generation_prompt;
static int generation_prompt_tokens;
static int generation_total_layers;
static int generation_reply_started;
static int generation_position, generation_layer, generation_percent;
static int generation_matrix_index, generation_matrix_count;
static u64 generation_started_ms;
static u64 generation_last_refresh_ms;
static u64 generation_last_log_ms;

static void app_log(const char *message) {
    if (!log_file) return;
    fprintf(log_file, "%s\n", message);
    fflush(log_file);
}

static void present(void) {
    gfxFlushBuffers();
    gfxSwapBuffers();
    gspWaitForVBlank();
}

static void select_top_screen(void) {
    consoleSelect(&top_console);
}

static void select_bottom_screen(void) {
    consoleSelect(&bottom_console);
}

static void fatal_screen(const char *title, const char *detail) {
    select_top_screen();
    consoleClear();
    printf("LLMPSP for 3DS\n\n%s\n\n%s\n\n", title, detail);
    printf("Press START to return to Homebrew Launcher.\n");
    present();
    while (aptMainLoop()) {
        hidScanInput();
        if (hidKeysDown() & KEY_START) break;
        gspWaitForVBlank();
    }
}

static int prompt_work_percent(const FalconRuntime *runtime) {
    uint64_t percent;
    if (!runtime->progress_work_total) return 0;
    percent = runtime->progress_work_done * 100u /
              runtime->progress_work_total;
    return percent > 100u ? 100 : (int)percent;
}

static void draw_generation_screen(int position, int layer,
                                  int total_layers, int matrix_percent) {
    u64 now = osGetTime();
    u64 elapsed = generation_started_ms ?
        (now - generation_started_ms) / 1000u : 0;
    consoleClear();
    printf("LLMPSP | START exit | B cancel\n");
    printf("Prompt: %.72s\n\n", generation_prompt ? generation_prompt : "");
    if (!generation_reply_started && position < generation_prompt_tokens)
        printf("Prompt Q4 work: %d%%  token %d/%d\n",
               generation_percent, position + 1, generation_prompt_tokens);
    else
        printf("Generating reply (context %d/%d)\n", position,
               FALCON_MAX_CONTEXT);
    printf("Layer %d/%d, matrix %d/%d group %d%%\n",
           layer < total_layers ? layer + 1 : total_layers,
           total_layers, generation_matrix_index,
           generation_matrix_count, matrix_percent);
    printf("Elapsed: %llu sec | B cancel | START exit\n\n",
           (unsigned long long)elapsed);
    printf("ARM11 inference may take a long time; keep waiting.\n");
    printf("Reply (latest text):\n");
    if (generation_reply_length)
        fwrite(generation_reply, 1, generation_reply_length, stdout);
    printf("\n");
    present();
    generation_last_refresh_ms = now;
}

static void inference_progress(int position, int layer,
                               int total_layers, void *user) {
    FalconRuntime *runtime = (FalconRuntime *)user;
    u64 now = osGetTime();
    generation_position = position;
    generation_layer = layer;
    generation_percent = prompt_work_percent(runtime);
    generation_matrix_index = runtime->progress_matrix_index;
    generation_matrix_count = runtime->progress_matrix_count;
    hidScanInput();
    {
        u32 down = hidKeysDown();
        if (down & KEY_START) {
            exit_requested = 1;
            cancel_generation = 1;
            runtime->cancel_requested = 1;
        } else if (down & KEY_B) {
            cancel_generation = 1;
            runtime->cancel_requested = 1;
        }
    }
    if (now - generation_last_refresh_ms >= 1000u ||
        generation_last_refresh_ms == 0)
        draw_generation_screen(position, layer, total_layers,
                               runtime->progress_matrix_percent);
    if (now - generation_last_log_ms >= 10000u ||
        generation_last_log_ms == 0) {
        char line[128];
        snprintf(line, sizeof(line),
                 "Progress: %llu sec, position %d, layer %d/%d, matrix %d/%d %d%%",
                 (unsigned long long)((now - generation_started_ms) / 1000u),
                 position + 1, layer + 1, total_layers,
                 runtime->progress_matrix_index,
                 runtime->progress_matrix_count,
                 runtime->progress_matrix_percent);
        app_log(line);
        generation_last_log_ms = now;
    }
}

static void append_generation_text(const uint8_t *piece, size_t piece_len) {
    if (!piece || !piece_len) return;
    if (piece_len >= sizeof(generation_reply)) {
        piece += piece_len - (sizeof(generation_reply) - 1);
        piece_len = sizeof(generation_reply) - 1;
        generation_reply_length = 0;
    }
    if (generation_reply_length + piece_len >= sizeof(generation_reply)) {
        size_t remove = generation_reply_length + piece_len -
                        (sizeof(generation_reply) - 1);
        memmove(generation_reply, generation_reply + remove,
                generation_reply_length - remove);
        generation_reply_length -= remove;
    }
    memcpy(generation_reply + generation_reply_length, piece, piece_len);
    generation_reply_length += piece_len;
    generation_reply[generation_reply_length] = '\0';
}

static int output_token(int token, const uint8_t *piece,
                        size_t piece_len, void *user) {
    u32 down;
    (void)token;
    (void)user;
    if (piece && piece_len) {
        append_generation_text(piece, piece_len);
        if (output_file) {
            fwrite(piece, 1, piece_len, output_file);
            fflush(output_file);
        }
    }
    generation_reply_started = 1;
    draw_generation_screen(generation_position, generation_layer,
                           generation_total_layers, generation_percent);
    hidScanInput();
    down = hidKeysDown();
    if (down & KEY_START) {
        exit_requested = 1;
        cancel_generation = 1;
    } else if (down & KEY_B) {
        cancel_generation = 1;
    }
    return !cancel_generation;
}

static int ensure_sd_directory(void) {
    if (mkdir("sdmc:/3ds", 0777) != 0 && errno != EEXIST) return 0;
    if (mkdir(APP_DIR, 0777) != 0 && errno != EEXIST) return 0;
    return 1;
}

static size_t available_heap_bytes(void) {
    struct mallinfo info = mallinfo();
    return info.fordblks;
}

static void *reserve_headroom(size_t *reserved_bytes) {
    size_t bytes = MEMORY_HEADROOM_MAX;
    void *reserve;
    while (bytes >= MEMORY_HEADROOM_MIN) {
        reserve = malloc(bytes);
        if (reserve) {
            *reserved_bytes = bytes;
            return reserve;
        }
        bytes /= 2;
    }
    *reserved_bytes = 0;
    return NULL;
}

static void show_prompt_menu(int selected) {
    size_t i;
    int preset_count = (int)(sizeof(prompts) / sizeof(prompts[0]));
    consoleClear();
    printf("LLMPSP - Falcon-H1 Tiny 90M\n");
    printf("Old 3DS / 2DS\n\n");
    printf("Choose a preset prompt:\n\n");
    for (i = 0; i < sizeof(prompts) / sizeof(prompts[0]); ++i)
        printf("%c %s\n", (int)i == selected ? '>' : ' ', prompts[i].label);
    printf("%c Write a custom prompt...\n",
           selected == preset_count ? '>' : ' ');
    printf("\nD-pad: select   A: generate   B: cancel reply\n");
    printf("START: exit to Homebrew Launcher\n");
    present();
}

static int choose_prompt_keyboard(void) {
    int selected = 0;
    while (aptMainLoop()) {
        u32 down;
        select_top_screen();
        consoleClear();
        printf("Choose a prompt keyboard\n\n");
        printf("%c Stock 3DS keyboard\n", selected == 0 ? '>' : ' ');
        printf("%c Custom on-screen keyboard\n", selected == 1 ? '>' : ' ');
        printf("\nD-pad: select   A: continue   B: cancel\n");
        printf("START: exit to Homebrew Launcher\n");
        present();

        hidScanInput();
        down = hidKeysDown();
        if (down & KEY_START) {
            exit_requested = 1;
            return -1;
        }
        if (down & KEY_B) return -1;
        if (down & (KEY_UP | KEY_DOWN)) selected = 1 - selected;
        if (down & KEY_A) return selected;
        gspWaitForVBlank();
    }
    return -1;
}

static int edit_stock_prompt(char *prompt, size_t capacity) {
    SwkbdState keyboard;
    SwkbdButton button;
    select_top_screen();
    consoleClear();
    printf("Enter your prompt with the stock 3DS keyboard.\n");
    printf("Press START to exit after closing the keyboard.\n");
    present();

    swkbdInit(&keyboard, SWKBD_TYPE_NORMAL, 2, (int)capacity - 1);
    swkbdSetHintText(&keyboard, "Enter a prompt for LLMPSP");
    swkbdSetButton(&keyboard, SWKBD_BUTTON_LEFT, "Cancel", false);
    swkbdSetButton(&keyboard, SWKBD_BUTTON_RIGHT, "Use prompt", true);
    button = swkbdInputText(&keyboard, prompt, capacity);
    return button == SWKBD_BUTTON_RIGHT && prompt[0] != '\0';
}

static const char keyboard_rows[4][11] = {
    "qwertyuiop", "asdfghjkl;", "zxcvbnm,./", "1234567890"
};
static const char keyboard_rows_upper[4][11] = {
    "QWERTYUIOP", "ASDFGHJKL:", "ZXCVBNM<>?", "!@#$%^&*()"
};
static const char *const keyboard_actions[] = {
    "SPACE", "DELETE", "SHIFT", "CLEAR", "SEND", "CANCEL"
};

static void show_keyboard(const char *prompt, size_t length,
                          int cursor, int upper) {
    int row, column;
    select_top_screen();
    consoleClear();
    printf("Custom prompt (%u/%u characters)\n",
           (unsigned)length, (unsigned)(PROMPT_CAPACITY - 1));
    printf("Keyboard is on the bottom screen.\n\nPrompt preview:\n");
    for (row = 0; row < 6; ++row) {
        size_t offset = (size_t)row * 40u;
        if (offset < length)
            printf("%.40s\n", prompt + offset);
        else
            printf("\n");
    }
    printf("\nD-pad moves; A chooses; B deletes; X shifts.\n");
    printf("START exits to Homebrew Launcher.\n");
    select_bottom_screen();
    consoleClear();
    printf("Prompt keyboard | %s\n", upper ? "SHIFT" : "lowercase");
    printf("D-pad: move   A: select\n");
    for (row = 0; row < 4; ++row) {
        const char *keys = upper ? keyboard_rows_upper[row] :
                                   keyboard_rows[row];
        for (column = 0; column < 10; ++column) {
            int index = row * 10 + column;
            if (index == cursor)
                printf("[%c]", keys[column]);
            else
                printf(" %c ", keys[column]);
        }
        printf("\n");
    }
    for (row = 0; row < 2; ++row) {
        for (column = 0; column < 3; ++column) {
            int action = row * 3 + column;
            printf("%c%-8s", cursor == 40 + action ? '>' : ' ',
                   keyboard_actions[action]);
        }
        printf("\n");
    }
    printf("B: delete last character   X: shift\n");
    printf("START: exit to Homebrew Launcher\n");
    present();
}

static int edit_custom_prompt(char *prompt, size_t capacity) {
    int cursor = 0, upper = 0;
    int result = 0;
    size_t length = strlen(prompt);
    while (aptMainLoop()) {
        u32 down;
        int row = cursor < 40 ? cursor / 10 :
                  4 + (cursor - 40) / 3;
        int column = cursor < 40 ? cursor % 10 :
                     (cursor - 40) % 3;
        show_keyboard(prompt, length, cursor, upper);
        hidScanInput();
        down = hidKeysDown();
        if (down & KEY_START) {
            exit_requested = 1;
            break;
        }
        if (down & KEY_B) {
            if (length) prompt[--length] = '\0';
            continue;
        }
        if (down & KEY_X) {
            upper = !upper;
            continue;
        }
        if (down & KEY_LEFT) {
            if (row >= 4)
                cursor = 40 + (row - 4) * 3 + (column + 2) % 3;
            else
                cursor = row * 10 + (column + 9) % 10;
        } else if (down & KEY_RIGHT) {
            if (row >= 4)
                cursor = 40 + (row - 4) * 3 + (column + 1) % 3;
            else
                cursor = row * 10 + (column + 1) % 10;
        } else if (down & KEY_UP) {
            if (row == 5) {
                cursor = 40 + column;
            } else if (row == 4) {
                cursor = 30 + column;
            } else if (row > 0) {
                --row;
                cursor = row * 10 + column;
            }
        } else if (down & KEY_DOWN) {
            if (row == 4) {
                cursor = 43 + column;
            } else if (row == 3) {
                if (column > 2) column = 2;
                cursor = 40 + column;
            } else if (row < 3) {
                ++row;
                cursor = row * 10 + column;
            }
        } else if (down & KEY_A) {
            if (cursor < 40) {
                const char *keys = upper ? keyboard_rows_upper[row] :
                                           keyboard_rows[row];
                if (length + 1 < capacity) {
                    prompt[length++] = keys[column];
                    prompt[length] = '\0';
                }
            } else {
                switch (cursor - 40) {
                    case 0:
                        if (length + 1 < capacity) {
                            prompt[length++] = ' ';
                            prompt[length] = '\0';
                        }
                        break;
                    case 1:
                        if (length) prompt[--length] = '\0';
                        break;
                    case 2:
                        upper = !upper;
                        break;
                    case 3:
                        length = 0;
                        prompt[0] = '\0';
                        break;
                    case 4:
                        result = length > 0;
                        goto finished;
                    case 5:
                        goto finished;
                }
            }
        }
    }
finished:
    select_bottom_screen();
    consoleClear();
    select_top_screen();
    present();
    return result;
}

static void run_prompt(FalconModel *model, FalconRuntime *runtime,
                       FalconSampler *sampler, const char *prompt) {
    int prompt_tokens[TOKEN_CAPACITY];
    int prompt_count, generated = 0, max_new_tokens;
    char log_line[PROMPT_CAPACITY + 32];
    prompt_count = falcon_build_chat_prompt(model, prompt, prompt_tokens,
                                            TOKEN_CAPACITY);
    if (prompt_count < 0) {
        printf("\nPrompt is too long for the tokenizer buffer.\n");
        present();
        return;
    }
    max_new_tokens = model->config.context - prompt_count;
    if (max_new_tokens <= 0) {
        consoleClear();
        printf("That prompt is too long for the %d-token context.\n",
               model->config.context);
        printf("Shorten it and try again.\n");
        present();
        return;
    }
    if (max_new_tokens > 96) max_new_tokens = 96;

    cancel_generation = 0;
    runtime->cancel_requested = 0;
    generation_prompt = prompt;
    generation_prompt_tokens = prompt_count;
    generation_total_layers = model->config.n_layers;
    generation_reply_started = 0;
    generation_position = 0;
    generation_layer = 0;
    generation_percent = 0;
    generation_matrix_index = 0;
    generation_matrix_count = 0;
    generation_reply_length = 0;
    generation_reply[0] = '\0';
    generation_started_ms = osGetTime();
    generation_last_refresh_ms = 0;
    generation_last_log_ms = 0;
    snprintf(log_line, sizeof(log_line), "Prompt: %s", prompt);
    app_log(log_line);
    if (output_file) {
        fprintf(output_file, "\n\nUser: %s\nAssistant: ", prompt);
        fflush(output_file);
    }
    draw_generation_screen(0, 0, model->config.n_layers, 0);
    if (!falcon_generate(model, runtime, sampler, prompt_tokens, prompt_count,
                         max_new_tokens, output_token, runtime, &generated)) {
        if (runtime->cancel_requested) {
            printf("\n[reply cancelled]\n");
            app_log("Reply cancelled by user");
        } else if (runtime->io_error) {
            printf("\nModel read failed; check the SD card and model file.\n");
        } else {
            printf("\nInference stopped because of a runtime error.\n");
        }
        snprintf(log_line, sizeof(log_line), "Inference error after %d tokens",
                 generated);
        app_log(log_line);
    } else if (cancel_generation) {
        printf("\n[reply cancelled]\n");
        app_log("Reply cancelled by user");
    } else {
        printf("\n");
        app_log("Reply complete");
    }
    if (output_file) {
        fputc('\n', output_file);
        fflush(output_file);
    }
    present();
}

int main(void) {
    FalconModel model;
    FalconRuntime runtime;
    FalconSampler sampler;
    char error[192];
    size_t heap_total, heap_free_before, heap_free_after_runtime;
    size_t weight_bytes, headroom_bytes = 0;
    void *headroom_reserve = NULL;
    int context = 128;
    int model_open = 0, runtime_open = 0;
    int selected = 0, rendered_selection = -1;
    const int menu_item_count =
        (int)(sizeof(prompts) / sizeof(prompts[0])) + 1;

    gfxInitDefault();
    consoleInit(GFX_TOP, &top_console);
    consoleInit(GFX_BOTTOM, &bottom_console);
    select_top_screen();
    hidInit();
    printf("LLMPSP for 3DS\nStarting...\n");
    present();

    if (!ensure_sd_directory()) {
        fatal_screen("SD card directory is unavailable.",
                     "Check the SD card and create sdmc:/3ds/llmpsp.");
        goto cleanup;
    }
    log_file = fopen(LOG_PATH, "a");
    output_file = fopen(OUTPUT_PATH, "a");
    if (!log_file || !output_file) {
        fatal_screen("Could not create logs on the SD card.",
                     "Check that sdmc:/3ds/llmpsp is writable.");
        goto cleanup;
    }

    heap_total = envGetHeapSize();
    heap_free_before = available_heap_bytes();
    printf("App heap: %lu MiB total, %lu KiB currently free\n",
           (unsigned long)(heap_total / (1024u * 1024u)),
           (unsigned long)(heap_free_before / 1024u));
    {
        char line[128];
        snprintf(line, sizeof(line), "App heap total %lu KiB; free before model %lu KiB",
                 (unsigned long)(heap_total / 1024u),
                 (unsigned long)(heap_free_before / 1024u));
        app_log(line);
    }

    {
        FILE *probe = fopen(MODEL_PATH, "rb");
        if (!probe) {
            app_log("Model not found on SD card");
            fatal_screen("Model file is missing.",
                         "Put model.fhq4 in sdmc:/3ds/llmpsp/.");
            goto cleanup;
        }
        fclose(probe);
    }

    if (!falcon_model_open(&model, MODEL_PATH, error, sizeof(error))) {
        app_log(error);
        fatal_screen("Could not load model.fhq4.", error);
        goto cleanup;
    }
    model_open = 1;
    model.config.context = context;
    model.state_mode = FALCON_STATE_F16;
    printf("Model tables: %.2f MiB\n",
           (double)falcon_model_resident_bytes(&model) / 1048576.0);
    printf("Allocating minimum %d-token context...\n", context);
    present();
    if (!falcon_runtime_init_fit(&runtime, &model, context, 16,
                                 error, sizeof(error))) {
        app_log(error);
        fatal_screen("The model runtime does not fit in memory.",
                     "Free more application memory or use a smaller model.");
        goto cleanup;
    }
    runtime_open = 1;
    falcon_runtime_set_progress(&runtime, inference_progress, &runtime);

    weight_bytes = model.file_size - model.weights_offset;
    heap_free_after_runtime = available_heap_bytes();
    headroom_reserve = reserve_headroom(&headroom_bytes);
    if (!headroom_reserve) {
        snprintf(error, sizeof(error),
                 "Runtime used memory; only %lu KiB heap remains. Need at least 512 KiB.",
                 (unsigned long)(heap_free_after_runtime / 1024u));
        app_log(error);
        fatal_screen("Not enough heap remains for weight streaming.", error);
        goto cleanup;
    }
    error[0] = '\0';
    (void)falcon_model_cache_weights(&model, weight_bytes, error, sizeof(error));
    if (error[0]) app_log(error);
    if (!falcon_model_stream_prepare(&model)) {
        app_log("Aligned SD read window unavailable; using stdio fallback");
    }
    free(headroom_reserve);
    headroom_reserve = NULL;
    heap_free_after_runtime = available_heap_bytes();
    printf("Context: %d tokens\n", model.config.context);
    printf("Weight cache: %.1f / %.1f MiB\n",
           (double)model.weight_cache_bytes / 1048576.0,
           (double)weight_bytes / 1048576.0);
    printf("Heap after startup: %lu KiB free; reserve was %lu KiB.\n",
           (unsigned long)(heap_free_after_runtime / 1024u),
           (unsigned long)(headroom_bytes / 1024u));
    if (model.weight_cache_bytes < weight_bytes) {
        printf("Remaining weights stream from SD; generation will be slower.\n");
        app_log("Partial weight cache; remaining weights will stream from SD");
    } else {
        app_log("All model weights cached in application RAM");
    }
    snprintf(error, sizeof(error),
             "App heap %lu KiB; free before model %lu KiB; free after startup %lu KiB; reserve %lu KiB",
             (unsigned long)(heap_total / 1024u),
             (unsigned long)(heap_free_before / 1024u),
             (unsigned long)(heap_free_after_runtime / 1024u),
             (unsigned long)(headroom_bytes / 1024u));
    app_log(error);
    falcon_sampler_init(&sampler, 0.3f, 0.9f, 32, 1.08f,
                        (uint64_t)osGetTime());

    while (aptMainLoop() && !exit_requested) {
        hidScanInput();
        u32 down = hidKeysDown();
        if (down & KEY_UP) {
            selected = (selected + menu_item_count - 1) % menu_item_count;
        }
        if (down & KEY_DOWN) {
            selected = (selected + 1) % menu_item_count;
        }
        if (down & KEY_START) break;
        if (selected != rendered_selection) {
            show_prompt_menu(selected);
            rendered_selection = selected;
        }
        if (down & KEY_A) {
            int preset_count = (int)(sizeof(prompts) / sizeof(prompts[0]));
            char custom_prompt[PROMPT_CAPACITY] = "";
            const char *prompt_text;
            if (selected == preset_count) {
                int keyboard_choice = choose_prompt_keyboard();
                if (keyboard_choice < 0) {
                    if (exit_requested) break;
                    rendered_selection = -1;
                    continue;
                }
                if (keyboard_choice == 0) {
                    if (!edit_stock_prompt(custom_prompt,
                                           sizeof(custom_prompt))) {
                        rendered_selection = -1;
                        continue;
                    }
                } else if (!edit_custom_prompt(custom_prompt,
                                               sizeof(custom_prompt))) {
                    if (exit_requested) break;
                    rendered_selection = -1;
                    continue;
                }
                prompt_text = custom_prompt;
            } else {
                prompt_text = prompts[selected].text;
            }
            run_prompt(&model, &runtime, &sampler, prompt_text);
            if (exit_requested) break;
            printf("\nPress A for another prompt, START to exit.\n");
            present();
            while (aptMainLoop()) {
                hidScanInput();
                down = hidKeysDown();
                if (down & KEY_START) {
                    exit_requested = 1;
                    break;
                }
                if (down & KEY_A) break;
                gspWaitForVBlank();
            }
            rendered_selection = -1;
        }
        gspWaitForVBlank();
    }

cleanup:
    free(headroom_reserve);
    if (runtime_open) falcon_runtime_free(&runtime);
    if (model_open) falcon_model_close(&model);
    if (output_file) fclose(output_file);
    if (log_file) fclose(log_file);
    hidExit();
    gfxExit();
    return 0;
}
