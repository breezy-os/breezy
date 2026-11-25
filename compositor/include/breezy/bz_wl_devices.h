#ifndef BZ_WL_DEVICES_H
#define BZ_WL_DEVICES_H
// #################################################################################################

#include <stdint.h>

#include <wayland-server.h>

#include "breezy/bz_breezy.h"

// -- wl_seat --
#define BZ_SEAT_VERSION 9
void bz_seat_constructor(struct wl_client *client, void *data, uint32_t version, uint32_t id);
void bz_seat_dtor(struct wl_resource *data);
struct bz_wl_seat {
	struct wl_resource *resource; // The "wl_seat"
	struct bz_list *data_devices; // List of "struct bz_data_device *"
	struct bz_list *keyboards;    // List of "struct wl_resource *"
	struct bz_list *pointers;     // List of "struct wl_resource *"
};

// -- wl_pointer --
#define BZ_POINTER_VERSION 9 // TODO: version 11 exists - upgrade?
void bz_pointer_dtor(struct wl_resource *data);
struct bz_cursor {
	struct bz_surface *surface;
	struct bz_position hotspot;
};

// -- wl_keyboard --
#define BZ_KEYBOARD_VERSION 9
void bz_keyboard_dtor(struct wl_resource *data);
void bz_keyboard_notify_enter(uint32_t enter_serial, uint32_t modifiers_serial, struct xkb_state *xkbstate, struct wl_resource *keyboard, struct wl_resource *surface);

// -- wl_output --
#define BZ_OUTPUT_VERSION 4
void bz_output_constructor(struct wl_client *client, void *data, uint32_t version, uint32_t id);

struct bz_output {
	/** Numerator over 120 (see fractional scaling protocol) */
	uint32_t scale;
	enum wl_output_transform transform;
	/** Monitor resolution (from mode) and placement. */
	struct bz_rect output_bounds;
	/** Compositor's "resolution" for the purposes of surface placement. */
	struct bz_rect compositor_bounds;
	int32_t refresh_rate;
	struct bz_size size_in_mms; // Size in millimeters
	char *make;
	char *model;
	char *name;
	char *description;
	enum wl_output_subpixel subpixel;
	bz_mat3 projection;
};

// -- wl_data_device_manager --
#define BZ_DATA_DEVICE_MANAGER_VERSION 3 // TODO: version 4 exists - upgrade?
void bz_data_device_manager_constructor(struct wl_client *client, void *data, uint32_t version, uint32_t id);

// -- wl_data_device --
#define BZ_DATA_DEVICE_VERSION 3 // TODO: version 4 exists - upgrade?
struct bz_data_device {
	struct wl_resource *resource; // The "wl_data_device"
	struct bz_wl_seat *seat;
};

// #################################################################################################
#endif
