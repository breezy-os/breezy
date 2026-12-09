
#include <stdlib.h>

#include "breezy/bz_wayland.h"
#include "breezy/bz_window_management.h"
#include "breezy/bz_wl_devices.h"
#include "breezy/bz_wl_display.h"
#include "breezy/bz_wp_viewporter.h"
#include "breezy/bz_wp_fractional_scale.h"
#include "breezy/bz_xdg_shell.h"
#include "breezy/bz_list.h"


// =================================================================================================
//  File Variables / Declarations
// -------------------------------------------------------------------------------------------------

// -- bz_breezy --
struct bz_breezy *bz_create_breezy_data(void);
void bz_free_breezy_data(struct bz_breezy *data);

// -- bz_active_output --
struct bz_active_output *bz_create_active_output_data(struct bz_output *output);
void bz_free_active_output_data(struct bz_active_output *data);

// -- bz_workspace --
struct bz_workspace *bz_create_workspace_data(void);
void bz_free_workspace_data(struct bz_workspace *data);

// -- bz_client --
struct bz_client *bz_create_client_data(void);
void bz_free_client_data(struct bz_client *data);

// -- bz_region --
struct bz_region *bz_create_region_data(void);
void bz_free_region_data(struct bz_region *data);

// -- bz_surface --
struct bz_surface *bz_create_surface_data(void);
void bz_free_surface_data(struct bz_surface *data);

// -- bz_subsurface --
struct bz_subsurface *bz_create_subsurface_data(void);
void bz_free_subsurface_data(struct bz_subsurface *data);

// -- bz_content_update --
struct bz_content_update *bz_create_content_update_data(void);
void bz_free_content_update_data(struct bz_content_update *data);

// -- bz_wl_seat --
struct bz_wl_seat *bz_create_seat_data(void);
void bz_free_seat_data(struct bz_wl_seat *data);

// -- bz_data_device --
struct bz_data_device *bz_create_data_device_data(void);
void bz_free_data_device_data(struct bz_data_device *data);

// -- bz_wp_viewport --
struct bz_wp_viewport *bz_create_wp_viewport_data(void);
void bz_free_wp_viewport_data(struct bz_wp_viewport *data);

// -- bz_wp_fractional_scale --
struct bz_wp_fractional_scale *bz_create_wp_fractional_scale_data(void);
void bz_free_wp_fractional_scale_data(struct bz_wp_fractional_scale *data);

// -- bz_xdg_surface --
struct bz_xdg_surface *bz_create_xdg_surface_data();
void bz_free_xdg_surface_data(struct bz_xdg_surface *data);

// -- bz_xdg_toplevel --
struct bz_xdg_toplevel *bz_create_xdg_toplevel_data();
void bz_free_xdg_toplevel_data(struct bz_xdg_toplevel *data);

// -- bz_xdg_popup --
struct bz_xdg_popup *bz_create_xdg_popup_data();
void bz_free_xdg_popup_data(struct bz_xdg_popup *data);

// -- bz_xdg_positioner --
struct bz_xdg_positioner *bz_create_xdg_positioner_data();
void bz_free_xdg_positioner_data(struct bz_xdg_positioner *data);

// -- bz_xdg_surface_configure --
struct bz_xdg_surface_configure *bz_create_xdg_surface_configure(uint32_t serial);
void bz_free_xdg_surface_configure(struct bz_xdg_surface_configure *data);


// =================================================================================================
//  bz_breezy
// -------------------------------------------------------------------------------------------------

struct bz_breezy *bz_create_breezy_data(void)
{
	struct bz_breezy *data = calloc(1, sizeof(*data));

	data->wayland.clients = bz_list_create();

	data->drm.current_output = calloc(1, sizeof(*data->drm.current_output));
	data->drm.current_output->output_bounds.w = 1920;
	data->drm.current_output->output_bounds.h = 1080;

	data->window_mgmt.active_outputs = bz_list_create();
	bz_list_append(data->window_mgmt.active_outputs, bz_create_active_output_data(data->drm.current_output));

	return data;
}

