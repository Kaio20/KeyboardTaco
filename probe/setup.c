#include <switch.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "keyboard_taco/k380_address.h"
#include "setup.h"

#define SD "sdmc:/"
#define SETUP_DIR SD "switch/KeyboardTaco/"
#define STAGED_MC SETUP_DIR "missioncontrol/"
#define BOOT_INI SD "bootloader/hekate_ipl.ini"
#define KIP_PATH SD KT_HCI_KIP_SD_PATH
#define BACKUP_DIR SD "KeyboardTaco-backups/"
#define ADDRESS_PATH "sdmc:" K380_ADDRESS_FILE

enum { PathCapacity = 256, IniLimit = 65536 };
typedef struct {
    const char *path;
    const char *sha256;
} Asset;

static const Asset missioncontrol[] = {
#include "missioncontrol-0.16.2.inc"
};
enum { MissionControlCount = sizeof(missioncontrol) / sizeof(*missioncontrol) };

typedef struct {
    char *ini;
    size_t ini_size;
    const unsigned char *kip;
    size_t kip_size;
    bool update_kip;
    bool add_missioncontrol[MissionControlCount];
} SetupFiles;

static bool ensure_parent(const char *path) {
    char directory[PathCapacity];
    if (strlen(path) >= sizeof(directory)) return false;
    strcpy(directory, path);
    for (char *p = directory + sizeof(SD) - 1; (p = strchr(p, '/')); ++p) {
        *p = 0;
        if (mkdir(directory, 0777) != 0 && errno != EEXIST) return false;
        *p = '/';
    }
    return true;
}

static bool is_absent(const char *path) {
    struct stat info;
    return stat(path, &info) != 0 && errno == ENOENT;
}

static bool file_hash(const char *path, unsigned char digest[32]) {
    FILE *file = fopen(path, "rb");
    if (!file) return false;
    Sha256Context sha;
    sha256ContextCreate(&sha);
    unsigned char buffer[4096];
    size_t size;
    while ((size = fread(buffer, 1, sizeof(buffer), file)) != 0)
        sha256ContextUpdate(&sha, buffer, size);
    const bool success = !ferror(file);
    fclose(file);
    if (success) sha256ContextGetHash(&sha, digest);
    return success;
}

static bool asset_matches(const char *path, const Asset *asset) {
    unsigned char digest[32];
    if (!file_hash(path, digest)) return false;
    for (size_t i = 0; i < sizeof(digest); ++i) {
        const int hi = k380_address_hex(asset->sha256[2 * i]);
        const int lo = k380_address_hex(asset->sha256[2 * i + 1]);
        if (digest[i] != (unsigned char)((hi << 4) | lo)) return false;
    }
    return true;
}

static bool prepare_missioncontrol(SetupFiles *files, bool *needed) {
    for (size_t i = 0; i < MissionControlCount; ++i) {
        const Asset *asset = &missioncontrol[i];
        char path[PathCapacity];
        snprintf(path, sizeof(path), SD "%s", asset->path);
        if (!is_absent(path)) {
            if (strncmp(asset->path, "config/", 7) && !asset_matches(path, asset)) return false;
            continue;
        }
        snprintf(path, sizeof(path), STAGED_MC "%s", asset->path);
        if (!asset_matches(path, asset)) {
            if (!strncmp(asset->path, "config/", 7)) continue;
            return false;
        }
        files->add_missioncontrol[i] = true;
        *needed = true;
    }
    return true;
}

static bool package_supported(void) {
    if (hosversionGet() != MAKEHOSVERSION(21, 1, 0)) return false;
    FILE *file = fopen(SD "atmosphere/package3", "rb");
    if (!file) return false;
    unsigned char header[64];
    const bool read = fread(header, 1, sizeof(header), file) == sizeof(header);
    fclose(file);
    return read && !memcmp(header, "PK31", 4) && !memcmp(header + 0x39, "\x02\x0c\x01\x03\x37\x3f\x4e", 7);
}

static bool read_ini(SetupFiles *files) {
    FILE *file = fopen(BOOT_INI, "rb");
    if (!file) return false;
    files->ini = malloc(IniLimit + 1);
    if (!files->ini) {
        fclose(file);
        return false;
    }
    files->ini_size = fread(files->ini, 1, IniLimit + 1, file);
    const bool success = files->ini_size <= IniLimit && !ferror(file) &&
                         !memchr(files->ini, 0, files->ini_size);
    fclose(file);
    return success;
}

static const char *prepare(SetupFiles *files, KtSetupPlan *plan) {
    *plan = (KtSetupPlan){0};
    if (!package_supported()) return "Setup requires Atmosphere 1.12.2 and emuMMC firmware 21.1.0.";
    if (!read_ini(files) || !ktHekateProfile(files->ini, files->ini_size, &plan->profile))
        return "Choose a compatible emuMMC profile with the Windows installer.";
    files->kip = ktSetupEmbeddedKip(&files->kip_size);
    if (files->kip_size < 256 || memcmp(files->kip, "KIP1", 4))
        return "This build has no HCI payload. Use the complete release NRO.";
    unsigned char existing[32], embedded[32];
    sha256CalculateHash(embedded, files->kip, files->kip_size);
    files->update_kip = !file_hash(KIP_PATH, existing) || memcmp(existing, embedded, sizeof(existing));
    if (!prepare_missioncontrol(files, &plan->install_missioncontrol))
        return "Stage the official MissionControl 0.16.2 files or use the Windows installer.";
    plan->boot_changes = files->update_kip || !plan->profile.has_kip || plan->install_missioncontrol;
    return NULL;
}

