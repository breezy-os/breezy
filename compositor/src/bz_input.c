// This gives us access to setenv() for setting WAYLAND_DISPLAY on the forked child process
#define _POSIX_C_SOURCE 200809L // NOLINT

#include "breezy/bz_input.h"

#include <errno.h>
#include <libinput.h>
#include <libgen.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <wayland-server.h>
#include <xkbcommon/xkbcommon.h>

#include "breezy/bz_animation.h"
#include "breezy/bz_breezy.h"
#include "breezy/bz_graphics.h"
#include "breezy/bz_list.h"
#include "breezy/bz_logger.h"
#include "breezy/bz_seat.h"
#include "breezy/bz_wayland.h"
#include "breezy/bz_window_management.h"
#include "breezy/bz_wl_devices.h"
#include "breezy/bz_wl_display.h"
#include "breezy/bz_xdg_shell.h"


// These definitions require version 1.12.0 of libxkbcommon, which Ubuntu 24.04 does not provide.
//   These can be deleted in the near-ish future.
#ifndef XKB_KEY_XF86Fn_F1
#define XKB_KEY_XF86Fn_F1                    0x100811d2      /*         KEY_FN_F1 */
#define XKB_KEY_XF86Fn_F2                    0x100811d3      /*         KEY_FN_F2 */
#define XKB_KEY_XF86Fn_F3                    0x100811d4      /*         KEY_FN_F3 */
#define XKB_KEY_XF86Fn_F4                    0x100811d5      /*         KEY_FN_F4 */
#define XKB_KEY_XF86Fn_F5                    0x100811d6      /*         KEY_FN_F5 */
#define XKB_KEY_XF86Fn_F6                    0x100811d7      /*         KEY_FN_F6 */
#define XKB_KEY_XF86Fn_F7                    0x100811d8      /*         KEY_FN_F7 */
#define XKB_KEY_XF86Fn_F8                    0x100811d9      /*         KEY_FN_F8 */
#define XKB_KEY_XF86Fn_F9                    0x100811da      /*         KEY_FN_F9 */
#define XKB_KEY_XF86Fn_F10                   0x100811db      /*         KEY_FN_F10 */
#define XKB_KEY_XF86Fn_F11                   0x100811dc      /*         KEY_FN_F11 */
#define XKB_KEY_XF86Fn_F12                   0x100811dd      /*         KEY_FN_F12 */
#endif


// =================================================================================================
//  File Variables / Declarations
// -------------------------------------------------------------------------------------------------

static int bz_input_open_restricted(const char *path, int flags, void *data);
static void bz_input_close_restricted(int fd, void *data);
static bool bz_input_device_fd_matches(void *fd, void *device);
static void bz_input_process_hotplug_event(struct bz_breezy *breezy, struct libinput_device *device, bool new_plugged_status);
static void bz_input_process_pointer_motion_event(struct bz_breezy *breezy, struct libinput_event_pointer *pt_event);
static void bz_input_process_pointer_button_event(struct bz_breezy *breezy, struct libinput_event_pointer *pt_event);
static void bz_input_process_pointer_scroll_wheel_event(struct bz_breezy *breezy, struct libinput_event_pointer *pt_event);
static bool bz_input_process_wheel_for_axis(struct libinput_event_pointer *pt_event, enum libinput_pointer_axis axis, struct bz_client *client_data);
static void bz_input_process_kb_event(struct bz_breezy *breezy, struct libinput_event_keyboard *kb_event);
static void bz_input_move_active_window(struct bz_breezy *breezy, enum bz_direction direction);
static void bz_input_focus_relative_window(struct bz_breezy *breezy, enum bz_direction direction);
static struct bz_workspace *bz_input_get_target_workspace(struct bz_breezy *breezy, enum bz_in_out direction, bool loop);
static void bz_input_switch_workspace(struct bz_breezy *breezy, enum bz_in_out direction);
static void bz_input_reorder_workspace(struct bz_breezy *breezy, enum bz_in_out direction);
static void bz_input_move_window_to_workspace(struct bz_breezy *breezy, enum bz_in_out direction);
static int bz_input_check_vt_change(bool ctrl_held, bool alt_held, uint32_t keysym);
static void bz_input_spawn_child(const char *socket_name, const char *program_path);


// =================================================================================================
//  Internal API
// -------------------------------------------------------------------------------------------------

static const struct libinput_interface bz_libinput_interface = {
	.open_restricted = bz_input_open_restricted,
	.close_restricted = bz_input_close_restricted,
};

static int bz_input_open_restricted(const char *path, int /*flags*/, void *data)
{
	struct bz_breezy *breezy = data;

	// Open the device
	int fd = 0;
	int device_id = bz_seat_open_device(breezy, path, &fd);

	// Track the new device (needed for closing)
	struct bz_input_device *device = malloc(sizeof(*device));
	device->id = device_id;
	device->fd = fd;
	bz_list_append(breezy->input.device_lookup, device);

	return fd;
}

static void bz_input_close_restricted(int fd, void *data)
{
	struct bz_breezy *breezy = data;

	// Look up and close the device
	struct bz_input_device *device = bz_list_find(breezy->input.device_lookup, &fd, bz_input_device_fd_matches);
	bz_seat_close_device(breezy, device->id);

	// Clean up the (no longer used) device
	bz_list_remove(breezy->input.device_lookup, device, free);
}

/**
 * Compares the given fd (int *) to the given device (struct bz_input_device *), and if the file
 * descriptors are equal, returns true. Used to search for a specific item inside a bz_list.
 */
static bool bz_input_device_fd_matches(void *fd, void *device)
{
	const int *_fd = fd;
	const struct bz_input_device *_device = device;
	return _device->fd == *_fd;
}

