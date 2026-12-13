// SPDX-License-Identifier: MIT
/* Native checks for the link's Host stand-in: the channel setting is validated,
 * kept across a stop and start, and applied at once while ready. */
#include <stdio.h>
#include "../components/app_pad_link/include/app_pad_link.h"

static int s_failures;

#define CHECK(cond) do { \
        if (!(cond)) { \
            fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
            ++s_failures; \
        } \
    } while (0)

int main(void)
{
    CHECK(!app_pad_link_set_channel(0));
    CHECK(!app_pad_link_set_channel(14));
    CHECK(app_pad_link_set_channel(6));             /* Before start: used by start. */
    CHECK(app_pad_link_start(NULL));
    CHECK(app_pad_link_stats().status == APP_PAD_LINK_READY);
    CHECK(app_pad_link_stats().channel == 6);
    CHECK(app_pad_link_set_channel(11));            /* While ready: at once. */
    CHECK(app_pad_link_stats().channel == 11);
    CHECK(!app_pad_link_set_channel(200));
    CHECK(app_pad_link_stats().channel == 11);
    app_pad_link_stop();
    CHECK(app_pad_link_start(NULL));                /* Kept until reboot. */
    CHECK(app_pad_link_stats().channel == 11);
    const app_pad_link_config_t config = {.channel = 1};
    app_pad_link_stop();
    CHECK(app_pad_link_start(&config));             /* A configured channel wins. */
    CHECK(app_pad_link_stats().channel == 1);
    if (s_failures) {
        fprintf(stderr, "%d check(s) failed\n", s_failures);
        return 1;
    }
    printf("test_pad_link_host: all checks passed\n");
    return 0;
}