void bz_free_breezy_data(struct bz_breezy *data)
{
	if (data) {
		if (data->window_mgmt.active_outputs != nullptr) {
			struct bz_active_output *output; bz_list_foreach(output, data->window_mgmt.active_outputs) {
				bz_free_active_output_data(output);
			}
			bz_list_free(data->window_mgmt.active_outputs, nullptr);
		}
		if (data->wayland.clients != nullptr) {
			bz_list_free(data->wayland.clients, nullptr);
		}
		if (data->drm.current_output != nullptr) {
			free(data->drm.current_output);
		}
		free(data);
	}
}


// =================================================================================================
//  bz_active_output
// -------------------------------------------------------------------------------------------------

struct bz_active_output *bz_create_active_output_data(struct bz_output *output)
{
	struct bz_active_output *data = calloc(1, sizeof(*data));

	data->output = output;
	data->workspaces = bz_list_create();
	bz_list_append(data->workspaces, bz_create_workspace_data());
	data->current_space = data->workspaces->head->data;

	return data;
}

void bz_free_active_output_data(struct bz_active_output *data)
{
	if (data) {
		if (data->workspaces != nullptr) {
			struct bz_workspace *space; bz_list_foreach(space, data->workspaces) {
				bz_free_workspace_data(space);
			}
			bz_list_free(data->workspaces, nullptr);
		}
		free(data);
	}
}


// =================================================================================================
//  bz_workspace
// -------------------------------------------------------------------------------------------------

struct bz_workspace *bz_create_workspace_data(void)
{
	struct bz_workspace *space = calloc(1, sizeof(*space));

	space->activable_surfaces = bz_list_create();

	return space;
}

void bz_free_workspace_data(struct bz_workspace *data)
{
	if (data->activable_surfaces != nullptr) {
		bz_list_free(data->activable_surfaces, nullptr);
	}
	free(data);
}


// =================================================================================================
//  bz_client
// -------------------------------------------------------------------------------------------------

struct bz_client *bz_create_client_data(void)
{
	struct bz_client *data = calloc(1, sizeof(*data));

	data->breezy = bz_create_breezy_data();
	data->seats = bz_list_create();

	return data;
}

void bz_free_client_data(struct bz_client *data)
{
	if (data) {
		if (data->breezy != nullptr) { bz_free_breezy_data(data->breezy); }
		if (data->seats != nullptr)  { bz_list_free(data->seats, nullptr); }
		free(data);
	}
}


// =================================================================================================
//  bz_region
// -------------------------------------------------------------------------------------------------

struct bz_region *bz_create_region_data(void)
{
	struct bz_region *data = calloc(1, sizeof(*data));

	data->mutations = bz_list_create();

	return data;
}

void bz_free_region_data(struct bz_region *data)
{
	if (data) {
		if (data->mutations) {
			bz_list_free(data->mutations, free);
		}
		free(data);
	}
}


// =================================================================================================
//  bz_surface
// -------------------------------------------------------------------------------------------------

struct bz_surface *bz_create_surface_data(void)
{
	struct bz_surface *data = calloc(1, sizeof(*data));

	data->role = BZ_SURF_ROLE_NONE;

	data->pending_state = calloc(1, sizeof(*data->pending_state));
	data->pending_state->frame_callbacks = bz_list_create();
	data->pending_state->surface_stack = bz_list_create();
	data->pending_state->surface_damage = bz_list_create();
	data->pending_state->buffer_damage = bz_list_create();
	data->pending_state->subsurface_states = bz_list_create();
	data->pending_state->buffer_destroy_listener.notify = nullptr;
	wl_list_init(&data->pending_state->buffer_destroy_listener.link);
	data->pending_state->scale = 1;

	data->content_updates = bz_list_create();

	data->active_state  = calloc(1, sizeof(*data->active_state));
	data->active_state->frame_callbacks = bz_list_create();
	data->active_state->surface_stack = bz_list_create();
	data->active_state->surface_damage = bz_list_create();
	data->active_state->buffer_damage = bz_list_create();
	data->active_state->subsurface_states = bz_list_create();
	data->active_state->scale = 1;

	bz_list_insert(data->pending_state->surface_stack, data, nullptr);
	bz_list_insert(data->active_state->surface_stack, data, nullptr);