static void bz_input_process_hotplug_event(struct bz_breezy *breezy, struct libinput_device *device, bool new_plugged_status)
{
	// Update our plugged in keyboard/pointer counts
	int keyboard_delta = 0;
	if (libinput_device_has_capability(device, LIBINPUT_DEVICE_CAP_KEYBOARD)) {
		breezy->input.keyboard_count += new_plugged_status ? 1 : -1;
	}
	int pointer_delta = 0;
	if (libinput_device_has_capability(device, LIBINPUT_DEVICE_CAP_POINTER)) {
		breezy->input.pointer_count += new_plugged_status ? 1 : -1;
	}

	bz_input_change_device_counts(breezy, keyboard_delta, pointer_delta);
}

void bz_input_change_device_counts(struct bz_breezy *breezy, int keyboard_delta, int pointer_delta)
{
	// Record our initial capabilities so we know if they've changed.
	bool had_keyboard = breezy->input.keyboard_count > 0;
	bool had_pointer  = breezy->input.pointer_count  > 0;

	// Update our counts
	breezy->input.keyboard_count += keyboard_delta;
	breezy->input.pointer_count  += pointer_delta;

	// If the capabilities have changed, broadcast the new capabilities to each client.
	bool has_keyboard = breezy->input.keyboard_count > 0;
	bool has_pointer  = breezy->input.pointer_count  > 0;
	if (had_keyboard != has_keyboard || had_pointer != has_pointer) {
		uint32_t capabilities =
			(has_keyboard ? WL_SEAT_CAPABILITY_KEYBOARD : 0) |
			(has_pointer ? WL_SEAT_CAPABILITY_POINTER : 0);
		struct wl_client *client; bz_list_foreach(client, breezy->wayland.clients) {
			struct bz_client *client_data = wl_client_get_user_data(client);
			struct bz_wl_seat *seat; bz_list_foreach(seat, client_data->seats) {
				wl_seat_send_capabilities(seat->resource, capabilities);
			}
		}
	}

	// We need to track if our seat *ever* had these things, so toggle them to true if able.
	if (has_keyboard) { breezy->input.ever_had_keyboard = true; }
	if (has_pointer)  { breezy->input.ever_had_pointer  = true; }

	bz_info(BZ_LOG_INPUT, "Device hotplugged. New counts: [keyboards: %d], [pointers: %d]",
		breezy->input.keyboard_count, breezy->input.pointer_count);
}

static void bz_input_process_pointer_motion_event(
	struct bz_breezy *breezy,
	struct libinput_event_pointer *pt_event
) {
	int32_t start_x = breezy->gl.cursor.compositor_bounds.x;
	int32_t start_y = breezy->gl.cursor.compositor_bounds.y;
	double delta_x = libinput_event_pointer_get_dx_unaccelerated(pt_event);
	double delta_y = libinput_event_pointer_get_dy_unaccelerated(pt_event);

	// Update the cursor on the screen
	breezy->gl.cursor.compositor_bounds.x = bz_clamp(start_x + delta_x, 0, breezy->drm.current_output->compositor_bounds.w);
	breezy->gl.cursor.compositor_bounds.y = bz_clamp(start_y + delta_y, 0, breezy->drm.current_output->compositor_bounds.h);
	if (breezy->window_mgmt.pointer_focus != nullptr) {
		struct wl_client *client = wl_resource_get_client(breezy->window_mgmt.pointer_focus->resource);
		struct bz_client *client_data = wl_client_get_user_data(client);
		struct bz_surface *cursor = client_data->cursor_surface;
		if (cursor != nullptr) {
			cursor->renderable.compositor_bounds.x = breezy->gl.cursor.compositor_bounds.x;
			cursor->renderable.compositor_bounds.y = breezy->gl.cursor.compositor_bounds.y;
		}
	}

	// Check if we're resizing.
	if (breezy->window_mgmt.resize_divider != nullptr) {
		bz_mgmt_drag_divider(
			&breezy->user_config,
			breezy->window_mgmt.resize_divider->divider,
			(breezy->window_mgmt.resize_divider->divider->direction == BZ_DIVIDER_HORIZONTAL) ? delta_y : delta_x
		);

	} else {
		// Check for surface enter/leave events
		bz_mgmt_update_pointer_position(&breezy->window_mgmt, &breezy->gl.cursor);

		// Send motion events to all the focused surface's wl_pointers.
		struct bz_surface *focused_surf = breezy->window_mgmt.pointer_focus;
		if (focused_surf != nullptr) {
			uint32_t timestamp = libinput_event_pointer_get_time(pt_event);
			wl_fixed_t x_pos = wl_fixed_from_int(breezy->window_mgmt.last_cursor_loc.x - focused_surf->renderable.render_bounds.x);
			wl_fixed_t y_pos = wl_fixed_from_int(breezy->window_mgmt.last_cursor_loc.y - focused_surf->renderable.render_bounds.y);
			struct wl_client *client = wl_resource_get_client(focused_surf->resource);
			struct bz_client *client_data = wl_client_get_user_data(client);
			struct bz_wl_seat *seat; bz_list_foreach(seat, client_data->seats) {
				struct wl_resource *pointer; bz_list_foreach(pointer, seat->pointers) {
					wl_pointer_send_motion(pointer, timestamp, x_pos, y_pos);
					if (wl_resource_get_version(pointer) >= WL_POINTER_FRAME_SINCE_VERSION) {
						wl_pointer_send_frame(pointer);
					}
				}
			}
		}
	}

	bz_graphics_schedule_render(breezy);
}

