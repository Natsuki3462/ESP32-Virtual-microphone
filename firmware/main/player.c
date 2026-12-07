#include "player.h"

#include <dirent.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#include "board.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "mic_stream.h"
#include "mode_mgr.h"
#include "pcm_conv.h"
#include "status_led.h"
#include "storage.h"
#include "wav.h"
#include "wav_select.h"

static const char *TAG = "player";

#define MAX_CANDIDATES  16
#define NAME_LEN        256
#define PATH_LEN        300
#define CHUNK_FRAMES    512
#define MAX_FRAME_BYTES (8 * 4)                    /* 8 声道 32bit */
#define MAX_OUT_SAMPLES 4096                       /* 8k -> 48k 最坏 512*6 = 3072 */
#define TAIL_DRAIN_MS   400                        /* 播完后等缓冲排空，再变回绿灯 */
#define PLAY_STALL_MS   2500                       /* 缓冲满且主机一直不取流，超过这么久就放弃 */

typedef struct {
    char name[NAME_LEN];
    uint64_t mtime;
} candidate_t;

typedef enum {
    PLAY_DONE = 0,      /* 正常播完 */
    PLAY_RESTART,       /* 播放中被再次短按，重头再播 */
    PLAY_ABORTED,       /* 主机不取流，缓冲一直满，放弃本次播放 */
    PLAY_SKIPPED,       /* 文件不可用（打不开/太小/头非法），去试下一个 */
} play_result_t;

static char s_current[PATH_LEN];
static volatile bool s_playing;

static candidate_t s_candidates[MAX_CANDIDATES];
static wav_candidate_t s_view[MAX_CANDIDATES];

static uint8_t s_in_buf[CHUNK_FRAMES * MAX_FRAME_BYTES];
static int16_t s_out_buf[MAX_OUT_SAMPLES];

const char *player_current_track(void)
{
    return s_current;
}

bool player_is_playing(void)
{
    return s_playing;
}

/*
 * 扫描 storage 根目录，把可用的 WAV 收集到 s_candidates，并按"修改时间新的在前"排序。
 *
 * 返回值是候选个数。排序后 player_task 可以从 0 开始依次试：第一个坏了就退到
 * 第二个，不会因为一个坏文件让整个功能哑掉。
 *
 * 扫描阶段就用 stat 拿到大小，<= 44 字节（连 WAV 头都放不下）的直接排除。
 * 这是最常见的一种损坏形态：手机写文件时目录项已落盘但 size 字段没更新，
 * 盘上就留下一个 0 字节、时间戳却是最新的"文件"。
 */
static int scan_wavs(void)
{
    DIR *d = opendir(STORAGE_MOUNT_POINT);
    if (d == NULL) {
        return 0;
    }

    int n = 0;
    int total = 0;
    int too_small = 0;
    struct dirent *e;

    while ((e = readdir(d)) != NULL) {
        if (e->d_name[0] == '.' || e->d_type == DT_DIR) {
            continue;
        }
        if (!wav_name_is_wav(e->d_name)) {
            continue;
        }
        total++;
        if (n >= MAX_CANDIDATES) {
            continue;
        }

        char full[PATH_LEN];
        snprintf(full, sizeof(full), "%s/%s", STORAGE_MOUNT_POINT, e->d_name);

        struct stat st;
        if (stat(full, &st) != 0) {
            too_small++;
            continue;
        }
        if (st.st_size <= 44) {
            ESP_LOGW(TAG, "跳过 %s: 只有 %ld 字节（目录项在、内容不在，可能要重新拷一次）",
                     e->d_name, (long)st.st_size);
            too_small++;
            continue;
        }

        snprintf(s_candidates[n].name, NAME_LEN, "%.*s", NAME_LEN - 1, e->d_name);
        s_candidates[n].mtime = (uint64_t)st.st_mtime;
        n++;
    }
    closedir(d);

    if (total > MAX_CANDIDATES) {
        ESP_LOGW(TAG, "目录里有 %d 个 WAV，只看前 %d 个", total, MAX_CANDIDATES);
    }

    /* 按时间戳从新到旧排序。复用 wav_select_newest（有单测覆盖）逐轮挑最大，
     * 保证排序规则和"选最新"完全一致：mtime 大的优先，相同则名字小的优先。 */
    for (int i = 0; i < n; i++) {
        for (int j = 0; j < n - i; j++) {
            s_view[j].name = s_candidates[i + j].name;
            s_view[j].mtime = s_candidates[i + j].mtime;
        }
        int k = wav_select_newest(s_view, n - i);
        if (k > 0) {
            candidate_t tmp = s_candidates[i];
            s_candidates[i] = s_candidates[i + k];
            s_candidates[i + k] = tmp;
        }
    }

    if (n > 0 && (total > 1 || too_small > 0)) {
        ESP_LOGI(TAG, "可用 WAV %d 个（共 %d 个，跳过 %d 个），优先播放: %s",
                 n, total, too_small, s_candidates[0].name);
    }
    return n;
}

