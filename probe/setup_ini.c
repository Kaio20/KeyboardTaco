#include "setup_ini.h"

#include <ctype.h>
#include <string.h>

typedef struct {
    const char *begin;
    const char *end;
} Text;

static Text trim(Text text) {
    while (text.begin < text.end && isspace((unsigned char)*text.begin)) ++text.begin;
    while (text.begin < text.end && isspace((unsigned char)text.end[-1])) --text.end;
    return text;
}

static bool equal(Text text, const char *literal) {
    while (*literal && text.begin < text.end) {
        if (tolower((unsigned char)*text.begin++) != tolower((unsigned char)*literal++)) return false;
    }
    return !*literal && text.begin == text.end;
}

static Text section_name(Text line) {
    line = trim(line);
    if (line.end - line.begin < 3 || *line.begin != '[' || line.end[-1] != ']') return (Text){0};
    return trim((Text){line.begin + 1, line.end - 1});
}

static bool configure(Text section, const char *base, KtHekateProfile *profile) {
    unsigned packages = 0, forced = 0, kips = 0;
    size_t kip_at = 0;
    for (const char *line = section.begin; line < section.end;) {
        const char *nl = memchr(line, '\n', (size_t)(section.end - line));
        if (!nl) nl = section.end;
        const char *separator = memchr(line, '=', (size_t)(nl - line));
        if (separator) {
            const Text key = trim((Text){line, separator});
            const Text value = trim((Text){separator + 1, nl});
            if (equal(key, "stock") || equal(key, "fss0") || equal(key, "payload") ||
                equal(key, "emummc_force_disable")) return false;
            if (equal(key, "pkg3")) {
                if (!equal(value, "atmosphere/package3")) return false;
                ++packages;
                profile->crlf = nl > line && nl[-1] == '\r';
                profile->insert_at = (size_t)(nl - base) - profile->crlf;
            } else if (equal(key, "emummcforce")) {
                if (!equal(value, "1")) return false;
                ++forced;
            } else if (equal(key, "kip1")) {
                if (!equal(value, KT_HCI_KIP_SD_PATH)) return false;
                ++kips;
                kip_at = (size_t)(line - base);
            }
        }
        line = nl < section.end ? nl + 1 : nl;
    }
    if (packages != 1 || forced != 1 || kips > 1 || (kips && kip_at <= profile->insert_at)) return false;
    profile->has_kip = kips == 1;
    return true;
}

bool ktHekateProfile(const char *ini, size_t length, KtHekateProfile *profile) {
    const char *end = ini + length;
    Text current = {0};
    const char *body = NULL;
    unsigned choices = 0, preferred_count = 0;
    KtHekateProfile preferred = {0};
    for (const char *line = ini;;) {
        const char *nl = memchr(line, '\n', (size_t)(end - line));
        if (!nl) nl = end;
        const char *name_start = line;
        if (line == ini && nl - ini >= 3 && memcmp(ini, "\xef\xbb\xbf", 3) == 0) name_start += 3;
        const Text next = section_name((Text){name_start, nl});
        if (next.begin || line == end) {
            KtHekateProfile candidate = {0};
            if (current.begin && current.end - current.begin < (ptrdiff_t)sizeof(candidate.name) &&
                !equal(current, "config") && configure((Text){body, line}, ini, &candidate)) {
                memcpy(candidate.name, current.begin, (size_t)(current.end - current.begin));
                *profile = candidate;
                ++choices;
                if (equal(current, "Atmosphere emuMMC")) {
                    preferred = candidate;
                    ++preferred_count;
                }
            }
            if (line == end) break;
            current = next;
            body = nl < end ? nl + 1 : nl;
        }
        line = nl < end ? nl + 1 : nl;
    }
    if (preferred_count == 1) *profile = preferred;
    else if (choices != 1) return false;

    unsigned labels = 0;
    for (const char *line = ini; line < end;) {
        const char *nl = memchr(line, '\n', (size_t)(end - line));
        if (!nl) nl = end;
        const char *name_start = line;
        if (line == ini && nl - ini >= 3 && memcmp(ini, "\xef\xbb\xbf", 3) == 0) name_start += 3;
        const Text name = section_name((Text){name_start, nl});
        if (name.begin && equal(name, profile->name)) ++labels;
        line = nl < end ? nl + 1 : nl;
    }
    return labels == 1;
}