static void bz_input_process_pointer_button_event(
	struct bz_breezy *breezy,
	struct libinput_event_pointer *pt_event
) {
	bool is_pressed = libinput_event_pointer_get_button_state(pt_event) == LIBINPUT_BUTTON_STATE_PRESSED;
	struct bz_surface *focused_surf = breezy->window_mgmt.pointer_focus;
	if (focused_surf != nullptr) {
		// Send button events to all the focused surface's wl_pointers.
		struct wl_client *client = wl_resource_get_client(focused_surf->resource);
		struct bz_client *client_data = wl_client_get_user_data(client);

		uint32_t serial = wl_display_next_serial(client_data->breezy->wayland.display);
		uint32_t timestamp = libinput_event_pointer_get_time(pt_event);
		uint32_t button = libinput_event_pointer_get_button(pt_event);
		uint32_t state = is_pressed ? WL_POINTER_BUTTON_STATE_PRESSED : WL_POINTER_BUTTON_STATE_RELEASED;

		struct bz_wl_seat *seat; bz_list_foreach(seat, client_data->seats) {
			struct wl_resource *pointer; bz_list_foreach(pointer, seat->pointers) {
				wl_pointer_send_button(pointer, serial, timestamp, button, state);
				if (wl_resource_get_version(pointer) >= WL_POINTER_FRAME_SINCE_VERSION) {
					wl_pointer_send_frame(pointer);
				}
			}
		}
	} else {
		if (is_pressed && breezy->window_mgmt.resize_divider == nullptr) {
			// Since the pointer-focused surface is null, check if we're clicking on a divider
			struct bz_section *sect = bz_mgmt_get_leaf_at_coordinates(
				breezy->window_mgmt.current_space->root,
				breezy->window_mgmt.last_cursor_loc);
			if (sect != nullptr && sect->type == BZ_SECTION_DIVIDER) {
				breezy->window_mgmt.resize_divider = sect;
			}
		} else if (breezy->window_mgmt.resize_divider != nullptr) {
			bz_mgmt_free_section(breezy->window_mgmt.resize_divider, false);
			breezy->window_mgmt.resize_divider = nullptr;
		}
	}
}

static void bz_input_process_pointer_scroll_wheel_event(
	struct bz_breezy *breezy,
	struct libinput_event_pointer *pt_event
) {
	struct bz_surface *focused_surf = breezy->window_mgmt.pointer_focus;
	if (focused_surf == nullptr) {
		return;
	}
	struct wl_client *client = wl_resource_get_client(focused_surf->resource);
	struct bz_client *client_data = wl_client_get_user_data(client);

	bool sent_request = false;
	sent_request |= bz_input_process_wheel_for_axis(pt_event, LIBINPUT_POINTER_AXIS_SCROLL_HORIZONTAL, client_data);
	sent_request |= bz_input_process_wheel_for_axis(pt_event, LIBINPUT_POINTER_AXIS_SCROLL_VERTICAL, client_data);

	if (sent_request) {
		struct bz_wl_seat *seat; bz_list_foreach(seat, client_data->seats) {
			struct wl_resource *pointer; bz_list_foreach(pointer, seat->pointers) {
				if (wl_resource_get_version(pointer) >= WL_POINTER_AXIS_SOURCE_SINCE_VERSION) {
					wl_pointer_send_axis_source(pointer, WL_POINTER_AXIS_SOURCE_WHEEL);
				}
				if (wl_resource_get_version(pointer) >= WL_POINTER_FRAME_SINCE_VERSION) {
					wl_pointer_send_frame(pointer);
				}
			}
		}
	}
}

static bool bz_input_process_wheel_for_axis(
	struct libinput_event_pointer *pt_event,
	enum libinput_pointer_axis axis,
	struct bz_client *client_data
) {
	if (libinput_event_pointer_has_axis(pt_event, axis)) {
		uint32_t timestamp = libinput_event_pointer_get_time(pt_event);
		uint32_t wl_axis = axis == LIBINPUT_POINTER_AXIS_SCROLL_HORIZONTAL
			? WL_POINTER_AXIS_HORIZONTAL_SCROLL
			: WL_POINTER_AXIS_VERTICAL_SCROLL;
		wl_fixed_t h_scroll_value = wl_fixed_from_double(libinput_event_pointer_get_scroll_value(pt_event, axis));
		double h_scroll_value120 = libinput_event_pointer_get_scroll_value_v120(pt_event, axis);
		struct bz_wl_seat *seat; bz_list_foreach(seat, client_data->seats) {
			struct wl_resource *pointer; bz_list_foreach(pointer, seat->pointers) {
				wl_pointer_send_axis(pointer, timestamp, wl_axis, h_scroll_value);
				if (wl_resource_get_version(pointer) >= WL_POINTER_AXIS_VALUE120_SINCE_VERSION) {
					wl_pointer_send_axis_value120(pointer, wl_axis, h_scroll_value120);
				}
			}
		}
		return true;
	}
	return false;
}

