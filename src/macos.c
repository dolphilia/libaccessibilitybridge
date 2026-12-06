#include <accessibilitybridge/macos.h>
#include <libcocoa/canvas.h>
#include <libcocoa/panels.h>
#include "accesskit_tree.h"

#include <stdlib.h>

struct ab_macos {
    ab_bridge *bridge;
    struct accesskit_macos_subclassing_adapter *native;
    libcocoa_ref view;
    ab_id *menus;
    size_t menu_count;
    size_t references;
    bool focused;
};

typedef struct {
    ab_macos *adapter;
    ab_id id;
    accesskit_action action;
} queued_action;

static struct accesskit_tree_update *make_update(void *opaque)
{
    const ab_macos *adapter = opaque;
    return ab_accesskit_tree(adapter->bridge, 1);
}

static void dispose_native(ab_macos *adapter)
{
    libcocoa_ax_close_menu_focus(adapter->view, 0);
    if (adapter->native) accesskit_macos_subclassing_adapter_free(adapter->native);
    adapter->native = NULL;
    adapter->bridge = NULL;
    libcocoa_release(adapter->view);
    adapter->view = NULL;
    free(adapter->menus);
    adapter->menus = NULL;
    adapter->menu_count = 0;
}

static void release(ab_macos *adapter)
{
    if (--adapter->references == 0) free(adapter);
}

static void prepare_menu_focus(ab_macos *adapter)
{
    const ab_node *focused = adapter->focused ? ab_find(adapter->bridge, ab_focus(adapter->bridge)) : NULL;
    size_t count = 0;
    for (const ab_node *node = focused; node;
         node = ab_find(adapter->bridge, node->parent)) {
        if (node->role == AB_MENU) ++count;
    }
    ab_id *menus = count ? malloc(count * sizeof(*menus)) : NULL;
    if (menus) {
        size_t index = count;
        for (const ab_node *node = focused; node; node = ab_find(adapter->bridge, node->parent)) {
            if (node->role == AB_MENU) menus[--index] = node->id;
        }
    } else {
        count = 0;
    }
    size_t keep = 0;
    while (keep < count && keep < adapter->menu_count && menus[keep] == adapter->menus[keep]) ++keep;
    libcocoa_ax_close_menu_focus(adapter->view, keep);
    free(adapter->menus);
    adapter->menus = menus;
    adapter->menu_count = count;
}

static void changed(void *opaque, const ab_event *events, size_t count)
{
    ab_macos *adapter = opaque;
    if (!count) return;
    if (events[0].changes & AB_DISCONNECTED) {
        dispose_native(adapter);
        return;
    }
    bool menus_changed = false;
    for (size_t i = 0; i < count; ++i) {
        if (events[i].changes & (AB_CHANGED_FOCUS | AB_CHANGED_MENU)) {
            menus_changed = true;
            break;
        }
    }
    if (menus_changed) prepare_menu_focus(adapter);
    struct accesskit_macos_queued_events *pending =
        accesskit_macos_subclassing_adapter_update_if_active(adapter->native, make_update, adapter);
    if (menus_changed) libcocoa_ax_sync_menu_focus(adapter->view, adapter->menu_count != 0);
    if (pending) accesskit_macos_queued_events_raise(pending);
}

static void deliver(void *opaque)
{
    queued_action *request = opaque;
    ab_macos *adapter = request->adapter;
    const ab_node *node = ab_find(adapter->bridge, request->id);
    if (node) {
        const ab_action action = ab_accesskit_action(node, request->action);
        if (action) ab_request(adapter->bridge, request->id, action);
    }
    free(request);
    release(adapter);
}

static void schedule(struct accesskit_action_request *request, void *opaque)
{
    /* The AppKit adapter delivers callbacks on its owning main thread.
       Defer until the adapter has returned from the OS AX action. */
    ab_macos *adapter = opaque;
    if (libcocoa_is_main_thread() && adapter->bridge) {
        queued_action *next = malloc(sizeof(*next));
        if (next) {
            *next = (queued_action){adapter, request->target_node, request->action};
            ++adapter->references;
            libcocoa_enqueue_main(deliver, next);
        }
    }
    accesskit_action_request_free(request);
}

ab_macos *ab_macos_attach(ab_bridge *bridge, void *view, bool focused)
{
    if (!libcocoa_is_main_thread() || !ab_root(bridge) || !view) return NULL;
    ab_macos *adapter = calloc(1, sizeof(*adapter));
    if (!adapter) return NULL;
    adapter->references = 1;
    adapter->bridge = bridge;
    adapter->view = libcocoa_retain(view);
    if (ab_observe(bridge, changed, adapter) != AB_OK) {
        dispose_native(adapter);
        free(adapter);
        return NULL;
    }
    adapter->native = accesskit_macos_subclassing_adapter_new(view, make_update, adapter, schedule, adapter);
    if (!adapter->native) {
        ab_unobserve(bridge, adapter);
        dispose_native(adapter);
        free(adapter);
        return NULL;
    }
    ab_macos_focus(adapter, focused);
    return adapter;
}

void ab_macos_focus(ab_macos *adapter, bool focused)
{
    if (!adapter || !adapter->native || !libcocoa_is_main_thread()) return;
    adapter->focused = focused;
    prepare_menu_focus(adapter);
    struct accesskit_macos_queued_events *pending =
        accesskit_macos_subclassing_adapter_update_view_focus_state(adapter->native, focused);
    libcocoa_ax_sync_menu_focus(adapter->view, adapter->menu_count != 0);
    if (pending) accesskit_macos_queued_events_raise(pending);
}

ab_result ab_macos_detach(ab_macos *adapter)
{
    if (!adapter) return AB_OK;
    if (!libcocoa_is_main_thread()) return AB_INVALID;
    if (adapter->bridge) {
        const ab_result result = ab_unobserve(adapter->bridge, adapter);
        if (result != AB_OK) return result;
    }
    dispose_native(adapter);
    release(adapter);
    return AB_OK;
}
