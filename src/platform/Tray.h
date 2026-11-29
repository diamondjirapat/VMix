#pragma once
// System tray icon via the freedesktop StatusNotifierItem protocol (D-Bus),
// which is what Wayland panels (Waybar, quickshell, KDE, ...) understand.
#ifdef __cplusplus
extern "C" {
#endif

enum { VM_TRAY_SHOW = 1, VM_TRAY_QUIT = 2, VM_TRAY_TOGGLE = 3 };
typedef void (*vm_tray_callback) (int action, void* user);

// argb: size*size pixels, 4 bytes each, ARGB32 in network byte order.
// Returns 0 on success. Callbacks arrive on the tray's own thread.
int vm_tray_start (const unsigned char* argb, int size, vm_tray_callback cb, void* user);
void vm_tray_stop (void);
int vm_tray_is_supported (void);

#ifdef __cplusplus
}
#endif