static void bz_input_process_kb_event(
	struct bz_breezy *breezy,
	struct libinput_event_keyboard *kb_event
) {
	// Parse the libinput event
	enum libinput_key_state keystate = libinput_event_keyboard_get_key_state(kb_event);
	const uint32_t keycode = libinput_event_keyboard_get_key(kb_event);

	// Feed into xkbcommon
	const uint32_t xkb_keycode = keycode + 8; // xkb keycode is offset by 8 from evdev
	enum xkb_key_direction press_state = keystate ? XKB_KEY_DOWN : XKB_KEY_UP;
	enum xkb_state_component changes = xkb_state_update_key(breezy->input.xkb_state, xkb_keycode, press_state);
	const uint32_t xkb_keysym = xkb_state_key_get_one_sym(breezy->input.xkb_state, xkb_keycode);

	// Figure out our modifier keys
	const bool super_held = xkb_state_mod_name_is_active(breezy->input.xkb_state, XKB_MOD_NAME_LOGO,  XKB_STATE_MODS_EFFECTIVE);
	const bool shift_held = xkb_state_mod_name_is_active(breezy->input.xkb_state, XKB_MOD_NAME_SHIFT, XKB_STATE_MODS_EFFECTIVE);
	const bool ctrl_held  = xkb_state_mod_name_is_active(breezy->input.xkb_state, XKB_MOD_NAME_CTRL,  XKB_STATE_MODS_EFFECTIVE);
	const bool alt_held   = xkb_state_mod_name_is_active(breezy->input.xkb_state, XKB_MOD_NAME_ALT,   XKB_STATE_MODS_EFFECTIVE);

	// First, check for a VT switch. (The only hotkey that doesn't use "super".)
	const int target_vt = bz_input_check_vt_change(ctrl_held, alt_held, xkb_keysym);
	if (target_vt != -1) {
		bz_seat_change_vt(breezy, target_vt);
		return;
	}

	// Now handle all Breezy keycombos (ie, those with "super")
	if (super_held && press_state == XKB_KEY_DOWN) {
		switch (xkb_keysym) {

		// Quit Compositor
		case XKB_KEY_Escape:
			breezy->is_terminating = true;
			wl_display_terminate(breezy->wayland.display);
			return;

		// Start / Stop Applications
		case XKB_KEY_t:
			bz_input_spawn_child(breezy->wayland.socket_name, "foot");
			return;
		case XKB_KEY_q:
			bz_mgmt_close_active_window(&breezy->window_mgmt);
			return;

		// Move application and focus
		case XKB_KEY_Up: case XKB_KEY_k: case XKB_KEY_K:
			if (shift_held) {
				bz_input_move_active_window(breezy, BZ_UP);
			} else {
				bz_input_focus_relative_window(breezy, BZ_UP);
			}
			return;
		case XKB_KEY_Down: case XKB_KEY_j: case XKB_KEY_J:
			if (shift_held) {
				bz_input_move_active_window(breezy, BZ_DOWN);
			} else {
				bz_input_focus_relative_window(breezy, BZ_DOWN);
			}
			return;
		case XKB_KEY_Left: case XKB_KEY_h: case XKB_KEY_H:
			if (shift_held) {
				bz_input_move_active_window(breezy, BZ_LEFT);
			} else {
				bz_input_focus_relative_window(breezy, BZ_LEFT);
			}
			return;
		case XKB_KEY_Right: case XKB_KEY_l: case XKB_KEY_L:
			if (shift_held) {
				bz_input_move_active_window(breezy, BZ_RIGHT);
			} else {
				bz_input_focus_relative_window(breezy, BZ_RIGHT);
			}
			return;
		case XKB_KEY_i: case XKB_KEY_I:
			if (shift_held) {
				bz_input_move_window_to_workspace(breezy, BZ_IN);
			} else if (ctrl_held) {
				bz_input_reorder_workspace(breezy, BZ_IN);
			} else {
				bz_input_switch_workspace(breezy, BZ_IN);
			}
			return;
		case XKB_KEY_o: case XKB_KEY_O:
			if (shift_held) {
				bz_input_move_window_to_workspace(breezy, BZ_OUT);
			} else if (ctrl_held) {
				bz_input_reorder_workspace(breezy, BZ_OUT);
			} else {
				bz_input_switch_workspace(breezy, BZ_OUT);
			}
			return;

		default:
			break; // Does nothing, but shuts up clang-tidy
		}
	}

	// Any that weren't caught, send onwards to the active surface.
	struct xkb_state *xkbstate = breezy->input.xkb_state;
	struct bz_surface *active_surface = bz_mgmt_get_active_surface(&breezy->window_mgmt);
	if (active_surface != nullptr) {
		struct wl_client *client = wl_resource_get_client(active_surface->resource);
		struct bz_client *client_data = wl_client_get_user_data(client);
		struct bz_wl_seat *seat; bz_list_foreach(seat, client_data->seats) {
			struct wl_resource *keyboard; bz_list_foreach(keyboard, seat->keyboards) {
				wl_keyboard_send_key(
					keyboard,
					wl_display_next_serial(breezy->wayland.display),
					libinput_event_keyboard_get_time(kb_event),
					keycode,
					keystate ? WL_KEYBOARD_KEY_STATE_PRESSED : WL_KEYBOARD_KEY_STATE_RELEASED
				);
				if (changes & (XKB_STATE_MODS_EFFECTIVE | XKB_STATE_LAYOUT_EFFECTIVE)) {
					// A modifier changed, so re-send the full modifiers event.
					wl_keyboard_send_modifiers(
						keyboard,
						wl_display_next_serial(breezy->wayland.display),
						xkb_state_serialize_mods(xkbstate,   XKB_STATE_MODS_DEPRESSED),
						xkb_state_serialize_mods(xkbstate,   XKB_STATE_MODS_LATCHED),
						xkb_state_serialize_mods(xkbstate,   XKB_STATE_MODS_LOCKED),
						xkb_state_serialize_layout(xkbstate, XKB_STATE_LAYOUT_EFFECTIVE)
					);
				}
			}
		}
	}
}

