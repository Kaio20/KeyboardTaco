#include "setup_ini.h"

#include <assert.h>
#include <string.h>

int main(void) {
    KtHekateProfile profile;
    const char original[] =
        "\xef\xbb\xbf[config]\r\nautoboot=0\r\n"
        "[Atmosphere emuMMC]\r\npkg3=atmosphere/package3\r\nemummcforce=1\r\n"
        "[Stock sysMMC]\r\npkg3=atmosphere/package3\r\nstock=1\r\n";
    assert(ktHekateProfile(original, strlen(original), &profile));
    assert(!strcmp(profile.name, "Atmosphere emuMMC"));
    assert(profile.crlf && !profile.has_kip);
    assert(original + profile.insert_at == strstr(original, "\r\nemummcforce"));

    const char installed[] = "[My emuMMC]\npkg3=atmosphere/package3\n" KT_HEKATE_KIP "\nemummcforce=1";
    assert(ktHekateProfile(installed, strlen(installed), &profile));
    assert(profile.has_kip && !profile.crlf);

    const char before[] = "[One]\n" KT_HEKATE_KIP "\npkg3=atmosphere/package3\nemummcforce=1";
    assert(!ktHekateProfile(before, strlen(before), &profile));

    const char duplicate[] =
        "[Atmosphere emuMMC]\npkg3=atmosphere/package3\nemummcforce=1\n"
        "[Atmosphere emuMMC]\npkg3=atmosphere/package3\nstock=1";
    assert(!ktHekateProfile(duplicate, strlen(duplicate), &profile));

    const char multiple[] =
        "[One]\npkg3=atmosphere/package3\nemummcforce=1\n"
        "[Two]\npkg3=atmosphere/package3\nemummcforce=1";
    assert(!ktHekateProfile(multiple, strlen(multiple), &profile));

    const char preferred[] =
        "[One]\npkg3=atmosphere/package3\nemummcforce=1\n"
        "[Atmosphere emuMMC]\npkg3=atmosphere/package3\nemummcforce=1\n";
    assert(ktHekateProfile(preferred, strlen(preferred), &profile));
    assert(!strcmp(profile.name, "Atmosphere emuMMC"));

    const char conflict[] = "[One]\npkg3=atmosphere/package3\nkip1=other.kip\nemummcforce=1";
    assert(!ktHekateProfile(conflict, strlen(conflict), &profile));

    const char stock[] = "[Stock]\npkg3=atmosphere/package3\nstock=1\nemummcforce=1";
    assert(!ktHekateProfile(stock, strlen(stock), &profile));
    return 0;
}
