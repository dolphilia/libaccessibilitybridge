#include <accessibilitybridge/macos.h>
#include <libcocoa/panels.h>
#include <accesskit.h>

#include <stdlib.h>

struct ab_macos {
    ab_bridge *bridge;
    struct accesskit_macos_subclassing_adapter *native;
    libcocoa_ref view;
    size_t references;
};

typedef struct {
    ab_macos *adapter;
    ab_id id;
    accesskit_action action;
} queued_action;

static accesskit_role native_role(const ab_node *node)
{
    static const accesskit_role roles[] = {
        [AB_GROUP] = ACCESSKIT_ROLE_GROUP, [AB_BUTTON] = ACCESSKIT_ROLE_BUTTON,
        [AB_CHECKBOX] = ACCESSKIT_ROLE_CHECK_BOX, [AB_TREE] = ACCESSKIT_ROLE_TREE,
        [AB_TREE_ROW] = ACCESSKIT_ROLE_TREE_ITEM, [AB_MENU] = ACCESSKIT_ROLE_MENU,
        [AB_MENU_ITEM] = ACCESSKIT_ROLE_MENU_ITEM,
    };
    if (node->role == AB_MENU_ITEM && node->state & (AB_CHECKABLE | AB_CHECKED))
        return ACCESSKIT_ROLE_MENU_ITEM_CHECK_BOX;
    return roles[node->role];
}

static void actions(struct accesskit_node *native, const ab_node *node)
{
    if (node->state & AB_DISABLED) return;
    if (node->actions & (AB_PRESS | AB_SELECT | AB_SHOW_MENU))
        accesskit_node_add_action(native, ACCESSKIT_ACTION_CLICK);
    if (node->actions & AB_FOCUS) accesskit_node_add_action(native, ACCESSKIT_ACTION_FOCUS);
    if (node->actions & AB_EXPAND && !(node->state & AB_EXPANDED))
        accesskit_node_add_action(native, ACCESSKIT_ACTION_EXPAND);
    if (node->actions & AB_COLLAPSE && node->state & AB_EXPANDED)
        accesskit_node_add_action(native, ACCESSKIT_ACTION_COLLAPSE);
    if (node->actions & AB_SHOW_MENU) accesskit_node_add_action(native, ACCESSKIT_ACTION_SHOW_CONTEXT_MENU);
}

static struct accesskit_tree_update *make_update(void *opaque)
{
    const ab_macos *adapter = opaque;
    const ab_bridge *bridge = adapter->bridge;
    const ab_id root = ab_root(bridge), focus = ab_focus(bridge);
    const size_t count = ab_count(bridge);
    struct accesskit_tree_update *update = accesskit_tree_update_with_capacity_and_focus(count, focus ? focus : root);
    accesskit_tree_update_set_tree_info(update, accesskit_tree_info_new(root));
    for (size_t i = 0; i < count; ++i) {
        const ab_node *node = ab_node_at(bridge, i);
        if (!ab_visible(bridge, node->id)) continue;
        struct accesskit_node *native = accesskit_node_new(native_role(node));
        accesskit_node_set_label(native, node->name);
        const ab_rect rect = node->bounds;
        accesskit_node_set_bounds(native, (struct accesskit_rect){rect.x, rect.y, rect.x + rect.width, rect.y + rect.height});
        if (node->state & AB_DISABLED) accesskit_node_set_disabled(native);
        if (node->role == AB_TREE_ROW || node->actions & AB_SELECT)
            accesskit_node_set_selected(native, (node->state & AB_SELECTED) != 0);
        if (node->role == AB_CHECKBOX || node->state & (AB_CHECKABLE | AB_CHECKED))
            accesskit_node_set_toggled(native, node->state & AB_CHECKED ? ACCESSKIT_TOGGLED_TRUE : ACCESSKIT_TOGGLED_FALSE);
        if (node->actions & (AB_EXPAND | AB_COLLAPSE))
            accesskit_node_set_expanded(native, (node->state & AB_EXPANDED) != 0);
        if (node->actions & AB_SHOW_MENU) accesskit_node_set_has_popup(native, ACCESSKIT_HAS_POPUP_MENU);
        actions(native, node);
        size_t length;
        const ab_id *children = ab_children(bridge, node->id, &length);
        for (size_t j = 0; j < length; ++j)
            if (ab_visible(bridge, children[j])) accesskit_node_push_child(native, children[j]);
        accesskit_tree_update_push_node(update, node->id, native);
    }
    return update;
}

static void dispose_native(ab_macos *adapter)
{
    if (adapter->native) accesskit_macos_subclassing_adapter_free(adapter->native);
    adapter->native = NULL;
    adapter->bridge = NULL;
    libcocoa_release(adapter->view);
    adapter->view = NULL;
}

static void release(ab_macos *adapter)
{
    if (--adapter->references == 0) free(adapter);
}

static void changed(void *opaque, const ab_event *events, size_t count)
{
    ab_macos *adapter = opaque;
    if (!count) return;
    if (events[0].changes & AB_DISCONNECTED) {
        dispose_native(adapter);
        return;
    }
    struct accesskit_macos_queued_events *pending =
        accesskit_macos_subclassing_adapter_update_if_active(adapter->native, make_update, adapter);
    if (pending) accesskit_macos_queued_events_raise(pending);
}

static ab_action translate(const ab_node *node, accesskit_action action)
{
    switch (action) {
        case ACCESSKIT_ACTION_CLICK:
            if (node->actions & AB_PRESS) return AB_PRESS;
            if (node->actions & AB_SELECT) return AB_SELECT;
            return AB_SHOW_MENU;
        case ACCESSKIT_ACTION_FOCUS: return AB_FOCUS;
        case ACCESSKIT_ACTION_EXPAND: return AB_EXPAND;
        case ACCESSKIT_ACTION_COLLAPSE: return AB_COLLAPSE;
        case ACCESSKIT_ACTION_SHOW_CONTEXT_MENU: return AB_SHOW_MENU;
        default: return 0;
    }
}

static void deliver(void *opaque)
{
    queued_action *request = opaque;
    ab_macos *adapter = request->adapter;
    const ab_node *node = ab_find(adapter->bridge, request->id);
    if (node) {
        const ab_action action = translate(node, request->action);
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
    struct accesskit_macos_queued_events *pending =
        accesskit_macos_subclassing_adapter_update_view_focus_state(adapter->native, focused);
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