static void bz_input_move_active_window(struct bz_breezy *breezy, enum bz_direction direction)
{
	// If there's just one (or zero) windows open, nothing to move.
	if (breezy->window_mgmt.current_space->root->type != BZ_SECTION_SPLIT) {
		return;
	}

	// Figure out the current toplevel
	struct bz_surface *active_surface = bz_mgmt_get_active_surface(&breezy->window_mgmt);
	struct bz_surface *active_toplevel = bz_get_root_surface(active_surface);
	if (active_toplevel == nullptr || active_toplevel->section == nullptr) {
		return;
	}

	// Figure out some relevant sections
	struct bz_section *active_section = active_toplevel->section;
	struct bz_split *parent_split = active_section->parent;
	bool is_parallel =
		((direction == BZ_UP   || direction == BZ_DOWN)  && active_section->parent->direction == BZ_SPLIT_DIR_COLUMN) ||
		((direction == BZ_LEFT || direction == BZ_RIGHT) && active_section->parent->direction == BZ_SPLIT_DIR_ROW);
	struct bz_section *sibling_moving_into = nullptr;
	if (is_parallel) {
		sibling_moving_into = (direction == BZ_UP || direction == BZ_LEFT)
			? bz_list_get_item_before(parent_split->sections, active_section)
			: bz_list_get_item_after(parent_split->sections, active_section);
	}

	// If moving into a SIBLING WINDOW, and there are only two windows, swap the two.
	if (parent_split->sections->length == 2 && sibling_moving_into != nullptr && sibling_moving_into->type == BZ_SECTION_WINDOW) {
		struct bz_section *first_item = bz_list_shift(active_section->parent->sections);
		bz_list_append(active_section->parent->sections, first_item);
		bz_mgmt_redistribute_section(&breezy->user_config, active_section->parent->section, active_section->parent->section->bounds);
		return;
	}

	// If moving into a SIBLING WINDOW, and there are many windows, convert the target into a split and join that split.
	if (parent_split->sections->length > 2 && sibling_moving_into != nullptr && sibling_moving_into->type == BZ_SECTION_WINDOW) {
		bz_mgmt_move_section(&breezy->user_config, sibling_moving_into, active_section, sibling_moving_into);
		return;
	}

	// If moving into a SIBLING SPLIT, join the split, leaving the parent.
	if (sibling_moving_into != nullptr && sibling_moving_into->type == BZ_SECTION_SPLIT) {
		struct bz_position ping_coord = bz_mgmt_get_coords_relative_to_active_window(breezy, direction);
		struct bz_section *insert_after = bz_mgmt_get_prior_section_in_split(sibling_moving_into->split, ping_coord);
		bz_mgmt_move_section(&breezy->user_config, sibling_moving_into, active_section, insert_after);
		return;
	}

	// If moving perpendicular to the current split, join the grandparent split either before (when up/left)
	//   or after (when down/right) the current parent.
	if (!is_parallel) {
		// Prep the grandparent. If the grandparent is null, then we must be at the root.
		if (parent_split->section->parent == nullptr) {
			if (bz_mgmt_convert_root_into_child_of_new_split(&breezy->window_mgmt) != 0) {
				bz_error(BZ_LOG_INPUT, "Failed to convert root into child when moving window.");
				return;
			}
		}
		struct bz_section *grandparent = parent_split->section->parent->section;
		struct bz_section *insert_after = parent_split->section;
		if (direction == BZ_UP || direction == BZ_LEFT) {
			insert_after = bz_list_get_item_before(grandparent->split->sections, parent_split->section);
		}
		bz_mgmt_move_section(&breezy->user_config, grandparent, active_section, insert_after);
		return;
	}

	// If moving parallel and OUT OF to the current split, join the great-grandparent split either
	//   before (when up/left) or after (when down/right) the current grandparent.
	if (is_parallel && sibling_moving_into == nullptr) {
		// If the grandparent doesn't exist, we don't move.
		if (parent_split->section->parent == nullptr) {
			return;
		}
		struct bz_section *grandparent = parent_split->section->parent->section;
		// If the GREAT-grandparent doesn't exist, we create it.
		if (grandparent->parent == nullptr) {
			if (bz_mgmt_convert_root_into_child_of_new_split(&breezy->window_mgmt) != 0) {
				bz_error(BZ_LOG_INPUT, "Failed to convert root into child when moving window.");
				return;
			}
		}
		struct bz_section *great_grandparent = grandparent->parent->section;
		struct bz_section *insert_after = grandparent;
		if (direction == BZ_UP || direction == BZ_LEFT) {
			insert_after = bz_list_get_item_before(great_grandparent->split->sections, grandparent);
		}
		bz_mgmt_move_section(&breezy->user_config, great_grandparent, active_section, insert_after);
		return;
	}
}

static void bz_input_focus_relative_window(struct bz_breezy *breezy, enum bz_direction direction)
{
	struct bz_position ping_coord = bz_mgmt_get_coords_relative_to_active_window(breezy, direction);
	struct bz_section *pinged_section = bz_mgmt_get_leaf_at_coordinates(
		breezy->window_mgmt.current_space->root,
		ping_coord
	);
	if (pinged_section != nullptr) {
		pinged_section = bz_mgmt_get_nearest_window(pinged_section, ping_coord);
		bz_mgmt_focus_window(breezy, pinged_section->window);
	}
}

static struct bz_workspace *bz_input_get_target_workspace(struct bz_breezy *breezy, enum bz_in_out direction, bool loop)
{
	struct bz_workspace *target = nullptr;
	struct bz_window_mgmt *mgmt = &breezy->window_mgmt;
	if (direction == BZ_IN) {
		if (mgmt->workspaces->head->data != mgmt->current_space) {
			target = bz_list_get_item_before(mgmt->workspaces, mgmt->current_space);
		} else if (loop) {
			target = mgmt->workspaces->tail->data;
		} else {
			target = bz_mgmt_create_workspace(breezy);
			bz_list_insert(mgmt->workspaces, target, nullptr);
		}
	} else if (direction == BZ_OUT) {
		if (mgmt->workspaces->tail->data != mgmt->current_space) {
			target = bz_list_get_item_after(mgmt->workspaces, mgmt->current_space);
		} else if (loop) {
			target = mgmt->workspaces->head->data;
		} else {
			target = bz_mgmt_create_workspace(breezy);
			bz_list_append(mgmt->workspaces, target);
		}
	}

