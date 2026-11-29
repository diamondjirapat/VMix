#include "Tray.h"

#ifndef VM_HAVE_SNI
int vm_tray_start (const unsigned char* a, int s, vm_tray_callback c, void* u) { (void) a; (void) s; (void) c; (void) u; return -1; }
void vm_tray_stop (void) {}
int vm_tray_is_supported (void) { return 0; }
#else

#include <systemd/sd-bus.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static sd_bus* bus = NULL;
static pthread_t thread;
static atomic_int running = 0;
static vm_tray_callback callback = NULL;
static void* callbackUser = NULL;
static char service[128];
static unsigned char* pixels = NULL;
static int pixelSize = 0;

static const char* WATCHER = "org.kde.StatusNotifierWatcher";

int vm_tray_is_supported (void) { return 1; }

static void fire (int action) { if (callback) callback (action, callbackUser); }

//------------------------------------------------------------------------------
// org.kde.StatusNotifierItem

static int appendPixmaps (sd_bus_message* m, int withIcon)
{
    int r = sd_bus_message_open_container (m, 'a', "(iiay)");
    if (r < 0) return r;
    if (withIcon && pixels != NULL)
    {
        sd_bus_message_open_container (m, 'r', "iiay");
        sd_bus_message_append (m, "ii", pixelSize, pixelSize);
        sd_bus_message_append_array (m, 'y', pixels, (size_t) pixelSize * (size_t) pixelSize * 4);
        sd_bus_message_close_container (m);
    }
    return sd_bus_message_close_container (m);
}

static int sniGet (sd_bus* b, const char* path, const char* iface, const char* p, sd_bus_message* m, void* ud, sd_bus_error* e)
{
    (void) b; (void) path; (void) iface; (void) ud; (void) e;
    if (! strcmp (p, "Category"))   return sd_bus_message_append (m, "s", "ApplicationStatus");
    if (! strcmp (p, "Id"))         return sd_bus_message_append (m, "s", "vmix");
    if (! strcmp (p, "Title"))      return sd_bus_message_append (m, "s", "VMix");
    if (! strcmp (p, "Status"))     return sd_bus_message_append (m, "s", "Active");
    if (! strcmp (p, "WindowId"))   return sd_bus_message_append (m, "i", 0);
    if (! strcmp (p, "IconName"))   return sd_bus_message_append (m, "s", "");
    if (! strcmp (p, "IconPixmap")) return appendPixmaps (m, 1);
    if (! strcmp (p, "OverlayIconName") || ! strcmp (p, "AttentionIconName") || ! strcmp (p, "AttentionMovieName"))
        return sd_bus_message_append (m, "s", "");
    if (! strcmp (p, "OverlayIconPixmap") || ! strcmp (p, "AttentionIconPixmap")) return appendPixmaps (m, 0);
    if (! strcmp (p, "ItemIsMenu")) return sd_bus_message_append (m, "b", 0);
    if (! strcmp (p, "Menu"))       return sd_bus_message_append (m, "o", "/MenuBar");
    if (! strcmp (p, "ToolTip"))
    {
        sd_bus_message_open_container (m, 'r', "sa(iiay)ss");
        sd_bus_message_append (m, "s", "");
        appendPixmaps (m, 0);
        sd_bus_message_append (m, "ss", "VMix", "Running in the background");
        return sd_bus_message_close_container (m);
    }
    return -ENOENT;
}

static int sniActivate (sd_bus_message* m, void* ud, sd_bus_error* e)          { (void) ud; (void) e; fire (VM_TRAY_TOGGLE); return sd_bus_reply_method_return (m, ""); }
static int sniSecondaryActivate (sd_bus_message* m, void* ud, sd_bus_error* e) { (void) ud; (void) e; fire (VM_TRAY_SHOW); return sd_bus_reply_method_return (m, ""); }
static int sniNoop (sd_bus_message* m, void* ud, sd_bus_error* e)              { (void) ud; (void) e; return sd_bus_reply_method_return (m, ""); }

