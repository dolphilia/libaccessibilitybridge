#include <accessibilitybridge/macos.h>
#include <libcocoa/views.h>
#include <libcocoa/windows.h>
#include <stdio.h>
#include <stdlib.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "line %d: %s\n", __LINE__, #x); exit(1); } } while (0)

int main(void)
{
    libcocoa_ref pool = libcocoa_pool_create();
    CHECK(libcocoa_application_initialize());
    libcocoa_ref window = libcocoa_window_create(LIBCOCOA_WINDOW_STANDARD, 120, 90, "AX fixture");
    CHECK(window);
    ab_bridge *bridge = ab_create(NULL, NULL);
    CHECK(bridge);
    ab_node nodes[] = {{1, 0, "Window", AB_GROUP, {0, 0, 120, 90}, 0, 0},
                      {2, 1, "Open", AB_BUTTON, {0, 0, 40, 20}, 0, AB_PRESS | AB_FOCUS}};
    CHECK(ab_replace(bridge, nodes, 2, 1, 2) == AB_OK);
    ab_macos *mac = ab_macos_attach(bridge, libcocoa_window_content(window), false);
    CHECK(mac);
    CHECK(!ab_macos_attach(bridge, libcocoa_window_content(window), false));
    nodes[1].state = AB_DISABLED;
    CHECK(ab_replace(bridge, nodes, 2, 1, 1) == AB_OK);
    ab_macos_focus(mac, true);
    CHECK(ab_destroy(bridge) == AB_OK);
    CHECK(ab_macos_detach(mac) == AB_OK);
    libcocoa_window_close(window);
    libcocoa_release(window);
    libcocoa_pool_drain(pool);
}