const char *ktSetupPlan(KtSetupPlan *plan) {
    SetupFiles files = {0};
    const char *error = prepare(&files, plan);
    free(files.ini);
    return error;
}

static bool save_file(const char *path, const void *data, size_t size, const char *source, const char *backup) {
    char temp[PathCapacity];
    if (!ensure_parent(path)) return false;
    if (snprintf(temp, sizeof(temp), "%s.kt-%llx", path, (unsigned long long)armGetSystemTick()) >= (int)sizeof(temp)) return false;
    FILE *input = source ? fopen(source, "rb") : NULL;
    if (source && !input) return false;
    FILE *output = fopen(temp, "wb");
    bool success = output != NULL;
    if (output && input) {
        unsigned char buffer[4096];
        size_t count;
        while ((count = fread(buffer, 1, sizeof(buffer), input)) != 0) {
            if (fwrite(buffer, 1, count, output) != count) { success = false; break; }
        }
        success = success && !ferror(input);
    } else if (output) {
        success = fwrite(data, 1, size, output) == size;
    }
    if (input) fclose(input);
    if (output && fclose(output) != 0) success = false;
    bool moved = false;
    if (success) {
        struct stat info;
        if (stat(path, &info) == 0) {
            moved = backup && S_ISREG(info.st_mode) && rename(path, backup) == 0;
            success = moved;
        } else {
            success = errno == ENOENT;
        }
    }
    if (success) success = rename(temp, path) == 0;
    if (!success) {
        if (moved) (void)rename(backup, path);
        (void)remove(temp);
    }
    return success;
}

static void backup_directory(char directory[PathCapacity]) {
    snprintf(directory, PathCapacity, BACKUP_DIR "%llx-setup", (unsigned long long)armGetSystemTick());
}

static bool write_installation(const KtSetupPlan *plan, const SetupFiles *files) {
    char backup[PathCapacity], kip_backup[PathCapacity], ini_backup[PathCapacity];
    backup_directory(backup);
    // The paths use the fixed backup prefix plus a short hexadecimal tick.
    snprintf(kip_backup, sizeof(kip_backup), "%.200s/k380-hci.kip", backup);
    snprintf(ini_backup, sizeof(ini_backup), "%.200s/hekate_ipl.ini", backup);
    if (!ensure_parent(ini_backup) || !ensure_parent(KIP_PATH)) return false;
    bool kip_written = false;
    size_t mc_processed = 0;
    for (; mc_processed < MissionControlCount; ++mc_processed) {
        if (!files->add_missioncontrol[mc_processed]) continue;
        char source[PathCapacity], path[PathCapacity];
        snprintf(source, sizeof(source), STAGED_MC "%s", missioncontrol[mc_processed].path);
        snprintf(path, sizeof(path), SD "%s", missioncontrol[mc_processed].path);
        if (!save_file(path, NULL, 0, source, NULL)) goto rollback;
    }
    if (files->update_kip) {
        if (!save_file(KIP_PATH, files->kip, files->kip_size, NULL, kip_backup)) goto rollback;
        kip_written = true;
    }
    if (!plan->profile.has_kip) {
        const char *line = plan->profile.crlf ? "\r\n" KT_HEKATE_KIP : "\n" KT_HEKATE_KIP;
        const size_t insert = plan->profile.insert_at;
        const size_t extra = strlen(line);
        char *ini = malloc(files->ini_size + extra);
        if (!ini) goto rollback;
        memcpy(ini, files->ini, insert);
        memcpy(ini + insert, line, extra);
        memcpy(ini + insert + extra, files->ini + insert, files->ini_size - insert);
        const bool saved = save_file(BOOT_INI, ini, files->ini_size + extra, NULL, ini_backup);
        free(ini);
        if (!saved) goto rollback;
    }
    return true;

rollback:
    if (kip_written) {
        (void)remove(KIP_PATH);
        if (!is_absent(kip_backup)) (void)rename(kip_backup, KIP_PATH);
    }
    for (size_t i = 0; i < mc_processed; ++i) {
        if (files->add_missioncontrol[i]) {
            char path[PathCapacity];
            snprintf(path, sizeof(path), SD "%s", missioncontrol[i].path);
            (void)remove(path);
        }
    }
    return false;
}

const char *ktSetupInstall(const KtSetupPlan *approved) {
    SetupFiles files = {0};
    KtSetupPlan current;
    const char *error = prepare(&files, &current);
    if (!error && (strcmp(current.profile.name, approved->profile.name) ||
                   current.install_missioncontrol != approved->install_missioncontrol))
        error = "The SD card changed. Review the setup screen and try again.";
    if (!error && current.boot_changes && !write_installation(&current, &files))
        error = "SD write failed. See /KeyboardTaco-backups before rebooting.";
    free(files.ini);
    return error;
}

bool ktSetupSaveAddress(uint64_t address) {
    const unsigned char mac[] = {address >> 40, address >> 32, address >> 24, address >> 16, address >> 8, address};
    char text[20], backup[PathCapacity], path[PathCapacity];
    snprintf(text, sizeof(text), "%02X:%02X:%02X:%02X:%02X:%02X\r\n", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
    backup_directory(backup);
    snprintf(path, sizeof(path), "%.200s/address.txt", backup);
    return (is_absent(ADDRESS_PATH) || ensure_parent(path)) && save_file(ADDRESS_PATH, text, strlen(text), NULL, path);
}