static const sd_bus_vtable sniVtable[] = {
    SD_BUS_VTABLE_START (0),
    SD_BUS_PROPERTY ("Category", "s", sniGet, 0, SD_BUS_VTABLE_PROPERTY_CONST),
    SD_BUS_PROPERTY ("Id", "s", sniGet, 0, SD_BUS_VTABLE_PROPERTY_CONST),
    SD_BUS_PROPERTY ("Title", "s", sniGet, 0, SD_BUS_VTABLE_PROPERTY_CONST),
    SD_BUS_PROPERTY ("Status", "s", sniGet, 0, SD_BUS_VTABLE_PROPERTY_CONST),
    SD_BUS_PROPERTY ("WindowId", "i", sniGet, 0, SD_BUS_VTABLE_PROPERTY_CONST),
    SD_BUS_PROPERTY ("IconName", "s", sniGet, 0, SD_BUS_VTABLE_PROPERTY_CONST),
    SD_BUS_PROPERTY ("IconPixmap", "a(iiay)", sniGet, 0, SD_BUS_VTABLE_PROPERTY_CONST),
    SD_BUS_PROPERTY ("OverlayIconName", "s", sniGet, 0, SD_BUS_VTABLE_PROPERTY_CONST),
    SD_BUS_PROPERTY ("OverlayIconPixmap", "a(iiay)", sniGet, 0, SD_BUS_VTABLE_PROPERTY_CONST),
    SD_BUS_PROPERTY ("AttentionIconName", "s", sniGet, 0, SD_BUS_VTABLE_PROPERTY_CONST),
    SD_BUS_PROPERTY ("AttentionIconPixmap", "a(iiay)", sniGet, 0, SD_BUS_VTABLE_PROPERTY_CONST),
    SD_BUS_PROPERTY ("AttentionMovieName", "s", sniGet, 0, SD_BUS_VTABLE_PROPERTY_CONST),
    SD_BUS_PROPERTY ("ToolTip", "(sa(iiay)ss)", sniGet, 0, SD_BUS_VTABLE_PROPERTY_CONST),
    SD_BUS_PROPERTY ("ItemIsMenu", "b", sniGet, 0, SD_BUS_VTABLE_PROPERTY_CONST),
    SD_BUS_PROPERTY ("Menu", "o", sniGet, 0, SD_BUS_VTABLE_PROPERTY_CONST),
    SD_BUS_METHOD ("ContextMenu", "ii", "", sniNoop, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD ("Activate", "ii", "", sniActivate, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD ("SecondaryActivate", "ii", "", sniSecondaryActivate, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD ("Scroll", "is", "", sniNoop, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_SIGNAL ("NewTitle", "", 0),
    SD_BUS_SIGNAL ("NewIcon", "", 0),
    SD_BUS_SIGNAL ("NewAttentionIcon", "", 0),
    SD_BUS_SIGNAL ("NewOverlayIcon", "", 0),
    SD_BUS_SIGNAL ("NewToolTip", "", 0),
    SD_BUS_SIGNAL ("NewStatus", "s", 0),
    SD_BUS_VTABLE_END
};

//------------------------------------------------------------------------------
// com.canonical.dbusmenu  (root 0: [1 Show] [2 separator] [3 Quit])

enum { MENU_ROOT = 0, MENU_SHOW = 1, MENU_SEP = 2, MENU_QUIT = 3 };

static void svString (sd_bus_message* m, const char* k, const char* v)
{
    sd_bus_message_open_container (m, 'e', "sv");
    sd_bus_message_append (m, "s", k);
    sd_bus_message_open_container (m, 'v', "s");
    sd_bus_message_append (m, "s", v);
    sd_bus_message_close_container (m);
    sd_bus_message_close_container (m);
}

static void itemProps (sd_bus_message* m, int id)
{
    sd_bus_message_open_container (m, 'a', "{sv}");
    switch (id)
    {
        case MENU_ROOT: svString (m, "children-display", "submenu"); break;
        case MENU_SHOW: svString (m, "label", "Show VMix"); break;
        case MENU_SEP:  svString (m, "type", "separator"); break;
        case MENU_QUIT: svString (m, "label", "Quit"); break;
        default: break;
    }
    sd_bus_message_close_container (m);
}

static void writeItem (sd_bus_message* m, int id, int depth)
{
    sd_bus_message_open_container (m, 'r', "ia{sv}av");
    sd_bus_message_append (m, "i", id);
    itemProps (m, id);
    sd_bus_message_open_container (m, 'a', "v");
    if (id == MENU_ROOT && depth != 0)
        for (int c = MENU_SHOW; c <= MENU_QUIT; ++c)
        {
            sd_bus_message_open_container (m, 'v', "(ia{sv}av)");
            writeItem (m, c, depth < 0 ? -1 : depth - 1);
            sd_bus_message_close_container (m);
        }
    sd_bus_message_close_container (m);
    sd_bus_message_close_container (m);
}

static int menuGetLayout (sd_bus_message* m, void* ud, sd_bus_error* e)
{
    (void) ud; (void) e;
    int parent = 0, depth = -1;
    int r = sd_bus_message_read (m, "ii", &parent, &depth);
    if (r < 0) return r;
    sd_bus_message* reply = NULL;
    r = sd_bus_message_new_method_return (m, &reply);
    if (r < 0) return r;
    sd_bus_message_append (reply, "u", 1);
    writeItem (reply, parent >= MENU_ROOT && parent <= MENU_QUIT ? parent : MENU_ROOT, depth);
    r = sd_bus_send (NULL, reply, NULL);
    sd_bus_message_unref (reply);
    return r;
}

static int menuGetGroupProperties (sd_bus_message* m, void* ud, sd_bus_error* e)
{
    (void) ud; (void) e;
    int ids[16], n = 0, id;
    if (sd_bus_message_enter_container (m, 'a', "i") >= 0)
    {
        while (n < 16 && sd_bus_message_read (m, "i", &id) > 0) ids[n++] = id;
        sd_bus_message_exit_container (m);
    }
    if (n == 0) for (id = MENU_ROOT; id <= MENU_QUIT; ++id) ids[n++] = id;

    sd_bus_message* reply = NULL;
    int r = sd_bus_message_new_method_return (m, &reply);
    if (r < 0) return r;
    sd_bus_message_open_container (reply, 'a', "(ia{sv})");
    for (int i = 0; i < n; ++i)
    {
        if (ids[i] < MENU_ROOT || ids[i] > MENU_QUIT) continue;
        sd_bus_message_open_container (reply, 'r', "ia{sv}");
        sd_bus_message_append (reply, "i", ids[i]);
        itemProps (reply, ids[i]);
        sd_bus_message_close_container (reply);
    }
    sd_bus_message_close_container (reply);
    r = sd_bus_send (NULL, reply, NULL);
    sd_bus_message_unref (reply);
    return r;
}

static int menuGetProperty (sd_bus_message* m, void* ud, sd_bus_error* e)
{
    (void) ud; (void) e;
    return sd_bus_reply_method_return (m, "v", "s", "");
}

static void handleEvent (int id, const char* eventId)
{
    if (strcmp (eventId, "clicked") != 0) return;
    if (id == MENU_SHOW) fire (VM_TRAY_SHOW);
    else if (id == MENU_QUIT) fire (VM_TRAY_QUIT);
}

static int menuEvent (sd_bus_message* m, void* ud, sd_bus_error* e)
{
    (void) ud; (void) e;
    int id = 0; const char* ev = "";
    int r = sd_bus_message_read (m, "is", &id, &ev);
    if (r < 0) return r;
    handleEvent (id, ev);
    return sd_bus_reply_method_return (m, "");
}

static int menuEventGroup (sd_bus_message* m, void* ud, sd_bus_error* e)
{
    (void) ud; (void) e;
    if (sd_bus_message_enter_container (m, 'a', "(isvu)") >= 0)
    {
        while (sd_bus_message_enter_container (m, 'r', "isvu") > 0)
        {
            int id = 0; const char* ev = "";
            if (sd_bus_message_read (m, "is", &id, &ev) >= 0) handleEvent (id, ev);
            sd_bus_message_skip (m, "vu");
            sd_bus_message_exit_container (m);
        }
        sd_bus_message_exit_container (m);
    }
    return sd_bus_reply_method_return (m, "ai", 0);
}

static int menuAboutToShow (sd_bus_message* m, void* ud, sd_bus_error* e)      { (void) ud; (void) e; return sd_bus_reply_method_return (m, "b", 0); }
static int menuAboutToShowGroup (sd_bus_message* m, void* ud, sd_bus_error* e) { (void) ud; (void) e; return sd_bus_reply_method_return (m, "aiai", 0, 0); }

static int menuGet (sd_bus* b, const char* path, const char* iface, const char* p, sd_bus_message* m, void* ud, sd_bus_error* e)
{
    (void) b; (void) path; (void) iface; (void) ud; (void) e;
    if (! strcmp (p, "Version"))       return sd_bus_message_append (m, "u", 3);
    if (! strcmp (p, "TextDirection")) return sd_bus_message_append (m, "s", "ltr");
    if (! strcmp (p, "Status"))        return sd_bus_message_append (m, "s", "normal");
    if (! strcmp (p, "IconThemePath")) return sd_bus_message_append (m, "as", 0);
    return -ENOENT;
}

static const sd_bus_vtable menuVtable[] = {
    SD_BUS_VTABLE_START (0),
    SD_BUS_PROPERTY ("Version", "u", menuGet, 0, SD_BUS_VTABLE_PROPERTY_CONST),
    SD_BUS_PROPERTY ("TextDirection", "s", menuGet, 0, SD_BUS_VTABLE_PROPERTY_CONST),
    SD_BUS_PROPERTY ("Status", "s", menuGet, 0, SD_BUS_VTABLE_PROPERTY_CONST),
    SD_BUS_PROPERTY ("IconThemePath", "as", menuGet, 0, SD_BUS_VTABLE_PROPERTY_CONST),
    SD_BUS_METHOD ("GetLayout", "iias", "u(ia{sv}av)", menuGetLayout, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD ("GetGroupProperties", "aias", "a(ia{sv})", menuGetGroupProperties, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD ("GetProperty", "is", "v", menuGetProperty, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD ("Event", "isvu", "", menuEvent, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD ("EventGroup", "a(isvu)", "ai", menuEventGroup, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD ("AboutToShow", "i", "b", menuAboutToShow, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD ("AboutToShowGroup", "ai", "aiai", menuAboutToShowGroup, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_SIGNAL ("ItemsPropertiesUpdated", "a(ia{sv})a(ias)", 0),
    SD_BUS_SIGNAL ("LayoutUpdated", "ui", 0),
    SD_BUS_SIGNAL ("ItemActivationRequested", "iu", 0),
    SD_BUS_VTABLE_END
};

//------------------------------------------------------------------------------

static void registerWithWatcher (void)
{
    sd_bus_call_method_async (bus, NULL, WATCHER, "/StatusNotifierWatcher", WATCHER,
                              "RegisterStatusNotifierItem", NULL, NULL, "s", service);
}

static int onNameOwnerChanged (sd_bus_message* m, void* ud, sd_bus_error* e)
{
    (void) ud; (void) e;
    const char *name = NULL, *oldOwner = NULL, *newOwner = NULL;
    if (sd_bus_message_read (m, "sss", &name, &oldOwner, &newOwner) >= 0
        && name != NULL && ! strcmp (name, WATCHER) && newOwner != NULL && newOwner[0] != 0)
        registerWithWatcher(); // the panel (re)started
    return 0;
}

static void* loop (void* arg)
{
    (void) arg;
    while (atomic_load (&running))
    {
        int r = sd_bus_process (bus, NULL);
        if (r < 0) break;
        if (r > 0) continue;
        sd_bus_wait (bus, 200000);
    }
    return NULL;
}

int vm_tray_start (const unsigned char* argb, int size, vm_tray_callback cb, void* user)
{
    if (bus != NULL) return 0;
    if (sd_bus_open_user (&bus) < 0) { bus = NULL; return -1; }

    callback = cb;
    callbackUser = user;
    pixelSize = size;
    pixels = malloc ((size_t) size * (size_t) size * 4);
    if (pixels) memcpy (pixels, argb, (size_t) size * (size_t) size * 4);

    snprintf (service, sizeof service, "org.kde.StatusNotifierItem-%d-1", (int) getpid());
    if (sd_bus_request_name (bus, service, 0) < 0
        || sd_bus_add_object_vtable (bus, NULL, "/StatusNotifierItem", "org.kde.StatusNotifierItem", sniVtable, NULL) < 0
        || sd_bus_add_object_vtable (bus, NULL, "/MenuBar", "com.canonical.dbusmenu", menuVtable, NULL) < 0)
    {
        sd_bus_flush_close_unref (bus);
        bus = NULL;
        return -1;
    }
    sd_bus_match_signal (bus, NULL, "org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus",
                         "NameOwnerChanged", onNameOwnerChanged, NULL);
    registerWithWatcher();

    atomic_store (&running, 1);
    if (pthread_create (&thread, NULL, loop, NULL) != 0)
    {
        atomic_store (&running, 0);
        sd_bus_flush_close_unref (bus);
        bus = NULL;
        return -1;
    }
    return 0;
}

void vm_tray_stop (void)
{
    if (bus == NULL) return;
    atomic_store (&running, 0);
    pthread_join (thread, NULL);
    sd_bus_flush_close_unref (bus);
    bus = NULL;
    free (pixels);
    pixels = NULL;
    callback = NULL;
}
#endif