	if (target == nullptr) {
		// This should never come up.
		bz_error(BZ_LOG_INPUT, "Failed to find workspace before/after the current one.");
		return nullptr;
	}

	return target;
}

static void bz_input_switch_workspace(struct bz_breezy *breezy, enum bz_in_out direction)
{
	struct bz_workspace *target = bz_input_get_target_workspace(breezy, direction, true);
	if (target == nullptr) {
		return; // This should never come up.
	}

	// Update the current workspace to the new one.
	breezy->window_mgmt.transitioning_space = breezy->window_mgmt.current_space;
	breezy->window_mgmt.transition_on_top = direction == BZ_IN;
	breezy->window_mgmt.current_space = target;
	bz_mgmt_update_window_focus(breezy);
	bz_graphics_schedule_render(breezy);

	// Animation out
	struct bz_workspace *out_space = breezy->window_mgmt.transitioning_space;
	struct bz_workspace *in_space = breezy->window_mgmt.current_space;
	if (direction == BZ_IN) {
		bz_mgmt_zoom_workspace(out_space, BZ_ANIM_SWITCH_WS, 1.0f, 1.4f, 200, 0, bz_ease_out_cubic_tween);
		bz_mgmt_fade_workspace(out_space, BZ_ANIM_SWITCH_WS, 1.0f, 0.0f, 200, 0, bz_linear_tween);
		bz_mgmt_zoom_workspace(in_space,  BZ_ANIM_SWITCH_WS, 0.6f, 1.0f, 200, 0, bz_ease_out_cubic_tween);
		bz_mgmt_fade_workspace(in_space,  BZ_ANIM_SWITCH_WS, 0.0f, 1.0f, 200, 0, bz_linear_tween);
	} else {
		bz_mgmt_zoom_workspace(out_space, BZ_ANIM_SWITCH_WS, 1.0f, 0.6f, 200, 0, bz_ease_out_cubic_tween);
		bz_mgmt_fade_workspace(out_space, BZ_ANIM_SWITCH_WS, 1.0f, 0.0f, 200, 0, bz_linear_tween);
		bz_mgmt_zoom_workspace(in_space,  BZ_ANIM_SWITCH_WS, 1.4f, 1.0f, 200, 0, bz_ease_out_cubic_tween);
		bz_mgmt_fade_workspace(in_space,  BZ_ANIM_SWITCH_WS, 0.0f, 1.0f, 200, 0, bz_linear_tween);
	}
}

static void bz_input_reorder_workspace_animation(
	struct bz_workspace *out_space,
	struct bz_workspace *in_space,
	enum bz_in_out direction,
	int32_t anim_id
) {
	// -- Time Sync Start --------------------------------------------------------------------------
	bz_animation_synchronize_start(0);

	// Transition out
	if (out_space != nullptr) {
		bz_mgmt_fade_workspace(out_space, anim_id, 0.0f, 1.0f, 150,   0, bz_linear_tween);
		bz_mgmt_fade_workspace(out_space, anim_id, 1.0f, 0.0f, 150, 150, bz_linear_tween);
		if (direction == BZ_IN) {
			bz_mgmt_zoom_workspace(out_space, anim_id, 0.9f, 1.2f, 300, 0, bz_linear_tween);
		} else {
			bz_mgmt_zoom_workspace(out_space, anim_id, 1.1f, 0.8f, 300, 0, bz_linear_tween);
		}
	}

	// Transition in
	if (direction == BZ_IN) {
		bz_mgmt_zoom_workspace(in_space, anim_id, 1.0f, 0.9f, 100,   0, bz_ease_in_sine_tween);
		bz_mgmt_zoom_workspace(in_space, anim_id, 0.9f, 1.0f, 200, 100, bz_ease_inout_back_tween);
	} else {
		bz_mgmt_zoom_workspace(in_space, anim_id, 1.0f, 1.1f, 100,   0, bz_ease_in_sine_tween);
		bz_mgmt_zoom_workspace(in_space, anim_id, 1.1f, 1.0f, 200, 100, bz_ease_inout_back_tween);
	}

	bz_animation_synchronize_end();
	// -- Time Sync End ----------------------------------------------------------------------------
}

static void bz_input_reorder_workspace(struct bz_breezy *breezy, enum bz_in_out direction)
{
	struct bz_workspace *target = bz_input_get_target_workspace(breezy, direction, false);
	if (target == nullptr) {
		return; // This should never come up.
	}

	// Swap the order of these two items
	struct bz_window_mgmt *mgmt = &breezy->window_mgmt;
	breezy->window_mgmt.transitioning_space = target;
	breezy->window_mgmt.transition_on_top = direction == BZ_IN;
	int status = bz_list_swap_items(mgmt->workspaces, mgmt->current_space, target);
	if (status != 0) {
		bz_error(BZ_LOG_INPUT, "Failed to swap workspaces.");
		return;
	}

	bz_mgmt_normalize_workspaces(breezy);
	bz_graphics_schedule_render(breezy);

	// Transition the workspaces
	struct bz_workspace *out_space = breezy->window_mgmt.transitioning_space;
	struct bz_workspace *in_space = breezy->window_mgmt.current_space;
	bz_input_reorder_workspace_animation(out_space, in_space, direction, BZ_ANIM_REORDER_WS);
}

