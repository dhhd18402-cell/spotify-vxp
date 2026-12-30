/* Offline demo catalogue. All titles and audio are original. */
#include <string.h>

#include "app.h"

static const Track demo_tracks[] = {
    { "demo01", "Neon Skyline",  "Aurora Circuit", 2, 0, 1, 0, 1, "" },
    { "demo02", "Midnight Drive","Aurora Circuit", 2, 0, 1, 1, 1, "" },
    { "demo03", "Paper Planes",  "Lo-Fi Labs",     6, 0, 1, 2, 1, "" },
    { "demo04", "Rainy Window",  "Lo-Fi Labs",     6, 0, 1, 3, 1, "" },
    { "demo05", "Pixel Heart",   "8-bit Brigade",  6, 0, 1, 0, 1, "" },
    { "demo06", "Static Bloom",  "8-bit Brigade",  6, 0, 1, 1, 1, "" },
    { "demo07", "Golden Hour",   "Sunset Relay",   6, 0, 1, 2, 1, "" },
    { "demo08", "Slow Motion",   "Sunset Relay",   6, 0, 1, 3, 1, "" }
};

#define DEMO_COUNT ((int)(sizeof(demo_tracks) / sizeof(demo_tracks[0])))

static char lower(char c)
{
    if (c >= 'A' && c <= 'Z')
        return (char)(c + 32);
    return c;
}

static int contains_ci(const char *hay, const char *needle)
{
    int i, j;

    if (!needle[0])
        return 1;
    for (i = 0; hay[i]; i++) {
        for (j = 0; needle[j]; j++) {
            if (!hay[i + j] || lower(hay[i + j]) != lower(needle[j]))
                break;
        }
        if (!needle[j])
            return 1;
    }
    return 0;
}

int demo_track_count(void)
{
    return DEMO_COUNT;
}

const Track *demo_track(int index)
{
    if (index < 0 || index >= DEMO_COUNT)
        return 0;
    return &demo_tracks[index];
}

int demo_search(const char *query, Track *out, int max)
{
    int i, n = 0;

    for (i = 0; i < DEMO_COUNT && n < max; i++) {
        if (!query[0] || contains_ci(demo_tracks[i].title, query) ||
            contains_ci(demo_tracks[i].artist, query)) {
            out[n++] = demo_tracks[i];
        }
    }
    return n;
}

int demo_playlist(const char *id, Track *out, int max)
{
    static const unsigned char edge[] = { 0, 1, 6, 7 };
    static const unsigned char night[] = { 2, 3, 4, 5 };
    static const unsigned char chip[] = { 4, 5, 0, 1 };
    const unsigned char *map = 0;
    int count = 0, i;

    if (!strcmp(id, "edge")) {
        map = edge;
        count = (int)sizeof(edge);
    } else if (!strcmp(id, "night")) {
        map = night;
        count = (int)sizeof(night);
    } else if (!strcmp(id, "chiptune")) {
        map = chip;
        count = (int)sizeof(chip);
    }
    if (!map)
        return 0;
    if (count > max)
        count = max;
    for (i = 0; i < count; i++)
        out[i] = demo_tracks[map[i]];
    return count;
}
