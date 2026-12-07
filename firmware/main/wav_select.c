#include "wav_select.h"

#include <ctype.h>
#include <string.h>
#include <strings.h>

bool wav_name_is_wav(const char *name)
{
    if (name == NULL) {
        return false;
    }
    size_t n = strlen(name);
    if (n < 5) {                    /* "a.wav" 最短 */
        return false;
    }
    const char *p = name + n - 4;
    return p[0] == '.' && tolower((unsigned char)p[1]) == 'w' && tolower((unsigned char)p[2]) == 'a' &&
           tolower((unsigned char)p[3]) == 'v';
}

int wav_select_newest(const wav_candidate_t *list, int count)
{
    if (list == NULL || count <= 0) {
        return -1;
    }

    int best = 0;
    for (int i = 1; i < count; i++) {
        if (list[i].mtime > list[best].mtime) {
            best = i;
        } else if (list[i].mtime == list[best].mtime) {
            /* 时间戳相同（FAT 只有 2s 精度）时按名字定序，保证每次选同一个 */
            const char *a = list[i].name ? list[i].name : "";
            const char *b = list[best].name ? list[best].name : "";
            if (strcasecmp(a, b) < 0) {
                best = i;
            }
        }
    }
    return best;
}
