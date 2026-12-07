/*
 * host_test/main.c - 主机端（PC）单元测试 + 端到端仿真
 *
 * 被测模块全部来自 firmware/main/ 的纯 C 实现：
 *   wav.c / pcm_conv.c / pcm_ring.c
 *
 * 编译（Windows, zig cc）：
 *   zig cc -std=c11 -O2 -I../firmware/main main.c ../firmware/main/wav.c \
 *          ../firmware/main/pcm_conv.c ../firmware/main/pcm_ring.c -lm -o selftest.exe
 */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>
#endif

#include "fatdir.h"
#include "pcm_conv.h"
#include "pcm_ring.h"
#include "wav.h"
#include "wav_select.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

static int g_pass, g_fail;

#define CHECK(cond, fmt, ...)                                 \
    do {                                                      \
        if (cond) {                                           \
            g_pass++;                                         \
        } else {                                              \
            g_fail++;                                         \
            printf("  [FAIL] " fmt "\n", ##__VA_ARGS__);      \
        }                                                     \
    } while (0)

#define SECTION(name) printf("\n== %s ==\n", name)

/* ---------------- 工具：在内存里拼一个 WAV ---------------- */

static void wr16(uint8_t *p, uint16_t v) { p[0] = v & 0xFF; p[1] = (v >> 8) & 0xFF; }
static void wr32(uint8_t *p, uint32_t v)
{
    p[0] = v & 0xFF; p[1] = (v >> 8) & 0xFF; p[2] = (v >> 16) & 0xFF; p[3] = (v >> 24) & 0xFF;
}

static size_t build_wav(uint8_t *out, size_t cap, uint16_t fmt, uint16_t ch, uint32_t rate,
                        uint16_t bits, const void *pcm, uint32_t pcm_bytes)
{
    const uint16_t block = (uint16_t)(ch * ((bits + 7) / 8));
    uint32_t need = 44 + pcm_bytes;
    if (cap < need) {
        return 0;
    }
    memcpy(out, "RIFF", 4);
    wr32(out + 4, need - 8);
    memcpy(out + 8, "WAVE", 4);
    memcpy(out + 12, "fmt ", 4);
    wr32(out + 16, 16);
    wr16(out + 20, fmt);
    wr16(out + 22, ch);
    wr32(out + 24, rate);
    wr32(out + 28, rate * block);
    wr16(out + 32, block);
    wr16(out + 34, bits);
    memcpy(out + 36, "data", 4);
    wr32(out + 40, pcm_bytes);
    if (pcm_bytes) {
        memcpy(out + 44, pcm, pcm_bytes);
    }
    return need;
}

static int16_t mono_of(const uint8_t *pcm, size_t idx, uint16_t bits)
{
    if (bits == 16) {
        int16_t v;
        memcpy(&v, pcm + idx * 2, 2);
        return v;
    }
    return 0;
}

/* ---------------- WAV 解析 ---------------- */

static void test_wav(void)
{
    SECTION("WAV 解析");
    uint8_t buf[4096];
    uint8_t pcm[2048];
    for (int i = 0; i < (int)sizeof(pcm); i++) {
        pcm[i] = (uint8_t)i;
    }

    /* 44.1k / 16bit / 立体声 */
    size_t n = build_wav(buf, sizeof(buf), 1, 2, 44100, 16, pcm, 2000);
    wav_info_t info;
    CHECK(wav_parse(buf, n, n, &info) == WAV_OK, "44.1k 立体声解析失败");
    CHECK(info.sample_rate == 44100, "采样率 %u", info.sample_rate);
    CHECK(info.channels == 2, "声道 %u", info.channels);
    CHECK(info.bits_per_sample == 16, "位深 %u", info.bits_per_sample);
    CHECK(info.block_align == 4, "block_align %u", info.block_align);
    CHECK(info.data_offset == 44, "data_offset %u", info.data_offset);
    CHECK(info.data_size == 2000, "data_size %u", info.data_size);
    CHECK(wav_frame_bytes(&info) == 4, "frame_bytes %u", wav_frame_bytes(&info));
    CHECK(wav_duration_ms(&info) == 11, "时长 %u ms (期望 11)", wav_duration_ms(&info));

    /* 8k / 8bit / 单声道 */
    n = build_wav(buf, sizeof(buf), 1, 1, 8000, 8, pcm, 1000);
    CHECK(wav_parse(buf, n, n, &info) == WAV_OK, "8k 8bit 解析失败");
    CHECK(info.block_align == 1 && info.channels == 1 && info.bits_per_sample == 8, "8k 8bit 字段错");

    /* 48k / 24bit / 单声道 */
    n = build_wav(buf, sizeof(buf), 1, 1, 48000, 24, pcm, 999);
    CHECK(wav_parse(buf, n, n, &info) == WAV_OK, "48k 24bit 解析失败");
    CHECK(info.data_size == 999, "data_size 应为 999（整帧）: %u", info.data_size);

    /* 错误用例 */
    memcpy(buf, "RIFX", 4);
    CHECK(wav_parse(buf, 64, 64, &info) == WAV_ERR_NOT_WAV, "非 RIFF 应报 NOT_WAV");
    n = build_wav(buf, sizeof(buf), 1, 1, 44100, 16, pcm, 100);
    memcpy(buf + 36, "junk", 4);
    CHECK(wav_parse(buf, n, n, &info) == WAV_ERR_NO_DATA, "缺 data 应报 NO_DATA");
    n = build_wav(buf, sizeof(buf), 1, 1, 44100, 12, pcm, 100);
    CHECK(wav_parse(buf, n, n, &info) == WAV_ERR_UNSUPPORTED, "12bit 应报 UNSUPPORTED");
    n = build_wav(buf, sizeof(buf), 0x11, 1, 44100, 16, pcm, 100); /* IMA ADPCM */
    CHECK(wav_parse(buf, n, n, &info) == WAV_ERR_UNSUPPORTED, "ADPCM 应报 UNSUPPORTED");
    CHECK(wav_parse(buf, 8, 8, &info) == WAV_ERR_TRUNCATED, "过短应报 TRUNCATED");
}

/* ---------------- 重采样 / 声道 / 位深 ---------------- */

static void test_conv_passthrough(void)
{
    SECTION("48k/16bit/mono 直通");
    uint8_t pcm[480 * 2];
    int16_t src[480];
    for (int i = 0; i < 480; i++) {
        src[i] = (int16_t)(i * 40 - 9000);
        memcpy(pcm + i * 2, &src[i], 2);
    }
    uint8_t wav[1024];
    size_t n = build_wav(wav, sizeof(wav), 1, 1, 48000, 16, pcm, sizeof(pcm));
    wav_info_t info;
    CHECK(wav_parse(wav, n, n, &info) == WAV_OK, "解析失败");

    pcm_conv_t c;
    pcm_conv_init(&c, &info, 48000);
    int16_t out[1024];
    size_t got = pcm_conv_process(&c, pcm, sizeof(pcm), out, 1024);
    /* 首帧作为插值基准，故输出比输入少 1 帧 */
    CHECK(got == 479, "输出样本数 %u (期望 479)", (unsigned)got);
    int ok = 1;
    for (size_t i = 0; i < got; i++) {
        if (abs(out[i] - src[i]) > 1) {
            ok = 0;
            break;
        }
    }
    CHECK(ok, "直通样本值应与输入一致");
}

static void test_conv_rates(void)
{
    SECTION("采样率转换");
    struct { uint32_t in_rate; size_t frames; size_t expect; } cases[] = {
        {44100, 44100, 48000},
        {8000, 8000, 48000},
        {48000, 48000, 48000},
        {96000, 96000, 48000},
        {22050, 22050, 48000},
    };
    for (size_t k = 0; k < sizeof(cases) / sizeof(cases[0]); k++) {
        size_t frames = cases[k].frames;
        int16_t *src = calloc(frames, sizeof(int16_t));
        for (size_t i = 0; i < frames; i++) {
            src[i] = (int16_t)(12000 * sin(2 * M_PI * 440.0 * (double)i / cases[k].in_rate));
        }
        uint8_t *wav = malloc(frames * 2 + 64);
        size_t n = build_wav(wav, frames * 2 + 64, 1, 1, cases[k].in_rate, 16, src, (uint32_t)(frames * 2));
        wav_info_t info;
        CHECK(wav_parse(wav, n, n, &info) == WAV_OK, "%u Hz 解析失败", cases[k].in_rate);

        pcm_conv_t c;
        pcm_conv_init(&c, &info, 48000);
        int16_t *out = malloc((frames * 7 + 64) * sizeof(int16_t));
        size_t total = 0;
        size_t off = 0;
        /* 分块喂，验证跨块状态 */
        while (off < frames) {
            size_t chunk = 512;
            if (off + chunk > frames) {
                chunk = frames - off;
            }
            size_t got = pcm_conv_process(&c, (uint8_t *)(src + off), chunk * 2, out + total,
                                          (frames * 7 + 64) - total);
            total += got;
            off += chunk;
        }
        double expect = (double)frames * 48000.0 / cases[k].in_rate;
        double diff = fabs((double)total - expect);
        /* 首帧作基准，允许损失 ~1 个输入帧对应的输出样本 */
        double tol = 48000.0 / cases[k].in_rate * 1.5 + 1.0;
        CHECK(diff <= tol, "%u Hz -> 48k 输出 %u 样本，期望 %.0f (差 %.1f, 容差 %.1f)", cases[k].in_rate,
              (unsigned)total, expect, diff, tol);
        free(src);
        free(wav);
        free(out);
    }
}

static void test_conv_sine_freq(void)
{
    SECTION("44.1k 1kHz 正弦 -> 48k 频率校验");
    const size_t frames = 44100;
    int16_t *src = malloc(frames * 2);
    for (size_t i = 0; i < frames; i++) {
        src[i] = (int16_t)(20000 * sin(2 * M_PI * 1000.0 * (double)i / 44100.0));
    }
    uint8_t *wav = malloc(frames * 2 + 64);
    size_t n = build_wav(wav, frames * 2 + 64, 1, 1, 44100, 16, src, (uint32_t)(frames * 2));
    wav_info_t info;
    wav_parse(wav, n, n, &info);

    pcm_conv_t c;
    pcm_conv_init(&c, &info, 48000);
    int16_t *out = malloc((frames * 2 + 64) * sizeof(int16_t));
    size_t got = pcm_conv_process(&c, (uint8_t *)src, frames * 2, out, frames * 2 + 64);

    int crossings = 0;
    for (size_t i = 1; i < got; i++) {
        if ((out[i - 1] < 0 && out[i] >= 0) || (out[i - 1] >= 0 && out[i] < 0)) {
            crossings++;
        }
    }
    double secs = (double)got / 48000.0;
    double freq = crossings / 2.0 / secs;
    CHECK(fabs(freq - 1000.0) < 15.0, "重建频率 %.1f Hz (期望 1000)", freq);
    free(src);
    free(wav);
    free(out);
}

static void test_conv_downmix(void)
{
    SECTION("立体声下混 + 位深");
    /* 左 +10000 / 右 -10000 交替 -> 平均 0 */
    uint8_t pcm[480 * 4];
    for (int i = 0; i < 480; i++) {
        int16_t l = 10000, r = -10000;
        memcpy(pcm + i * 4, &l, 2);
        memcpy(pcm + i * 4 + 2, &r, 2);
    }
    uint8_t wav[4096];
    size_t n = build_wav(wav, sizeof(wav), 1, 2, 48000, 16, pcm, sizeof(pcm));
    wav_info_t info;
    wav_parse(wav, n, n, &info);
    pcm_conv_t c;
    pcm_conv_init(&c, &info, 48000);
    int16_t out[1024];
    size_t got = pcm_conv_process(&c, pcm, sizeof(pcm), out, 1024);
    int all_zero = 1;
    for (size_t i = 0; i < got; i++) {
        if (abs(out[i]) > 1) {
            all_zero = 0;
            break;
        }
    }
    CHECK(got > 0 && all_zero, "左右反相下混应为静音");

    /* 24bit -> 16bit：0x400000 (0.5) 应约等于 16383 */
    uint8_t p24[480 * 3];
    for (int i = 0; i < 480; i++) {
        p24[i * 3 + 0] = 0x00;
        p24[i * 3 + 1] = 0x00;
        p24[i * 3 + 2] = 0x40; /* 0x400000 = 0.5 */
    }
    n = build_wav(wav, sizeof(wav), 1, 1, 48000, 24, p24, sizeof(p24));
    wav_parse(wav, n, n, &info);
    pcm_conv_init(&c, &info, 48000);
    got = pcm_conv_process(&c, p24, sizeof(p24), out, 1024);
    CHECK(got > 10 && abs(out[5] - 16383) <= 2, "24bit 0.5 -> %d (期望 16383)", out[5]);

    /* 8bit 无符号：0x80 为 0，0xFF 约 +0.99 */
    uint8_t p8[480];
    for (int i = 0; i < 480; i++) {
        p8[i] = 0xFF;
    }
    n = build_wav(wav, sizeof(wav), 1, 1, 48000, 8, p8, sizeof(p8));
    wav_parse(wav, n, n, &info);
    pcm_conv_init(&c, &info, 48000);
    got = pcm_conv_process(&c, p8, sizeof(p8), out, 1024);
    CHECK(got > 10 && out[5] > 32000, "8bit 0xFF -> %d (期望 ~32512)", out[5]);
}

/* ---------------- 环形缓冲 ---------------- */

static void test_ring(void)
{
    SECTION("PCM 环形缓冲");
    static uint8_t mem[1024];
    pcm_ring_t r;
    pcm_ring_init(&r, mem, sizeof(mem));

    CHECK(pcm_ring_used(&r) == 0 && pcm_ring_free(&r) == 1024, "初始应为空/全空");

    uint8_t a[300], b[1024], out[1024];
    memset(a, 0xAA, sizeof(a));
    memset(b, 0xBB, sizeof(b));

    CHECK(pcm_ring_write(&r, a, sizeof(a)) == 300, "写入 300 字节");
    CHECK(pcm_ring_used(&r) == 300, "used=300");
    CHECK(pcm_ring_read(&r, out, 100) == 100 && out[0] == 0xAA && out[99] == 0xAA, "读 100 字节正确");
    CHECK(pcm_ring_used(&r) == 200, "used=200");

    /* 制造回绕：再写 900 -> 只能写 824（1024-200） */
    CHECK(pcm_ring_write(&r, b, 900) == 824, "写满时只写 824 字节");
    CHECK(pcm_ring_free(&r) == 0, "已满");

    /* 全读出，校验顺序 */
    size_t got = pcm_ring_read(&r, out, sizeof(out));
    CHECK(got == 1024, "读出 1024 字节 (%u)", (unsigned)got);
    int seq_ok = 1;
    for (size_t i = 0; i < 200; i++) {
        if (out[i] != 0xAA) { seq_ok = 0; break; }
    }
    for (size_t i = 200; i < 1024; i++) {
        if (out[i] != 0xBB) { seq_ok = 0; break; }
    }
    CHECK(seq_ok, "回绕后数据顺序正确");

    pcm_ring_reset(&r);
    pcm_ring_prefill_silence(&r, 500);
    CHECK(pcm_ring_used(&r) == 500, "预填充 500 字节");
    memset(out, 0xFF, 16);
    pcm_ring_read(&r, out, 16);
    int zeros = 1;
    for (int i = 0; i < 16; i++) {
        if (out[i] != 0) { zeros = 0; break; }
    }
    CHECK(zeros, "预填充内容为静音");
}

/* ---------------- WAV 选择（只播最新的那一个） ---------------- */

static void test_wav_select(void)
{
    SECTION("WAV 选择：只播时间戳最新的");
    /* 扩展名判定 */
    CHECK(wav_name_is_wav("a.wav"), "a.wav 应识别");
    CHECK(wav_name_is_wav("A.WAV"), "A.WAV 应识别（不区分大小写）");
    CHECK(wav_name_is_wav("x_y.WaV"), "x_y.WaV 应识别");
    CHECK(wav_name_is_wav("中文名字.wav"), "中文文件名应识别");
    CHECK(!wav_name_is_wav("a.wave"), "a.wave 不应识别");
    CHECK(!wav_name_is_wav("a.mp3"), "a.mp3 不应识别");
    CHECK(!wav_name_is_wav("wav"), "无扩展名不应识别");
    CHECK(!wav_name_is_wav(".wav"), "只有扩展名不应识别");
    CHECK(!wav_name_is_wav(NULL), "NULL 不应识别");

    /* 选择逻辑 */
    CHECK(wav_select_newest(NULL, 0) == -1, "空列表返回 -1");

    wav_candidate_t one[] = {{"only.wav", 100}};
    CHECK(wav_select_newest(one, 1) == 0, "只有一个时选它");

    wav_candidate_t three[] = {
        {"old.wav", 1000},
        {"new.wav", 3000},
        {"mid.wav", 2000},
    };
    CHECK(wav_select_newest(three, 3) == 1, "三个里选时间戳最大的（new.wav）");

    /* 时间戳相同（FAT 只有 2s 精度）：按名字升序，结果必须稳定 */
    wav_candidate_t tie[] = {
        {"b.wav", 5000},
        {"a.wav", 5000},
        {"c.wav", 5000},
    };
    CHECK(wav_select_newest(tie, 3) == 1, "时间戳并列时按名字取 a.wav");
    CHECK(wav_select_newest(tie, 3) == 1, "并列结果应可重复");

    /* 时间戳全为 0（fatfsgen 生成的镜像） */
    wav_candidate_t zero[] = {
        {"demo_02.wav", 0},
        {"demo_01.wav", 0},
    };
    CHECK(wav_select_newest(zero, 2) == 1, "时间戳都为 0 时取名字最小的 demo_01.wav");

    /* 后出现的更新 */
    wav_candidate_t grow[] = {
        {"a.wav", 10},
        {"b.wav", 20},
        {"c.wav", 30},
    };
    CHECK(wav_select_newest(grow, 3) == 2, "最新的在末尾也能选中");
}

/* ---------------- 目录区写透（根治 0 字节文件） ---------------- */

/*
 * 构造一个 512 字节的 FAT16 引导扇区。
 * 参数取自本项目真实分区：4.94 MB、4KB 簇、RsvdSecCnt=1、2 份 FAT、512 个根目录项。
 *   FATSz16 = 5 扇区  ->  FAT 区 = 扇区 1..10
 *   根目录区 = 32 扇区 ->  扇区 11..42  ->  字节 [5632, 22016)
 */
static void make_fat16_boot(uint8_t *b, uint16_t rsvd, uint8_t nfat, uint16_t rootent, uint16_t fatsz16)
{
    memset(b, 0, 512);
    memcpy(b, "\xEB\x3C\x90MSDOS5.0", 11);
    wr16(b + 0x0B, 512);        /* BytsPerSec */
    b[0x0D] = 8;                /* SecPerClus = 8 -> 4KB */
    wr16(b + 0x0E, rsvd);       /* RsvdSecCnt */
    b[0x10] = nfat;             /* NumFATs */
    wr16(b + 0x11, rootent);    /* RootEntCnt */
    wr16(b + 0x13, 10080);      /* TotSec16 */
    b[0x15] = 0xF8;             /* Media */
    wr16(b + 0x16, fatsz16);    /* FATSz16 */
    b[0x36] = 'F'; b[0x37] = 'A'; b[0x38] = 'T'; b[0x39] = '1'; b[0x3A] = '6';
    b[510] = 0x55;
    b[511] = 0xAA;
}

static void test_fatdir(void)
{
    SECTION("目录区写透（0 字节文件根治）");

    uint8_t boot[512];
    fatdir_map_t m;
    const uint32_t part_size = 0x4F0000;   /* 与本项目 partitions.csv 一致 */

    /* --- FAT16 正常卷 --- */
    make_fat16_boot(boot, 1, 2, 512, 5);
    CHECK(fatdir_parse(boot, part_size, &m), "FAT16 引导扇区应能解析");
    CHECK(m.valid, "解析后 map 应标记 valid");
    CHECK(!m.is_fat32, "RootEntCnt=512 应判为 FAT12/16");
    CHECK(m.root_entries == 512, "根目录项数应为 512（实际 %u）", (unsigned)m.root_entries);
    CHECK(m.count == 2, "应有 2 段写透区（保留区 + 根目录），实际 %d", m.count);

    /* 保留区 [0, 512)：引导扇区 */
    CHECK(m.range[0].begin == 0 && m.range[0].end == 512,
          "保留区应为 [0, 512)，实际 [%lu, %lu)",
          (unsigned long)m.range[0].begin, (unsigned long)m.range[0].end);

    /* 根目录区：扇区 1+2*5=11 开始，32 个扇区 -> [5632, 22016) */
    CHECK(m.range[1].begin == 5632, "根目录起点应为 5632，实际 %lu", (unsigned long)m.range[1].begin);
    CHECK(m.range[1].end == 22016, "根目录终点应为 22016，实际 %lu", (unsigned long)m.range[1].end);

    /* --- 命中判定：这才是"0 字节"能不能根治的关键 --- */
    CHECK(fatdir_hits(&m, 0, 512), "写引导扇区 -> 必须立即落盘");
    CHECK(fatdir_hits(&m, 5632, 6144), "写根目录项 -> 必须立即落盘（0 字节根治点）");
    CHECK(fatdir_hits(&m, 21504, 22016), "根目录最后一个 512B 扇区 -> 必须立即落盘");
    CHECK(!fatdir_hits(&m, 22016, 22528), "根目录之后的数据簇 -> 走缓存，不额外擦写");
    CHECK(!fatdir_hits(&m, 1024, 5632), "FAT 区 -> 走缓存（顺序由 cache_load 保证）");
    CHECK(!fatdir_hits(&m, 512, 1024), "FAT 第一扇区 -> 走缓存");
    CHECK(!fatdir_hits(&m, 250000, 250512), "盘中间的数据 -> 走缓存");

    /* 跨边界：从数据区一路写到根目录末尾，必须命中 */
    CHECK(fatdir_hits(&m, 21000, 22100), "跨根目录边界的写入 -> 应命中");

    /* --- 空/退化输入不应越界或崩溃 --- */
    CHECK(!fatdir_hits(&m, 100, 100), "空区间不算命中");
    CHECK(!fatdir_hits(&m, 200, 100), "反向区间不算命中");
    CHECK(!fatdir_hits(NULL, 0, 512), "空 map 不算命中");

    /* --- 未格式化：签名缺失 --- */
    memset(boot, 0, sizeof(boot));
    CHECK(!fatdir_parse(boot, part_size, &m), "无 0x55AA 签名应判为无效");
    CHECK(!m.valid, "无效卷 map 不应标记 valid");
    CHECK(!fatdir_hits(&m, 0, 512), "无效卷不命中任何区域");

    /* --- 参数异常：扇区不是 512（我们的 ERASE_SECTOR 对齐假设不成立） --- */
    make_fat16_boot(boot, 1, 2, 512, 5);
    wr16(boot + 0x0B, 4096);
    CHECK(!fatdir_parse(boot, part_size, &m), "BytsPerSec != 512 应拒绝");

    /* --- FATSz 为 0：BPB 损坏 --- */
    make_fat16_boot(boot, 1, 2, 512, 0);
    CHECK(!fatdir_parse(boot, part_size, &m), "FATSz=0 应拒绝");

    /* --- NumFATs 为 0 --- */
    make_fat16_boot(boot, 1, 0, 512, 5);
    CHECK(!fatdir_parse(boot, part_size, &m), "NumFATs=0 应拒绝");

    /* --- FAT32：根目录是普通簇，位置不固定 --- */
    make_fat16_boot(boot, 32, 2, 0, 0);
    wr32(boot + 0x24, 600);          /* FATSz32 */
    CHECK(fatdir_parse(boot, part_size, &m), "FAT32 引导扇区应能解析");
    CHECK(m.is_fat32, "RootEntCnt=0 应判为 FAT32");
    CHECK(m.count == 1, "FAT32 只应返回保留区一段，实际 %d", m.count);
    CHECK(fatdir_hits(&m, 0, 512), "FAT32 保留区仍写透");
    CHECK(!fatdir_hits(&m, 307200, 307712), "FAT32 根目录簇不写透（已知限制）");

    /* --- 容量截断：根目录区超出分区时不能给出越界区间 --- */
    make_fat16_boot(boot, 1, 2, 512, 5);
    CHECK(fatdir_parse(boot, 10000, &m), "小分区应仍能解析");
    CHECK(m.range[1].end <= 10000, "根目录终点应被截断到分区大小，实际 %lu",
          (unsigned long)m.range[1].end);

    /* --- 引导扇区覆盖判定（用于判断要不要重新解析） --- */
    make_fat16_boot(boot, 1, 2, 512, 5);
    fatdir_parse(boot, part_size, &m);
    CHECK(fatdir_covers_boot(&m), "写透范围应包含引导扇区");

    /* --- 真实 WAV 体积：确认拷 150 KB 只有目录项会触发额外擦写 --- */
    {
        const uint32_t data_begin = 22016 + 38 * 4096;   /* 第一个数据簇 */
        int hits = 0;
        for (uint32_t off = data_begin; off < data_begin + 154112; off += 512) {
            if (fatdir_hits(&m, off, off + 512)) {
                hits++;
            }
        }
        CHECK(hits == 0, "拷贝 150 KB 数据簇不应触发写透（实际命中 %d 次）", hits);
    }
}

/* ---------------- 端到端仿真 ---------------- */

/* 模拟真实链路：3 个不同格式的文件 -> 解析 -> 转换 -> 环形缓冲 -> 每 10ms 取走 960 字节 */
/* ---------------- 根目录项遍历 ---------------- */

/* 往一段目录区里写一个 8.3 短名条目 */
static void put_sfn(uint8_t *dir, size_t idx, const char *name8, const char *ext3,
                    uint8_t attr, uint16_t cluster, uint32_t size)
{
    uint8_t *e = dir + idx * 32;
    memset(e, ' ', 11);
    memcpy(e, name8, strlen(name8) > 8 ? 8 : strlen(name8));
    if (ext3 && *ext3) {
        memcpy(e + 8, ext3, strlen(ext3) > 3 ? 3 : strlen(ext3));
    }
    e[11] = attr;
    wr16(e + 26, cluster);
    wr32(e + 28, size);
}

/*
 * 写长文件名条目。FAT 的物理顺序是倒序：先放 seq 最高的（带 0x40），
 * 最后才是 seq=1，紧跟着 8.3 条目。
 * 返回占用的条目数。
 */
static int put_lfn(uint8_t *dir, size_t start_idx, const char *utf8_name, uint8_t checksum)
{
    /* 先把 UTF-8 转成 UTF-16（测试名只用 ASCII，够用） */
    uint16_t u16[64];
    int n = 0;
    for (const char *p = utf8_name; *p && n < 63; p++) {
        u16[n++] = (uint16_t)(unsigned char)*p;
    }
    u16[n++] = 0x0000;

    int entries = (n + 12) / 13;
    if (entries == 0) {
        entries = 1;
    }

    for (int k = 0; k < entries; k++) {
        int seq = entries - k;                  /* entries..1，倒序写 */
        uint8_t *e = dir + (start_idx + k) * 32;
        memset(e, 0xFF, 32);
        e[0] = (uint8_t)(seq | (seq == entries ? 0x40 : 0x00));
        e[11] = 0x0F;
        e[12] = 0;
        e[13] = checksum;
        e[26] = 0;
        e[27] = 0;

        /* 13 个字符分三段放：1..10 / 14..25 / 28..31 */
        int base = (seq - 1) * 13;
        for (int i = 0; i < 5; i++) {
            int idx = base + i;
            wr16(e + 1 + i * 2, idx < n ? u16[idx] : 0xFFFF);
        }
        for (int i = 0; i < 6; i++) {
            int idx = base + 5 + i;
            wr16(e + 14 + i * 2, idx < n ? u16[idx] : 0xFFFF);
        }
        for (int i = 0; i < 2; i++) {
            int idx = base + 11 + i;
            wr16(e + 28 + i * 2, idx < n ? u16[idx] : 0xFFFF);
        }
    }
    return entries;
}

/* 收集器：把遍历出来的条目存下来供断言 */
typedef struct {
    fatdir_entry_t e[16];
    int n;
} collect_t;

static bool collect_cb(const fatdir_entry_t *e, void *user)
{
    collect_t *c = (collect_t *)user;
    if (c->n < 16) {
        c->e[c->n++] = *e;
    }
    return true;
}

static void test_fatdir_walk(void)
{
    SECTION("根目录项遍历（U 盘校验用）");

    static uint8_t dir[32 * 40];

    /* --- 1) 纯 8.3 短名 --- */
    memset(dir, 0, sizeof(dir));
    put_sfn(dir, 0, "README", "TXT", 0x20, 2, 830);
    put_sfn(dir, 1, "DEMO1", "WAV", 0x20, 4, 154112);
    put_sfn(dir, 2, "SUB", "", 0x10, 100, 0);      /* 目录 */

    collect_t c;
    memset(&c, 0, sizeof(c));
    uint32_t n = fatdir_walk(dir, sizeof(dir), collect_cb, &c);
    CHECK(n == 3, "3 个 8.3 条目应全部遍历到，实际 %lu", (unsigned long)n);
    CHECK(strcmp(c.e[0].name, "README.TXT") == 0, "短名应为 README.TXT，实际 %s", c.e[0].name);
    CHECK(c.e[0].size == 830, "README 大小应为 830，实际 %lu", (unsigned long)c.e[0].size);
    CHECK(strcmp(c.e[1].name, "DEMO1.WAV") == 0, "短名应为 DEMO1.WAV，实际 %s", c.e[1].name);
    CHECK(c.e[1].first_cluster == 4, "首簇应为 4，实际 %u", (unsigned)c.e[1].first_cluster);
    CHECK(c.e[2].is_dir, "第 3 个应是目录");

    /* --- 2) 长文件名（本项目真实文件名长度） --- */
    memset(dir, 0, sizeof(dir));
    int used = put_lfn(dir, 0, "recovered_20240101_120000.wav", 0x5A);
    put_sfn(dir, used, "QWEN_2~1", "WAV", 0x20, 341, 154112);
    put_sfn(dir, used + 1, "A", "WAV", 0x20, 900, 153600);

    memset(&c, 0, sizeof(c));
    n = fatdir_walk(dir, sizeof(dir), collect_cb, &c);
    CHECK(n == 2, "1 个长名 + 1 个短名 = 2 个条目，实际 %lu", (unsigned long)n);
    CHECK(strcmp(c.e[0].name, "recovered_20240101_120000.wav") == 0,
          "长文件名应完整拼出，实际 %s", c.e[0].name);
    CHECK(c.e[0].size == 154112, "长名条目大小应为 154112，实际 %lu", (unsigned long)c.e[0].size);
    CHECK(strcmp(c.e[1].name, "A.WAV") == 0, "下一个应是 A.WAV，实际 %s", c.e[1].name);

    /* --- 3) 卷标条目应被跳过 --- */
    memset(dir, 0, sizeof(dir));
    put_sfn(dir, 0, "ESP32MIC", "", 0x08, 0, 0);   /* 卷标 */
    put_sfn(dir, 1, "X", "WAV", 0x20, 5, 1024);

    memset(&c, 0, sizeof(c));
    n = fatdir_walk(dir, sizeof(dir), collect_cb, &c);
    CHECK(n == 1, "卷标应被跳过，只留 1 个文件，实际 %lu", (unsigned long)n);
    CHECK(strcmp(c.e[0].name, "X.WAV") == 0, "留下的应是 X.WAV，实际 %s", c.e[0].name);

    /* --- 4) 删除标记 0xE5 --- */
    memset(dir, 0, sizeof(dir));
    put_sfn(dir, 0, "GONE", "WAV", 0x20, 6, 4096);
    dir[0] = 0xE5;
    put_sfn(dir, 1, "KEEP", "WAV", 0x20, 7, 8192);

    memset(&c, 0, sizeof(c));
    n = fatdir_walk(dir, sizeof(dir), collect_cb, &c);
    CHECK(n == 1, "已删除条目应跳过，实际 %lu", (unsigned long)n);
    CHECK(strcmp(c.e[0].name, "KEEP.WAV") == 0, "留下的应是 KEEP.WAV，实际 %s", c.e[0].name);

    /* --- 5) 0x00 终止：后面的内容不再读 --- */
    memset(dir, 0, sizeof(dir));
    put_sfn(dir, 0, "FIRST", "WAV", 0x20, 8, 2048);
    dir[32] = 0x00;                                 /* 第 2 项起全为空 */
    put_sfn(dir, 5, "HIDDEN", "WAV", 0x20, 9, 4096); /* 空槽之后的内容 */

    memset(&c, 0, sizeof(c));
    n = fatdir_walk(dir, sizeof(dir), collect_cb, &c);
    CHECK(n == 1, "遇到 0x00 应停止，实际遍历 %lu 个", (unsigned long)n);
    CHECK(strcmp(c.e[0].name, "FIRST.WAV") == 0, "只应有 FIRST.WAV，实际 %s", c.e[0].name);

    /* --- 6) 空目录 --- */
    memset(dir, 0, sizeof(dir));
    memset(&c, 0, sizeof(c));
    n = fatdir_walk(dir, sizeof(dir), collect_cb, &c);
    CHECK(n == 0, "空目录应返回 0，实际 %lu", (unsigned long)n);

    /* --- 7) 越界安全：长度不是 32 的整数倍 --- */
    memset(dir, 0, sizeof(dir));
    put_sfn(dir, 0, "ODD", "WAV", 0x20, 10, 1024);
    memset(&c, 0, sizeof(c));
    n = fatdir_walk(dir, 50, collect_cb, &c);      /* 只够 1 个完整条目 + 18 字节尾巴 */
    CHECK(n == 1, "不足一项的尾巴应被忽略，实际 %lu", (unsigned long)n);
    CHECK(fatdir_walk(NULL, 100, collect_cb, &c) == 0, "NULL 目录应返回 0");

    /* --- 8) cluster_bytes / data_start 计算 --- */
    uint8_t boot[512];
    fatdir_map_t m;
    make_fat16_boot(boot, 1, 2, 512, 5);
    fatdir_parse(boot, 0x4F0000, &m);
    CHECK(m.cluster_bytes == 512 * 8, "簇字节数应为 SecPerClus*512=4096，实际 %lu",
          (unsigned long)m.cluster_bytes);
    CHECK(m.data_start == 22016, "数据区起点应为 22016，实际 %lu", (unsigned long)m.data_start);
}

static void test_e2e(void)
{
    SECTION("端到端仿真（3 文件连播 + 恒定取流）");

    struct {
        uint32_t rate;
        uint16_t ch;
        uint16_t bits;
        double seconds;
    } files[] = {
        {44100, 2, 16, 0.5},
        {48000, 1, 16, 0.3},
        {8000, 1, 8, 0.4},
    };

    static uint8_t ring_mem[32 * 1024];
    pcm_ring_t ring;
    pcm_ring_init(&ring, ring_mem, sizeof(ring_mem));

    /* 生产侧：全部文件转换后写入环形缓冲 */
    static int16_t produced[200000];
    size_t produced_n = 0;

    for (size_t k = 0; k < sizeof(files) / sizeof(files[0]); k++) {
        size_t frames = (size_t)(files[k].seconds * files[k].rate);
        size_t frame_bytes = files[k].ch * (files[k].bits / 8);
        uint8_t *pcm = calloc(frames, frame_bytes);
        for (size_t i = 0; i < frames; i++) {
            for (int ch = 0; ch < files[k].ch; ch++) {
                double v = sin(2 * M_PI * 500.0 * (double)i / files[k].rate);
                if (files[k].bits == 16) {
                    int16_t s = (int16_t)(v * 20000);
                    memcpy(pcm + i * frame_bytes + ch * 2, &s, 2);
                } else {
                    pcm[i * frame_bytes + ch] = (uint8_t)(128 + v * 100);
                }
            }
        }
        uint8_t *wav = malloc(frames * frame_bytes + 64);
        size_t n = build_wav(wav, frames * frame_bytes + 64, 1, files[k].ch, files[k].rate,
                             files[k].bits, pcm, (uint32_t)(frames * frame_bytes));
        wav_info_t info;
        CHECK(wav_parse(wav, n, n, &info) == WAV_OK, "第 %u 个文件解析失败", (unsigned)k + 1);

        pcm_conv_t c;
        pcm_conv_init(&c, &info, 48000);
        int16_t out[4096];
        size_t off = 0;
        while (off < frames) {
            size_t chunk = 512;
            if (off + chunk > frames) {
                chunk = frames - off;
            }
            size_t got = pcm_conv_process(&c, pcm + off * frame_bytes, chunk * frame_bytes, out, 4096);
            for (size_t i = 0; i < got && produced_n < sizeof(produced) / sizeof(produced[0]); i++) {
                produced[produced_n++] = out[i];
            }
            off += chunk;
        }
        free(pcm);
        free(wav);
    }

    /* 消费侧：每 10ms 取 480 样本（960 字节），检查欠载 */
    size_t consumed = 0;
    int underruns = 0;
    const size_t per_tick = 480;
    while (consumed < produced_n) {
        size_t n = produced_n - consumed;
        if (n > per_tick) {
            n = per_tick;
        }
        size_t w = pcm_ring_write(&ring, produced + consumed, n * 2);
        if (w < n * 2) {
            underruns++;   /* 生产侧本应领先，不应发生 */
        }
        consumed += n;
        /* 消费 */
        int16_t tmp[480];
        size_t got = pcm_ring_read(&ring, tmp, per_tick * 2);
        if (got == 0) {
            underruns++;
        }
    }

    double expect_samples = 0;
    for (size_t k = 0; k < sizeof(files) / sizeof(files[0]); k++) {
        expect_samples += files[k].seconds * 48000.0;
    }
    double diff = fabs((double)produced_n - expect_samples);
    printf("  生产样本 %u，期望 %.0f，取流欠载 %d 次\n", (unsigned)produced_n, expect_samples, underruns);
    CHECK(diff <= 16.0, "总时长偏差 %.1f 样本（应 ≤ 16）", diff);
    CHECK(underruns == 0, "不应出现取流欠载");
}

/* ---------------- 可选：解析真实文件 ---------------- */

static void test_real_file(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) {
        printf("  [SKIP] 打不开 %s\n", path);
        return;
    }
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t hdr[1024];
    size_t n = fread(hdr, 1, sizeof(hdr), f);
    wav_info_t info;
    wav_result_t r = wav_parse(hdr, n, (uint64_t)sz, &info);
    if (r != WAV_OK) {
        printf("  [FAIL] %s: %s\n", path, wav_strerror(r));
        g_fail++;
        fclose(f);
        return;
    }
    printf("  [ OK ] %-40s %6lu Hz %2u bit %u ch %6lu ms\n", path, (unsigned long)info.sample_rate,
           info.bits_per_sample, info.channels, (unsigned long)wav_duration_ms(&info));
    g_pass++;
    fclose(f);
}

int main(int argc, char **argv)
{
#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8);
#endif
    printf("ESP32-S3 USB Mic - host selftest\n");

    test_wav();
    test_conv_passthrough();
    test_conv_rates();
    test_conv_sine_freq();
    test_conv_downmix();
    test_ring();
    test_wav_select();
    test_fatdir();
    test_fatdir_walk();
    test_e2e();

    if (argc > 1) {
        SECTION("真实文件解析");
        for (int i = 1; i < argc; i++) {
            test_real_file(argv[i]);
        }
    }

    printf("\n----------------------------------------\n");
    printf("PASS %d / FAIL %d\n", g_pass, g_fail);
    printf("----------------------------------------\n");
    return g_fail == 0 ? 0 : 1;
}