static void bz_input_move_window_to_workspace(struct bz_breezy *breezy, enum bz_in_out direction)
{
	// Look up our source workspace/window/section.
	struct bz_workspace *source = breezy->window_mgmt.current_space;
	struct bz_surface *source_surface = bz_mgmt_get_active_surface(&breezy->window_mgmt);
	source_surface = bz_get_root_surface(source_surface); // Ensure we have a toplevel.
	if (source_surface == nullptr || source_surface->role != BZ_SURF_ROLE_XDG_TOPLEVEL) {
		bz_error(BZ_LOG_INPUT, "Failed to move window between workspaces: No source surface.");
		return;
	}
	struct bz_section *source_section = source_surface->section;
	if (source_section == nullptr) {
		bz_error(BZ_LOG_INPUT, "Failed to move window between workspaces: No source section.");
		return;
	}
	struct bz_position centerpoint = {
		.x = source_section->bounds.x + source_section->bounds.w/2,
		.y = source_section->bounds.y + source_section->bounds.h/2
	};

	// Look up our target workspace/section
	struct bz_workspace *target = bz_input_get_target_workspace(breezy, direction, false);
	if (target == nullptr) { return; } // This should never come up.
	struct bz_section *target_section = bz_mgmt_get_leaf_at_coordinates(target->root, centerpoint);
	target_section = target_section == nullptr
		? target->root
		: bz_mgmt_get_nearest_window(target_section, centerpoint);
	if (target_section == nullptr) { // Can happen if there are no windows in target section
		target_section = target->root;
	}

	// Move the window
	bz_mgmt_move_section_across_workspaces(&breezy->user_config, source, source_section, target, target_section);

	// Update our workspaces
	breezy->window_mgmt.transitioning_space = breezy->window_mgmt.current_space;
	breezy->window_mgmt.transition_on_top = direction == BZ_IN;
	breezy->window_mgmt.current_space = target;
	bz_mgmt_normalize_workspaces(breezy);
	bz_graphics_schedule_render(breezy);

	// Transition the workspaces
	struct bz_workspace *out_space = breezy->window_mgmt.transitioning_space;
	struct bz_workspace *in_space = breezy->window_mgmt.current_space;
	bz_input_reorder_workspace_animation(out_space, in_space, direction, BZ_ANIM_MOVE_WINDOW_WS);

	// Remove the transition from the active/source window, including its subsurfaces and popups.
	struct bz_surface *inner; bz_list_foreach(inner, source_surface->active_state->surface_stack) {
		bz_mgmt_remove_animation_by_id(inner, BZ_ANIM_MOVE_WINDOW_WS);
	}
	struct bz_xdg_popup *popup; bz_list_foreach(popup, source_surface->popups) {
		struct bz_surface *pu_inner; bz_list_foreach(pu_inner, popup->wlsurface->active_state->surface_stack) {
			bz_mgmt_remove_animation_by_id(pu_inner, BZ_ANIM_MOVE_WINDOW_WS);
		}
	}
}

/**
 * Checks if the user is attempting to change VTs using Ctrl+Alt+F1-12. Returns the VT number the
 * user is trying to switch to, or -1 if an attempt is not being made.
 */
static int bz_input_check_vt_change(const bool ctrl_held, const bool alt_held, const uint32_t keysym)
{
	if (!ctrl_held || !alt_held) {
		return -1;
	}

	switch (keysym) {
	case XKB_KEY_F1:  case XKB_KEY_XF86Fn_F1:  case XKB_KEY_XF86Switch_VT_1:  return 1;
	case XKB_KEY_F2:  case XKB_KEY_XF86Fn_F2:  case XKB_KEY_XF86Switch_VT_2:  return 2;
	case XKB_KEY_F3:  case XKB_KEY_XF86Fn_F3:  case XKB_KEY_XF86Switch_VT_3:  return 3;
	case XKB_KEY_F4:  case XKB_KEY_XF86Fn_F4:  case XKB_KEY_XF86Switch_VT_4:  return 4;
	case XKB_KEY_F5:  case XKB_KEY_XF86Fn_F5:  case XKB_KEY_XF86Switch_VT_5:  return 5;
	case XKB_KEY_F6:  case XKB_KEY_XF86Fn_F6:  case XKB_KEY_XF86Switch_VT_6:  return 6;
	case XKB_KEY_F7:  case XKB_KEY_XF86Fn_F7:  case XKB_KEY_XF86Switch_VT_7:  return 7;
	case XKB_KEY_F8:  case XKB_KEY_XF86Fn_F8:  case XKB_KEY_XF86Switch_VT_8:  return 8;
	case XKB_KEY_F9:  case XKB_KEY_XF86Fn_F9:  case XKB_KEY_XF86Switch_VT_9:  return 9;
	case XKB_KEY_F10: case XKB_KEY_XF86Fn_F10: case XKB_KEY_XF86Switch_VT_10: return 10;
	case XKB_KEY_F11: case XKB_KEY_XF86Fn_F11: case XKB_KEY_XF86Switch_VT_11: return 11;
	case XKB_KEY_F12: case XKB_KEY_XF86Fn_F12: case XKB_KEY_XF86Switch_VT_12: return 12;
	default: return -1;
	}
}

/**
 * Forks the current process, and runs the provided program_path in its place. The socket_name is
 * provided to the WAYLAND_DISPLAY environment variable.
 */
static void bz_input_spawn_child(const char *socket_name, const char *program_path)
{
	const pid_t pid = fork();
	if (pid == -1) {
		bz_error(BZ_LOG_INPUT, "Failed to fork the child process.");
		return;
	}

	// -- Child Process --
	if (pid == 0) {
		// Unblock all signals
		sigset_t set;
		sigfillset(&set);
		sigprocmask(SIG_UNBLOCK, &set, nullptr);

		// Launch the program
		setenv("WAYLAND_DISPLAY", socket_name, 1);
		const char *prog_name = basename((char *)program_path);
		if (prog_name) {
			execlp(program_path, prog_name, nullptr);
		}

		// This is unreachable when everything goes correctly
		_exit(1);
	}

	// -- Parent Process --
	// Nothing to do!
}