	data->popups = bz_list_create();

	return data;
}

void bz_free_surface_data(struct bz_surface *data)
{
	if (data) {
		if (data->pending_state) {
			bz_list_free(data->pending_state->frame_callbacks, nullptr);
			bz_list_free(data->pending_state->surface_stack, nullptr);
			bz_list_free(data->pending_state->surface_damage, free);
			bz_list_free(data->pending_state->buffer_damage, free);
			bz_list_free(data->pending_state->opaque_region, free);
			bz_list_free(data->pending_state->input_region, free);
			bz_list_free(data->pending_state->subsurface_states, free);
			if (data->pending_state->vp_source) { free(data->pending_state->vp_source); }
			if (data->pending_state->vp_dest)   { free(data->pending_state->vp_dest); }
			if (data->pending_state->max_size)        { free(data->pending_state->max_size); }
			if (data->pending_state->min_size)        { free(data->pending_state->min_size); }
			if (data->pending_state->window_geometry) { free(data->pending_state->window_geometry); }
			if (data->pending_state->buffer_destroy_listener.notify != nullptr) {
				wl_list_remove(&data->pending_state->buffer_destroy_listener.link);
			}
			free(data->pending_state);
		}
		if (data->active_state) {
			bz_list_free(data->active_state->frame_callbacks, nullptr);
			bz_list_free(data->active_state->surface_stack, nullptr);
			bz_list_free(data->active_state->surface_damage, free);
			bz_list_free(data->active_state->buffer_damage, free);
			bz_list_free(data->active_state->opaque_region, free);
			bz_list_free(data->active_state->input_region, free);
			bz_list_free(data->active_state->subsurface_states, free);
			if (data->active_state->vp_source) { free(data->active_state->vp_source); }
			if (data->active_state->vp_dest)   { free(data->active_state->vp_dest); }
			if (data->active_state->max_size)        { free(data->active_state->max_size); }
			if (data->active_state->min_size)        { free(data->active_state->min_size); }
			if (data->active_state->window_geometry) { free(data->active_state->window_geometry); }
			if (data->active_state->buffer_destroy_listener.notify != nullptr) {
				wl_list_remove(&data->active_state->buffer_destroy_listener.link);
			}
			free(data->active_state);
		}
		if (data->content_updates) {
			bz_list_free(data->content_updates, nullptr);
		}
		if (data->transformations) {
			bz_list_free(data->transformations, nullptr);
		}
		if (data->popups) {
			bz_list_free(data->popups, nullptr);
		}
		free(data);
	}
}


// =================================================================================================
//  bz_subsurface
// -------------------------------------------------------------------------------------------------

struct bz_subsurface *bz_create_subsurface_data(void)
{
	struct bz_subsurface *data = calloc(1, sizeof(*data));

	data->is_sync = true; // This is the default in our code.

	return data;
}

void bz_free_subsurface_data(struct bz_subsurface *data)
{
	if (data != nullptr) {
		free(data);
	}
}


// =================================================================================================
//  bz_content_update
// -------------------------------------------------------------------------------------------------

struct bz_content_update *bz_create_content_update_data(void)
{
	struct bz_content_update *data = calloc(1, sizeof(*data));

	data->is_sync = false;
	data->dependencies = bz_list_create();

	return data;
}

void bz_free_content_update_data(struct bz_content_update *data)
{
	if (data != nullptr) {
		if (data->dependencies != nullptr) {
			bz_list_free(data->dependencies, nullptr);
		}
		free(data);
	}
}


// =================================================================================================
//  bz_seat
// -------------------------------------------------------------------------------------------------

struct bz_wl_seat *bz_create_seat_data(void)
{
	struct bz_wl_seat *data = calloc(1, sizeof(*data));

	data->keyboards = bz_list_create();
	data->pointers = bz_list_create();
	data->data_devices = bz_list_create();

	return data;
}

void bz_free_seat_data(struct bz_wl_seat *data)
{
	if (data) {
		if (data->keyboards) {
			bz_list_free(data->keyboards, nullptr);
		}
		if (data->pointers) {
			bz_list_free(data->pointers, nullptr);
		}
		if (data->data_devices) {
			bz_list_free(data->data_devices, nullptr);
		}
		free(data);
	}
}