/*
 * 把 PCM 推入环形缓冲。
 *
 * 返回 PLAY_RESTART 表示播放中被要求重播；返回 PLAY_ABORTED 表示缓冲一直满
 * 而且主机始终不取走 —— 这种情况在"设备枚举了但没有任何 App 打开麦克风"时
 * 必然发生（Windows 不发 IN 令牌，UAC 的 input 回调根本不会被调用）。
 * 没有这个超时，播放线程会永久阻塞在那里，蓝灯也就永远不变回绿色。
 */
static play_result_t push_pcm(const int16_t *samples, size_t count)
{
    const uint8_t *p = (const uint8_t *)samples;
    size_t left = count * sizeof(int16_t);
    int stalled_ms = 0;

    while (left > 0) {
        if (mode_mgr_take_play_request()) {
            return PLAY_RESTART;
        }
        size_t w = mic_stream_push(p, left);
        if (w > 0) {
            p += w;
            left -= w;
            stalled_ms = 0;              /* 有人在取流，重新计时 */
        } else {
            vTaskDelay(pdMS_TO_TICKS(5));   /* 缓冲满，等主机取走 */
            stalled_ms += 5;
            if (stalled_ms >= PLAY_STALL_MS) {
                return PLAY_ABORTED;
            }
        }
    }
    return PLAY_DONE;
}

/* 播完后等缓冲排空（最多 TAIL_DRAIN_MS），让"蓝灯"覆盖到真正最后一个样本 */
static void wait_tail_drained(void)
{
    for (int waited = 0; waited < TAIL_DRAIN_MS; waited += 20) {
        if (mic_stream_used() == 0) {
            return;
        }
        vTaskDelay(pdMS_TO_TICKS(20));
    }
}

static play_result_t play_file(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (f == NULL) {
        ESP_LOGE(TAG, "打开失败: %s", path);
        return PLAY_SKIPPED;
    }

    if (fseek(f, 0, SEEK_END) != 0) {
        ESP_LOGW(TAG, "无法定位文件末尾，跳过: %s", path);
        fclose(f);
        return PLAY_SKIPPED;
    }
    long file_size = ftell(f);
    if (file_size <= 44) {
        ESP_LOGW(TAG, "文件太小，跳过: %s", path);
        fclose(f);
        return PLAY_SKIPPED;
    }
    fseek(f, 0, SEEK_SET);

    uint8_t header[1024];
    size_t n = fread(header, 1, sizeof(header), f);
    wav_info_t info;
    wav_result_t wr = wav_parse(header, n, (uint64_t)file_size, &info);
    if (wr != WAV_OK) {
        ESP_LOGW(TAG, "跳过 %s: %s", path, wav_strerror(wr));
        fclose(f);
        return PLAY_SKIPPED;
    }

    /* 走到这里才说明文件确实可播 —— 蓝灯只在这一刻点亮。
     * 之前是在 player_task 里"准备播放"时就点亮，结果坏文件也会闪一下蓝，
     * 反而让"闪蓝=选中且解析成功"这个诊断信号失效。 */
    status_led_set(STATUS_BLUE);

    ESP_LOGI(TAG, "播放 %s | %lu Hz / %u bit / %u ch / %lu ms", path, (unsigned long)info.sample_rate,
             (unsigned)info.bits_per_sample, (unsigned)info.channels, (unsigned long)wav_duration_ms(&info));
    snprintf(s_current, sizeof(s_current), "%s", path);

    pcm_conv_t conv;
    pcm_conv_init(&conv, &info, AUDIO_OUT_RATE);

    const size_t frame_bytes = wav_frame_bytes(&info);
    const size_t chunk_bytes = CHUNK_FRAMES * frame_bytes;

    if (fseek(f, (long)info.data_offset, SEEK_SET) != 0) {
        fclose(f);
        return PLAY_DONE;
    }

    uint32_t remaining = info.data_size;
    play_result_t result = PLAY_DONE;

    while (remaining >= frame_bytes) {
        size_t want = chunk_bytes;
        if (want > remaining) {
            want = remaining - (remaining % frame_bytes);
        }
        size_t got = fread(s_in_buf, 1, want, f);
        if (got < frame_bytes) {
            ESP_LOGW(TAG, "文件提前结束: %s", path);
            break;
        }
        got -= got % frame_bytes;
        remaining -= (uint32_t)got;

        size_t out_n = pcm_conv_process(&conv, s_in_buf, got, s_out_buf, MAX_OUT_SAMPLES);
        if (out_n > 0) {
            play_result_t pr = push_pcm(s_out_buf, out_n);
            if (pr != PLAY_DONE) {
                result = pr;
                break;
            }
        }
    }

    fclose(f);
    s_current[0] = '\0';
    return result;
}

