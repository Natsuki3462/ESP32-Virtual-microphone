/*
 * wav_select.h - 从目录里挑出"要播的那一个" WAV（纯 C，可 PC 单测）
 *
 * 规则：只看 .wav（不区分大小写），存在多个时取修改时间最新的那个；
 *      时间戳相同则按文件名升序取第一个，保证结果确定。
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    const char *name;   /* 仅文件名（不含路径），用于打日志和并列时的兜底排序 */
    uint64_t mtime;     /* 修改时间（秒）；0 表示未知 */
} wav_candidate_t;

/* 文件名是否以 .wav 结尾（不区分大小写，至少要有 1 个字符的主干） */
bool wav_name_is_wav(const char *name);

/* 返回应播放的下标；count <= 0 返回 -1 */
int wav_select_newest(const wav_candidate_t *list, int count);

#ifdef __cplusplus
}
#endif