// =================================================================================================
//  Exposed API
// -------------------------------------------------------------------------------------------------

int bz_input_initialize(struct bz_breezy *breezy) {
	// Initialize udev
	breezy->input.udev = udev_new();
	if (!breezy->input.udev) {
		bz_error(BZ_LOG_INPUT, "Failed to create udev context.");
		return -1;
	}

	// Create libinput context
	breezy->input.libinput = libinput_udev_create_context(
		&bz_libinput_interface,
		breezy,
		breezy->input.udev
	);
	if (!breezy->input.libinput) {
		bz_error(BZ_LOG_INPUT, "Failed to create libinput context.");
		return -2;
	}

	// Assign the libinput seat
	const char *seat_name = bz_seat_name(breezy);
	if (libinput_udev_assign_seat(breezy->input.libinput, seat_name) != 0) {
		bz_error(BZ_LOG_INPUT, "Failed to assign libinput seat.");
		return -3;
	}

	// Initialize the xkbcommon context
	breezy->input.xkb_context = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
	if (!breezy->input.xkb_context) {
		bz_error(BZ_LOG_INPUT, "Failed to initialize xkbcommon context.");
		return -4;
	}

	// Create the xkbcommon keymap
	breezy->input.xkb_keymap = xkb_keymap_new_from_names(
		breezy->input.xkb_context,
		nullptr,
		XKB_KEYMAP_COMPILE_NO_FLAGS
	);
	if (!breezy->input.xkb_keymap) {
		bz_error(BZ_LOG_INPUT, "Failed to create xkbcommon keymap.");
		return -5;
	}

	// Create the xkbcommon state
	breezy->input.xkb_state = xkb_state_new(breezy->input.xkb_keymap);
	if (!breezy->input.xkb_state) {
		bz_error(BZ_LOG_INPUT, "Failed to create xkbcommon state.");
		return -6;
	}

	breezy->input.fd = libinput_get_fd(breezy->input.libinput);

	bz_info(BZ_LOG_INPUT, "Successfully initialized our input system.");
	return 0;
}

void bz_input_cleanup(struct bz_breezy *breezy) {
	if (breezy->input.xkb_state) {
		xkb_state_unref(breezy->input.xkb_state);
		breezy->input.xkb_state = nullptr;
	}
	if (breezy->input.xkb_keymap) {
		xkb_keymap_unref(breezy->input.xkb_keymap);
		breezy->input.xkb_keymap = nullptr;
	}
	if (breezy->input.xkb_context) {
		xkb_context_unref(breezy->input.xkb_context);
		breezy->input.xkb_context = nullptr;
	}
	if (breezy->input.libinput) {
		libinput_unref(breezy->input.libinput);
		breezy->input.libinput = nullptr;
	}
	if (breezy->input.udev) {
		udev_unref(breezy->input.udev);
		breezy->input.udev = nullptr;
	}
	if (breezy->input.device_lookup != nullptr) {
		bz_list_free(breezy->input.device_lookup, free);
		breezy->input.device_lookup = nullptr;
	}
}

int bz_input_activate(struct bz_breezy *breezy)
{
	if (breezy->input.libinput != nullptr) {
		return libinput_resume(breezy->input.libinput);
	}
	return 0;
}

void bz_input_deactivate(struct bz_breezy *breezy)
{
	if (breezy->input.libinput != nullptr) {
		libinput_suspend(breezy->input.libinput);
	}
}

int bz_input_process_events(int /*fd*/, uint32_t /*mask*/, void *data)
{
	struct bz_breezy *breezy = data;
	if (libinput_dispatch(breezy->input.libinput) != 0) {
		bz_error(BZ_LOG_INPUT, "Failed to dispatch libinput: %s.", strerror(errno));
		return 0;
	}

	struct libinput_event *event;
	while ((event = libinput_get_event(breezy->input.libinput)) != nullptr) {
		if (libinput_event_get_type(event) == LIBINPUT_EVENT_POINTER_MOTION) {
			bz_input_process_pointer_motion_event(breezy, libinput_event_get_pointer_event(event));
		} else if (libinput_event_get_type(event) == LIBINPUT_EVENT_POINTER_BUTTON) {
			bz_input_process_pointer_button_event(breezy, libinput_event_get_pointer_event(event));
		} else if (libinput_event_get_type(event) == LIBINPUT_EVENT_KEYBOARD_KEY) {
			bz_input_process_kb_event(breezy, libinput_event_get_keyboard_event(event));
		} else if (libinput_event_get_type(event) == LIBINPUT_EVENT_POINTER_SCROLL_WHEEL) {
			bz_input_process_pointer_scroll_wheel_event(breezy, libinput_event_get_pointer_event(event));
		} else if (libinput_event_get_type(event) == LIBINPUT_EVENT_POINTER_SCROLL_FINGER) {
			bz_warn(BZ_LOG_INPUT, "Scroll finger being ignored"); // TODO
		} else if (libinput_event_get_type(event) == LIBINPUT_EVENT_POINTER_SCROLL_CONTINUOUS) {
			bz_warn(BZ_LOG_INPUT, "Scroll continuous being ignored"); // TODO
		} else if (libinput_event_get_type(event) == LIBINPUT_EVENT_DEVICE_ADDED) {
			bz_input_process_hotplug_event(breezy, libinput_event_get_device(event), 1);
		} else if (libinput_event_get_type(event) == LIBINPUT_EVENT_DEVICE_REMOVED) {
			bz_input_process_hotplug_event(breezy, libinput_event_get_device(event), 0);
		}
		libinput_event_destroy(event);
	}

	return 0;
}