// =================================================================================================
//  bz_data_device
// -------------------------------------------------------------------------------------------------

struct bz_data_device *bz_create_data_device_data(void)
{
	struct bz_data_device *data = calloc(1, sizeof(*data));
	return data;
}

void bz_free_data_device_data(struct bz_data_device *data)
{
	if (data) {
		free(data);
	}
}


// =================================================================================================
//  bz_wp_viewport
// -------------------------------------------------------------------------------------------------

struct bz_wp_viewport *bz_create_wp_viewport_data(void)
{
	struct bz_wp_viewport *data = calloc(1, sizeof(*data));
	return data;
}

void bz_free_wp_viewport_data(struct bz_wp_viewport *data)
{
	if (data) {
		free(data);
	}
}


// =================================================================================================
//  bz_wp_fractional_scale
// -------------------------------------------------------------------------------------------------

struct bz_wp_fractional_scale *bz_create_wp_fractional_scale_data(void)
{
	struct bz_wp_fractional_scale *data = calloc(1, sizeof(*data));
	return data;
}

void bz_free_wp_fractional_scale_data(struct bz_wp_fractional_scale *data)
{
	if (data) {
		free(data);
	}
}


// =================================================================================================
//  bz_xdg_surface
// -------------------------------------------------------------------------------------------------

struct bz_xdg_surface *bz_create_xdg_surface_data()
{
	struct bz_xdg_surface *data = calloc(1, sizeof(*data));

	struct bz_surface *surf_data = bz_create_surface_data();
	data->wlsurface = surf_data;
	data->pending_configures = bz_list_create();

	return data;
}

void bz_free_xdg_surface_data(struct bz_xdg_surface *data)
{
	if (data) {
		if (data->wlsurface) {
			bz_free_surface_data(data->wlsurface);
		}
		if (data->last_acked_configure) {
			bz_free_xdg_surface_configure(data->last_acked_configure);
		}
		if (data->pending_configures) {
			bz_list_free(data->pending_configures, free);
		}
		free(data);
	}
}


// =================================================================================================
//  bz_xdg_toplevel
// -------------------------------------------------------------------------------------------------

struct bz_xdg_toplevel *bz_create_xdg_toplevel_data()
{
	struct bz_xdg_toplevel *data = calloc(1, sizeof(*data));

	return data;
}

void bz_free_xdg_toplevel_data(struct bz_xdg_toplevel *data)
{
	if (data) {
		free(data);
	}
}


// =================================================================================================
//  bz_xdg_popup
// -------------------------------------------------------------------------------------------------

struct bz_xdg_popup *bz_create_xdg_popup_data()
{
	struct bz_xdg_popup *data = calloc(1, sizeof(*data));

	return data;
}

void bz_free_xdg_popup_data(struct bz_xdg_popup *data)
{
	if (data) {
		if (data->positioner) { bz_free_xdg_positioner_data(data->positioner); }
		free(data);
	}
}


// =================================================================================================
//  bz_xdg_positioner
// -------------------------------------------------------------------------------------------------

struct bz_xdg_positioner *bz_create_xdg_positioner_data()
{
	struct bz_xdg_positioner *data = calloc(1, sizeof(*data));

	return data;
}

void bz_free_xdg_positioner_data(struct bz_xdg_positioner *data)
{
	if (data) {
		if (data->size)        { free(data->size); }
		if (data->anchor_rect) { free(data->anchor_rect); }
		if (data->offset)      { free(data->offset); }
		free(data);
	}
}


// =================================================================================================
//  bz_xdg_surface_configure
// -------------------------------------------------------------------------------------------------

struct bz_xdg_surface_configure *bz_create_xdg_surface_configure(uint32_t serial)
{
	struct bz_xdg_surface_configure *data = calloc(1, sizeof(*data));

	data->serial = serial;

	return data;
}

void bz_free_xdg_surface_configure(struct bz_xdg_surface_configure *data)
{
	if (data) {
		free(data);
	}
}
