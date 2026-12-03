/* (app) The console's install tree on extended storage is never walked by the pkg index (review 03.12.2026, P-1): everything below
 * /mnt/extN/user, also when a scan folder names it ("user", "user/app", "./user"). Includes src/ps4m_pkgindex.c for its static
 * system_tree(); see run.sh. */
#include "../../src/ps4m_pkgindex.c"

static int g_fail, g_ok;
#define CHECK(c, ...) do { if (c) g_ok++; else { g_fail++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

int main(void) {
    static const char *const yes[] = {
        "/mnt/ext0/user", "/mnt/ext0/user/", "/mnt/ext0/user/app", "/mnt/ext0/user/app/CUSA00001",
        "/mnt/ext1/user/patch", "/mnt/ext0/./user", "/mnt/ext0//user/app", "/mnt/ext0/user/./app", "/mnt/ext12/user",
    };
    static const char *const no[] = {
        "/mnt/ext0", "/mnt/ext0/users", "/mnt/ext0/pkg/user", "/mnt/ext0/ps4", "/mnt/usb0/user", "/mnt/usb0/user/app",
        "/mnt/ext/user", "/mnt/exta/user", "user", "/mnt/ext0/userx/app",
    };
    for (size_t i = 0; i < sizeof(yes) / sizeof(yes[0]); i++)
        CHECK(system_tree(yes[i]), "%s is the install tree", yes[i]);
    for (size_t i = 0; i < sizeof(no) / sizeof(no[0]); i++)
        CHECK(!system_tree(no[i]), "%s is not the install tree", no[i]);
    printf("systree: %d ok, %d failed\n", g_ok, g_fail);
    return g_fail != 0;
}