static void player_task(void *arg)
{
    (void)arg;
    bool pending = false;
    bool warned_empty = false;

    while (1) {
        if (!storage_is_mounted()) {
            vTaskDelay(pdMS_TO_TICKS(500));
            continue;
        }

        if (!pending) {
            if (!mode_mgr_take_play_request()) {
                vTaskDelay(pdMS_TO_TICKS(30));
                continue;
            }
        }
        pending = false;

        int n = scan_wavs();
        if (n == 0) {
            if (!warned_empty) {
                ESP_LOGW(TAG, "storage 里没有可用的 .wav 文件（长按 BOOT 切到 U 盘模式拷贝）");
                warned_empty = true;
            }
            status_led_set(STATUS_GREEN);
            continue;
        }
        warned_empty = false;

        /*
         * 按"时间戳从新到旧"依次试。坏文件（0 字节、头非法、打不开）返回
         * PLAY_SKIPPED，直接退到下一个候选 —— 不再让一个坏文件把播放功能整体哑掉。
         */
        char path[PATH_LEN];
        play_result_t r = PLAY_SKIPPED;
        for (int i = 0; i < n; i++) {
            snprintf(path, sizeof(path), "%s/%s", STORAGE_MOUNT_POINT, s_candidates[i].name);
            /* 从头播：清掉上一轮残留的缓冲 */
            mic_stream_flush();
            s_playing = true;
            r = play_file(path);
            if (r != PLAY_SKIPPED) {
                break;
            }
            s_playing = false;
            ESP_LOGW(TAG, "%s 不可用，试下一个", s_candidates[i].name);
        }

        if (r == PLAY_SKIPPED) {
            /* 所有候选都播不了：明确告警，并用红灯快闪两下 —— 不接串口也能看出
             * 是"文件有问题"，而不是"板子坏了"。 */
            ESP_LOGE(TAG, "所有 WAV 都无法播放，请检查文件是否完整（可在 U 盘模式下重新拷入）");
            for (int k = 0; k < 2; k++) {
                status_led_set(STATUS_RED);
                vTaskDelay(pdMS_TO_TICKS(120));
                status_led_set(STATUS_GREEN);
                vTaskDelay(pdMS_TO_TICKS(120));
            }
            s_playing = false;
            status_led_set(STATUS_GREEN);
            continue;
        }

        if (r == PLAY_DONE) {
            wait_tail_drained();
        } else if (r == PLAY_ABORTED) {
            /* 设备枚举了但没有 App 打开麦克风，主机不会来取流。
             * 提示一下并清空缓冲，灯回到绿色待机，不要一直挂蓝。 */
            ESP_LOGW(TAG, "主机未取流（录音 App 没打开？），本次播放放弃");
            mic_stream_flush();
        }
        s_playing = false;
        status_led_set(STATUS_GREEN);

        if (r == PLAY_RESTART) {
            ESP_LOGI(TAG, "重新播放");
            pending = true;
        }
    }
}

esp_err_t player_start(void)
{
    /* 预填充一段静音，避免主机开始取流时立即欠载 */
    static const int16_t zeros[480] = {0};
    for (size_t filled = 0; filled < PLAYER_PREFILL_BYTES; filled += sizeof(zeros)) {
        mic_stream_push(zeros, sizeof(zeros));
    }

    BaseType_t ok = xTaskCreatePinnedToCore(player_task, "player", 6144, NULL, 4, NULL, 0);
    return ok == pdPASS ? ESP_OK : ESP_ERR_NO_MEM;
}
