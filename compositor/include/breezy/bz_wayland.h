#ifndef BZ_WAYLAND_H
#define BZ_WAYLAND_H
// #################################################################################################

#include "breezy/bz_breezy.h"

int bz_wayland_initialize(struct bz_breezy *breezy);
void bz_wayland_cleanup(struct bz_breezy *breezy);

struct bz_client {
	struct bz_breezy *breezy;
	struct wl_listener client_disconnect_listener;
	pid_t pid;

	struct bz_list *seats; // List of "struct bz_wl_seat *"
	uint32_t last_enter_serial; // Serial from the last wl_pointer::enter event
	struct bz_surface *cursor_surface; // One "cursor" per seat. All wl_pointers impact this one cursor.
};


// -- Core Protocol Versions --

#define BZ_COMPOSITOR_VERSION 6 // TODO: Latest is 7
#define BZ_SUBCOMPOSITOR_VERSION 1
#define BZ_SEAT_VERSION 9 // TODO: Latest is 11
#define BZ_OUTPUT_VERSION 4
#define BZ_DATA_DEVICE_MANAGER_VERSION 3 // TODO: Latest is 4
#define BZ_CALLBACK_VERSION 1

// -- Extension Protocol Versions --

#define BZ_XDG_WM_BASE_VERSION 7
#define BZ_ZXDG_DECORATION_MANAGER_V1_VERSION 2
#define BZ_ZXDG_OUTPUT_MANAGER_V1_VERSION 2 // TODO: Latest is 3

#define BZ_WP_VIEWPORTER_VERSION 1
#define BZ_WP_FRACTIONAL_SCALE_MANAGER_VERSION 1


// #################################################################################################
#endif
