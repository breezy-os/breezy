
#include "breezy/bz_wl_display.h"

#include <fractional-scale-v1-server-protocol.h>
#include <stdint.h>
#include <stdlib.h>

#include <wayland-server.h>
#include <xdg-shell-server-protocol.h>
#include <viewporter-server-protocol.h>

#include "breezy/bz_animation.h"
#include "breezy/bz_graphics.h"
#include "breezy/bz_list.h"
#include "breezy/bz_logger.h"
#include "breezy/bz_math.h"
#include "breezy/bz_wayland.h"
#include "breezy/bz_window_management.h"
#include "breezy/bz_wl_devices.h"
#include "breezy/bz_xdg_shell.h"
#include "breezy/bz_wp_viewporter.h"
#include "breezy/bz_wp_fractional_scale.h"
#include "breezy/bz_xdg_decoration.h"


// =================================================================================================
//  File Variables / Declarations
// -------------------------------------------------------------------------------------------------

// -- wl_compositor --

const struct wl_compositor_interface bz_compositor_implementation;
static void bz_compositor_create_surface(struct wl_client *client, struct wl_resource *resource, uint32_t id);
static void bz_compositor_create_region(struct wl_client *client, struct wl_resource *resource, uint32_t id);
// Helpers
static struct bz_surface_state *bz_init_surface_state(void);
static void bz_free_surface_state(struct bz_surface_state *state);
static void bz_on_buffer_destroy(struct wl_listener *listener, void *data);

// -- wl_subcompositor --

const struct wl_subcompositor_interface bz_subcompositor_implementation;
static void bz_subcompositor_destroy(struct wl_client *client, struct wl_resource *resource);
static void bz_subcompositor_get_subsurface(struct wl_client *client, struct wl_resource *resource, uint32_t id, struct wl_resource *surface, struct wl_resource *parent);
// Helpers
static bool bz_surface_stack_contains_surface(struct bz_surface *source, struct bz_surface *target);

// -- wl_region --

void bz_region_dtor(struct wl_resource *data);
const struct wl_region_interface bz_region_implementation;
static void bz_region_destroy(struct wl_client *client, struct wl_resource *resource);
static void bz_region_add(struct wl_client *client, struct wl_resource *resource, int32_t x, int32_t y, int32_t width, int32_t height);
static void bz_region_subtract(struct wl_client *client, struct wl_resource *resource, int32_t x, int32_t y, int32_t width, int32_t height);
// Helpers
static void bz_region_append_mutation(struct wl_client *client, struct bz_region *region_data, enum bz_region_op operation, int32_t x, int32_t y, int32_t width, int32_t height);
bool bz_region_contain_point(struct bz_rect *bounds, struct bz_list *mutations, struct bz_position *point);

// -- wl_surface --

void bz_surface_dtor(struct wl_resource *data);
const struct wl_surface_interface bz_surface_implementation;
static void bz_surface_destroy(struct wl_client *client, struct wl_resource *resource);
static void bz_surface_attach(struct wl_client *client, struct wl_resource *resource, struct wl_resource *buffer, int32_t x, int32_t y);
static void bz_surface_damage(struct wl_client *client, struct wl_resource *resource, int32_t x, int32_t y, int32_t width, int32_t height);
static void bz_surface_frame(struct wl_client *client, struct wl_resource *resource, uint32_t callback);
static void bz_surface_set_opaque_region(struct wl_client *client, struct wl_resource *resource, struct wl_resource *region);
static void bz_surface_set_input_region(struct wl_client *client, struct wl_resource *resource, struct wl_resource *region);
static void bz_surface_commit(struct wl_client *client, struct wl_resource *resource);
static void bz_surface_set_buffer_transform(struct wl_client *client, struct wl_resource *resource, int32_t transform);
static void bz_surface_set_buffer_scale(struct wl_client *client, struct wl_resource *resource, int32_t scale);
static void bz_surface_damage_buffer(struct wl_client *client, struct wl_resource *resource, int32_t x, int32_t y, int32_t width, int32_t height);
static void bz_surface_offset(struct wl_client *client, struct wl_resource *resource, int32_t x, int32_t y);
// Helpers
void bz_recompute_physical_position(struct bz_surface *surface, uint64_t timestamp);
struct bz_surface *bz_get_root_surface(struct bz_surface *surface);
static void bz_write_surface_texture(struct bz_surface *surface_data, bool full_redraw);
static void bz_apply_buffer_damage(uint32_t *shm_data, int32_t buff_w, int32_t buff_h, struct bz_list *damage);
static bool bz_is_effectively_sync(struct bz_surface *surface_data);
static struct bz_surface_state *bz_promote_pending_to_content_update(struct bz_surface_state *pending_state);
static void bz_walk_content_update_queue(struct bz_content_update *cu);
static bool bz_is_content_update_satisfied(struct bz_content_update *cu);
static struct bz_list *bz_apply_content_update(struct bz_content_update *cu);
static void bz_apply_subsurface_cu_state(struct bz_list *subsurface_states);
static void bz_free_content_update(struct bz_content_update *content_update);
static void *bz_clone_region_mutation(void *input);
static void bz_sever_child_from_parent(struct bz_surface *child);

// -- wl_subsurface --

void bz_subsurface_dtor(struct wl_resource *subsurface);
const struct wl_subsurface_interface bz_subsurface_implementation;
static void bz_subsurface_destroy(struct wl_client *client, struct wl_resource *resource);
static void bz_subsurface_set_position(struct wl_client *client, struct wl_resource *resource, int32_t x, int32_t y);
static void bz_subsurface_place_above(struct wl_client *client, struct wl_resource *resource, struct wl_resource *sibling);
static void bz_subsurface_place_below(struct wl_client *client, struct wl_resource *resource, struct wl_resource *sibling);
static void bz_subsurface_set_sync(struct wl_client *client, struct wl_resource *resource);
static void bz_subsurface_set_desync(struct wl_client *client, struct wl_resource *resource);
// Helpers
static struct bz_subsurface_state *bz_subsurface_get_pending_state(struct bz_subsurface *for_child);
static bool bz_subsurface_state_matches(void *list_item, void *match_data);


// =================================================================================================
//  wl_compositor
// -------------------------------------------------------------------------------------------------

/** Gets executed whenever a client binds to wl_compositor. */
void bz_compositor_constructor(struct wl_client *client, void * /*data*/, uint32_t version, uint32_t id)
{
	bz_debug(BZ_LOG_WL_DISPLAY, "Binding a client to wl_compositor with version %d.", version);

	struct wl_resource *res = wl_resource_create(client, &wl_compositor_interface, version, id);
	if (res == nullptr) {
		wl_client_post_no_memory(client);
		return;
	}

	wl_resource_set_implementation(res, &bz_compositor_implementation, nullptr, nullptr);
}

const struct wl_compositor_interface bz_compositor_implementation = {
	.create_surface = bz_compositor_create_surface,
	.create_region = bz_compositor_create_region,
};

static void bz_compositor_create_surface(
	struct wl_client *client,
	struct wl_resource *resource,
	uint32_t id
) {
	// Allocate our user data
	struct bz_surface *surface = calloc(1, sizeof(*surface));
	if (surface == nullptr) {
		wl_client_post_no_memory(client);
		goto surface_alloc_failed;
	}
	struct bz_surface_state *pending = bz_init_surface_state();
	if (pending == nullptr) {
		wl_client_post_no_memory(client);
		goto pending_state_alloc_failed;
	}
	struct bz_surface_state *active = bz_init_surface_state();
	if (active == nullptr) {
		wl_client_post_no_memory(client);
		goto active_state_alloc_failed;
	}
	struct bz_list *content_updates = bz_list_create();
	if (content_updates == nullptr) {
		wl_client_post_no_memory(client);
		goto content_updates_alloc_failed;
	}
	struct bz_list *transformations = bz_list_create();
	if (transformations == nullptr) {
		wl_client_post_no_memory(client);
		goto transformations_alloc_failed;
	}
	struct bz_list *popups = bz_list_create();
	if (popups == nullptr) {
		wl_client_post_no_memory(client);
		goto popups_alloc_failed;
	}

	// Create the resource, bound to the data
	struct wl_resource *res = wl_resource_create(
		client,
		&wl_surface_interface,
		wl_resource_get_version(resource),
		id
	);
	if (res == nullptr) {
		wl_client_post_no_memory(client);
		goto resource_failed;
	}
	wl_resource_set_implementation(
		res,
		&bz_surface_implementation,
		surface,
		bz_surface_dtor
	);

	// Populate the surface's user data
	surface->resource = res;
	surface->role = BZ_SURF_ROLE_NONE;
	surface->pending_state = pending;
	surface->active_state = active;
	surface->content_updates = content_updates;
	surface->renderable.compositor_bounds.x = 0;
	surface->renderable.compositor_bounds.y = 0;
	surface->renderable.opacity = 1.0f;
	surface->transformations = transformations;
	surface->popups = popups;

	// Starts with only itself in its stack of surfaces.
	bz_list_append(surface->pending_state->surface_stack, surface);
	bz_list_append(surface->active_state->surface_stack, surface);

	// Everything succeeded!
	return;

	// Error cleanups
	resource_failed:
		bz_list_free(popups, nullptr);
	popups_alloc_failed:
		bz_list_free(transformations, nullptr);
	transformations_alloc_failed:
		bz_list_free(content_updates, nullptr);
	content_updates_alloc_failed:
		bz_free_surface_state(active);
	active_state_alloc_failed:
		bz_free_surface_state(pending);
	pending_state_alloc_failed:
		free(surface);
	surface_alloc_failed:
		bz_error(BZ_LOG_WL_DISPLAY, "Failed to construct a new surface.");
}

static void bz_compositor_create_region(
	struct wl_client *client,
	struct wl_resource *resource,
	uint32_t id
) {
	// Allocate our user data
	struct bz_region *region_data = calloc(1, sizeof(*region_data));
	if (region_data == nullptr) {
		wl_client_post_no_memory(client);
		goto region_alloc_failed;
	}
	region_data->mutations = bz_list_create();
	if (region_data->mutations == nullptr) {
		wl_client_post_no_memory(client);
		goto mutations_alloc_failed;
	}

	// Create the resource, bound to the data
	struct wl_resource *res = wl_resource_create(
		client,
		&wl_region_interface,
		wl_resource_get_version(resource),
		id
	);
	if (res == nullptr) {
		wl_client_post_no_memory(client);
		goto resource_failed;
	}
	wl_resource_set_implementation(
		res,
		&bz_region_implementation,
		region_data,
		bz_region_dtor
	);

	// Populate the region's user data
	region_data->resource = res;

	// Everything succeeded!
	return;

	// Error cleanups
	resource_failed:
		bz_list_free(region_data->mutations, nullptr);
	mutations_alloc_failed:
		free(region_data);
	region_alloc_failed:
		bz_error(BZ_LOG_WL_DISPLAY, "Failed to construct a new region.");
}

// ---  Helpers  -----------------------------------------------------------------------------------

static struct bz_surface_state *bz_init_surface_state(void)
{
	struct bz_surface_state *state = calloc(1, sizeof(*state));
	if (state == nullptr) {
		goto state_alloc_failed;
	}

	state->frame_callbacks = bz_list_create();
	if (state->frame_callbacks == nullptr) {
		goto callback_list_failed;
	}

	state->surface_stack = bz_list_create();
	if (state->surface_stack == nullptr) {
		goto surface_stack_failed;
	}

	state->surface_damage = bz_list_create();
	if (state->surface_damage == nullptr) {
		goto surface_damage_failed;
	}

	state->buffer_damage = bz_list_create();
	if (state->buffer_damage == nullptr) {
		goto buffer_damage_failed;
	}

	state->subsurface_states = bz_list_create();
	if (state->subsurface_states == nullptr) {
		goto subsurface_list_failed;
	}

	state->buffer_destroy_listener.notify = bz_on_buffer_destroy;
	wl_list_init(&state->buffer_destroy_listener.link);

	state->dirty_opaque_region = false;
	state->opaque_region = nullptr;
	state->dirty_input_region = false;
	state->input_region = nullptr;

	state->vp_source = nullptr;
	state->vp_dest = nullptr;

	state->window_geometry = nullptr;
	state->min_size = nullptr;
	state->max_size = nullptr;

	state->transform = WL_OUTPUT_TRANSFORM_NORMAL;
	state->scale = 1;

	// All is good!
	return state;

	// Error cleanups
	subsurface_list_failed:
		bz_list_free(state->buffer_damage, nullptr);
	buffer_damage_failed:
		bz_list_free(state->surface_damage, nullptr);
	surface_damage_failed:
		bz_list_free(state->surface_stack, nullptr);
	surface_stack_failed:
		bz_list_free(state->frame_callbacks, nullptr);
	callback_list_failed:
		free(state);
	state_alloc_failed:
		bz_error(BZ_LOG_WL_DISPLAY, "Failed to create empty bz_surface_state.");
		return nullptr;
}

static void bz_free_surface_state(struct bz_surface_state *state)
{
	if (state == nullptr) { return; }

	if (state->frame_callbacks != nullptr) {
		bz_list_free(state->frame_callbacks, nullptr);
	}
	if (state->surface_stack != nullptr) {
		bz_list_free(state->surface_stack, nullptr);
	}
	if (state->surface_damage != nullptr) {
		bz_list_free(state->surface_damage, free);
	}
	if (state->buffer_damage != nullptr) {
		bz_list_free(state->buffer_damage, free);
	}
	if (state->opaque_region != nullptr) {
		bz_list_free(state->opaque_region, free);
	}
	if (state->input_region != nullptr) {
		bz_list_free(state->input_region, free);
	}
	if (state->subsurface_states != nullptr) {
		bz_list_free(state->subsurface_states, free);
	}

	if (state->vp_source != nullptr) { free(state->vp_source); }
	if (state->vp_dest != nullptr)   { free(state->vp_dest);   }

	if (state->window_geometry != nullptr) { free(state->window_geometry); }
	if (state->min_size != nullptr)        { free(state->min_size);        }
	if (state->max_size != nullptr)        { free(state->max_size);        }

	wl_list_remove(&state->buffer_destroy_listener.link);

	free(state);
}

static void bz_on_buffer_destroy(struct wl_listener *listener, void * /*data*/)
{
	struct bz_surface_state *state = wl_container_of(listener, state, buffer_destroy_listener);
	state->buffer = nullptr;
	wl_list_remove(&listener->link);
	wl_list_init(&listener->link); // Reinit for safety.
}


// =================================================================================================
//  wl_subcompositor
// -------------------------------------------------------------------------------------------------

/** Gets executed whenever a client binds to wl_subcompositor. */
void bz_subcompositor_constructor(struct wl_client *client, void * /*data*/, uint32_t version, uint32_t id)
{
	bz_debug(BZ_LOG_WL_DISPLAY, "Binding a client to wl_subcompositor with version %d.", version);

	struct wl_resource *res = wl_resource_create(client, &wl_subcompositor_interface, version, id);
	if (res == nullptr) {
		wl_client_post_no_memory(client);
		return;
	}

	wl_resource_set_implementation(res, &bz_subcompositor_implementation, nullptr, nullptr);
}

const struct wl_subcompositor_interface bz_subcompositor_implementation = {
	.destroy = bz_subcompositor_destroy,
	.get_subsurface = bz_subcompositor_get_subsurface,
};

static void bz_subcompositor_destroy(struct wl_client * /*client*/, struct wl_resource *resource)
{
	wl_resource_destroy(resource);
}

static void bz_subcompositor_get_subsurface(
	struct wl_client *client,
	struct wl_resource *resource,
	uint32_t id,
	struct wl_resource *surface,
	struct wl_resource *parent
) {
	// Validate the provided surface
	struct bz_surface *surface_data = wl_resource_get_user_data(surface);
	if (surface_data->role != BZ_SURF_ROLE_NONE && surface_data->role != BZ_SURF_ROLE_WL_SUBSURFACE) {
		wl_resource_post_error(resource, WL_SUBCOMPOSITOR_ERROR_BAD_SURFACE,
			"Surface role cannot be changed.");
		goto validation_error;
	}
	if (surface_data->subsurface != nullptr) {
		wl_resource_post_error(resource, WL_SUBCOMPOSITOR_ERROR_BAD_SURFACE,
			"Surface already has an assigned subsurface.");
		goto validation_error;
	}

	// Validate the provided parent
	struct bz_surface *parent_data = wl_resource_get_user_data(parent);
	if (parent_data == surface_data) {
		wl_resource_post_error(resource, WL_SUBCOMPOSITOR_ERROR_BAD_PARENT,
			"Parent and child surfaces cannot be the same surface.");
		goto validation_error;
	}
	if (bz_surface_stack_contains_surface(surface_data, parent_data)) {
		wl_resource_post_error(resource, WL_SUBCOMPOSITOR_ERROR_BAD_PARENT,
			"Parent surface cannot descend from one of its children.");
		goto validation_error;
	}

	// Allocate our user data
	struct bz_subsurface *subsurface_data = calloc(1, sizeof(*subsurface_data));
	if (subsurface_data == nullptr) {
		wl_client_post_no_memory(client);
		goto subsurface_alloc_failed;
	}

	// Create the resource, bound to the data
	struct wl_resource *res = wl_resource_create(
		client,
		&wl_subsurface_interface,
		wl_resource_get_version(resource),
		id
	);
	if (res == nullptr) {
		wl_client_post_no_memory(client);
		goto resource_failed;
	}
	wl_resource_set_implementation(
		res,
		&bz_subsurface_implementation,
		subsurface_data,
		bz_subsurface_dtor
	);

	// Populate the surface's user data
	subsurface_data->resource = res;
	subsurface_data->surface = surface_data;
	subsurface_data->parent = parent_data;
	subsurface_data->is_sync = true;

	// And update other, related data
	surface_data->role = BZ_SURF_ROLE_WL_SUBSURFACE;
	surface_data->subsurface = subsurface_data;
	bz_list_append(parent_data->pending_state->surface_stack, surface_data);
	// Zero the renderable position -- subsurfaces are relative to their parent surface.
	surface_data->renderable.compositor_bounds.x = 0;
	surface_data->renderable.compositor_bounds.y = 0;

	// Everything succeeded!
	return;

	// Error cleanups
	resource_failed:
		free(subsurface_data);
	subsurface_alloc_failed:
	validation_error:
		bz_error(BZ_LOG_WL_DISPLAY, "Failed to construct a new subsurface.");
}

static bool bz_surface_stack_contains_surface(
	struct bz_surface *source,
	struct bz_surface *target
) {
	struct bz_surface *current; bz_list_foreach(current, source->pending_state->surface_stack) {
		if (current == source) { continue; }
		if (current == target || bz_surface_stack_contains_surface(current, target)) {
			return true;
		}
	}
	return false;
}


// =================================================================================================
//  wl_region
// -------------------------------------------------------------------------------------------------

void bz_region_dtor(struct wl_resource *data)
{
	struct bz_region *region_data = wl_resource_get_user_data(data);
	bz_list_free(region_data->mutations, free);
	free(region_data);
}

const struct wl_region_interface bz_region_implementation = {
	.destroy = bz_region_destroy,
	.add = bz_region_add,
	.subtract = bz_region_subtract,
};

static void bz_region_destroy(struct wl_client * /*client*/, struct wl_resource *resource)
{
	wl_resource_destroy(resource);
}

static void bz_region_add(
	struct wl_client *client,
	struct wl_resource *resource,
	int32_t x,
	int32_t y,
	int32_t width,
	int32_t height
) {
	struct bz_region *region_data = wl_resource_get_user_data(resource);
	bz_region_append_mutation(client, region_data, OP_ADD, x, y, width, height);
}

static void bz_region_subtract(
	struct wl_client *client,
	struct wl_resource *resource,
	int32_t x,
	int32_t y,
	int32_t width,
	int32_t height
) {
	struct bz_region *region_data = wl_resource_get_user_data(resource);
	bz_region_append_mutation(client, region_data, OP_SUBTRACT, x, y, width, height);
}

// ---  Helpers  -----------------------------------------------------------------------------------

static void bz_region_append_mutation(
	struct wl_client *client,
	struct bz_region *region_data,
	enum bz_region_op operation,
	int32_t x,
	int32_t y,
	int32_t width,
	int32_t height
) {
	// Create the mutation
	struct bz_region_mutation *mutation = calloc(1, sizeof(*mutation));
	if (mutation == nullptr) {
		wl_client_post_no_memory(client);
		goto calloc_failed;
	}

	// Populate the mutation
	mutation->op = operation;
	mutation->x = x;
	mutation->y = y;
	mutation->w = width;
	mutation->h = height;

	// Add it to our region's list
	if (bz_list_append(region_data->mutations, mutation) < 0) {
		wl_client_post_no_memory(client);
		goto append_failed;
	}

	return;

	append_failed:
		free(mutation);
	calloc_failed:
		bz_error(BZ_LOG_WL_DISPLAY, "Failed to add or subtract rectangle to wl_region.");
}

bool bz_region_contain_point(struct bz_rect *bounds, struct bz_list *mutations, struct bz_position *point)
{
	// If the overall bounds don't contain the point, we can early exit.
	if (!bz_contains_point(bounds, point)) {
		return false;
	}

	// Null mutations indicates "infinite region".
	if (mutations == nullptr) {
		return true;
	}

	// Iterating backwards because only the final intersecting region impacts the result.
	struct bz_region_mutation *mut; bz_list_foreach_rev(mut, mutations) {
		struct bz_rect area = {
			.x = mut->x + bounds->x,
			.y = mut->y + bounds->y,
			.w = mut->w,
			.h = mut->h
		};
		if (!bz_contains_point(&area, point)) {
			continue;
		}
		return (mut->op == OP_ADD) ? true : false;
	}
	return false;
}


// =================================================================================================
//  wl_surface
// -------------------------------------------------------------------------------------------------

void bz_surface_dtor(struct wl_resource *data)
{
	struct bz_surface *bzsurf = wl_resource_get_user_data(data);
	struct wl_client *client = wl_resource_get_client(data);
	struct bz_client *bzclient = wl_client_get_user_data(client);

	// Remove it from our window management functionality
	bz_window_untrack_surface_on_destroy(bzsurf);

	// If this is destroying a child, remove it from its parent.
	bz_sever_child_from_parent(bzsurf); // No-op if not a child.

	// If this is destroying a parent, remove its children's reference to it.
	struct bz_surface *child;
	bz_list_foreach(child, bzsurf->pending_state->surface_stack) {
		if (child != bzsurf && child->subsurface != nullptr) {
			child->subsurface->parent = nullptr;
		}
	}
	 bz_list_foreach(child, bzsurf->active_state->surface_stack) {
		if (child != bzsurf && child->subsurface != nullptr) {
			child->subsurface->parent = nullptr;
		}
	}
	struct bz_content_update *cu; bz_list_foreach(cu, bzsurf->content_updates) {
		bz_list_foreach(child, cu->state->surface_stack) {
			if (child != bzsurf && child->subsurface != nullptr) {
				child->subsurface->parent = nullptr;
			}
		}
	}

	// If it's a subsurface, remove the subsurface's reference to this resource.
	if (bzsurf->role == BZ_SURF_ROLE_WL_SUBSURFACE && bzsurf->subsurface != nullptr) {
		bzsurf->subsurface->surface = nullptr;
	}

	// If it's an XDG surface, sever the link between the two.
	if (bzsurf->xdgsurface != nullptr) {
		bzsurf->xdgsurface->wlsurface = nullptr;
	}
	if (bzsurf->role == BZ_SURF_ROLE_XDG_TOPLEVEL && bzsurf->xdgtoplevel != nullptr) {
		bzsurf->xdgtoplevel->wlsurface = nullptr;
	} else if (bzsurf->role == BZ_SURF_ROLE_XDG_POPUP && bzsurf->xdgpopup != nullptr) {
		bzsurf->xdgpopup->wlsurface = nullptr;
	}

	// If it's a toplevel surface, remove its animations from its workspace.
	if (bzsurf->role == BZ_SURF_ROLE_XDG_TOPLEVEL && bzsurf->xdgtoplevel != nullptr) {
		struct bz_animation *anim; bz_list_foreach(anim, bzsurf->transformations) {
			bz_list_remove(bzsurf->xdgtoplevel->workspace->active_animations, anim, nullptr);
		}
	}
	// ...and from the surface itself.
	bz_list_free(bzsurf->transformations, free);

	// If it's a cursor surface, free the role data
	if (bzsurf->role == BZ_SURF_ROLE_WL_CURSOR && bzsurf->cursor != nullptr) {
		free(bzsurf->cursor);
		bzsurf->cursor = nullptr; // Shouldn't matter since surf is about to be freed, but eh.
	}

	// If this surface had popups, sever the links
	struct bz_xdg_popup *popup; bz_list_foreach(popup, bzsurf->popups) { popup->parent = nullptr; }
	bz_list_free(bzsurf->popups, nullptr);
	bzsurf->popups = nullptr;

	// Free our allocated state
	bz_free_surface_state(bzsurf->pending_state);
	bz_free_surface_state(bzsurf->active_state);
	struct bz_content_update *curr_cu;
	while ((curr_cu = bz_list_shift(bzsurf->content_updates)) != nullptr) {
		bz_free_content_update(curr_cu);
	}
	bz_list_free(bzsurf->content_updates, nullptr);

	// Remove the association with the viewporter (if present)
	if (bzsurf->viewport != nullptr) {
		bzsurf->viewport->surface = nullptr;
		bzsurf->viewport = nullptr;
	}
	// Remove the association with the fractional scale (if present)
	if (bzsurf->fractional_scale != nullptr) {
		bzsurf->fractional_scale->surface = nullptr;
		bzsurf->fractional_scale = nullptr;
	}

	// Other/misc stuff
	if (bzsurf->renderable.buffer_size != nullptr) { free(bzsurf->renderable.buffer_size); }
	glDeleteTextures(1, &bzsurf->renderable.texture);

	free(bzsurf);

	// Not sure I really like this here... keep an eye out for a better place to unrender clients.
	bz_graphics_schedule_render(bzclient->breezy);
}

const struct wl_surface_interface bz_surface_implementation = {
	.destroy = bz_surface_destroy,
	.attach = bz_surface_attach,
	.damage = bz_surface_damage,
	.frame = bz_surface_frame,
	.set_opaque_region = bz_surface_set_opaque_region,
	.set_input_region = bz_surface_set_input_region,
	.commit = bz_surface_commit,
	.set_buffer_transform = bz_surface_set_buffer_transform,
	.set_buffer_scale = bz_surface_set_buffer_scale,
	.damage_buffer = bz_surface_damage_buffer,
	.offset = bz_surface_offset,
};

static void bz_surface_destroy(struct wl_client * /*client*/, struct wl_resource *resource)
{
	struct bz_surface *surface_data = wl_resource_get_user_data(resource);

	// Role must be destroyed first. Otherwise, "defunct_role_object" error
	if (
		(surface_data->role == BZ_SURF_ROLE_XDG_TOPLEVEL && surface_data->xdgtoplevel != nullptr) ||
		(surface_data->role == BZ_SURF_ROLE_XDG_POPUP && surface_data->xdgpopup != nullptr) ||
		(surface_data->role == BZ_SURF_ROLE_WL_SUBSURFACE && surface_data->subsurface != nullptr)
	) {
		bz_error(BZ_LOG_WL_DISPLAY, "Surface role must be destroyed before the surface.");
		wl_resource_post_error(resource, WL_SURFACE_ERROR_DEFUNCT_ROLE_OBJECT,
			"Surface role must be destroyed before the surface.");
		return;
	}

	wl_resource_destroy(resource);
}

static void bz_surface_attach(
	struct wl_client * /*client*/,
	struct wl_resource *resource,
	struct wl_resource *buffer,
	int32_t x,
	int32_t y
) {
	struct bz_surface *surf_data = wl_resource_get_user_data(resource);

	surf_data->pending_state->buffer = buffer;
	wl_list_remove(&surf_data->pending_state->buffer_destroy_listener.link);
	wl_list_init(&surf_data->pending_state->buffer_destroy_listener.link); // Reinit for safety.
	if (buffer != nullptr) {
		wl_resource_add_destroy_listener(buffer, &surf_data->pending_state->buffer_destroy_listener);
	}

	// >> XDG Decoration
	// "For objects of version 1, [...] any attempts by a client to attach or manipulate a buffer
	//   prior to the first xdg_toplevel_decoration.configure event must also be treated as errors."
	if (
		// If this is a toplevel...
		surf_data->role == BZ_SURF_ROLE_XDG_TOPLEVEL &&
		// ...with a decoration of version 1...
		surf_data->xdgtoplevel != nullptr && surf_data->xdgtoplevel->decoration != nullptr &&
		wl_resource_get_version(surf_data->xdgtoplevel->decoration->resource) == 1 &&
		// ...and hasn't been configured yet.
		surf_data->xdgsurface != nullptr  && surf_data->xdgsurface->last_acked_configure == nullptr
	) {
		wl_resource_post_error(resource, ZXDG_TOPLEVEL_DECORATION_V1_ERROR_UNCONFIGURED_BUFFER,
			"Client attempted to attach a buffer prior to the toplevel decoration getting configured.");
		bz_error(BZ_LOG_WL_DISPLAY,
			"Client attempted to attach a buffer prior to the toplevel decoration getting configured.");
		return;
	}

	if (wl_resource_get_version(resource) < 5) {
		// x and y can only be used if the version is less than 5
		if (surf_data->role == BZ_SURF_ROLE_WL_CURSOR && surf_data->cursor != nullptr) {
			surf_data->cursor->hotspot.x -= x;
			surf_data->cursor->hotspot.y -= y;
		} else {
			surf_data->pending_state->offset.x = x;
			surf_data->pending_state->offset.y = y;
		}
	} else if (x != 0 || y != 0) {
		// If a non-zero x or y value is given for >= version 5, then it's a protocol error
		wl_resource_post_error(resource, WL_SURFACE_ERROR_INVALID_OFFSET,
			"Cannot provide x and y to attach() for wl_surface versions >= 5.");
	}
}

static void bz_surface_damage(
	struct wl_client * /*client*/,
	struct wl_resource *resource,
	int32_t x,
	int32_t y,
	int32_t width,
	int32_t height
) {
	struct bz_surface *surface_data = wl_resource_get_user_data(resource);

	struct bz_rect *damage = calloc(1, sizeof(*damage));
	if (damage == nullptr) {
		wl_resource_post_no_memory(resource);
		goto damage_alloc_failed;
	}
	damage->x = x;
	damage->y = y;
	damage->w = width;
	damage->h = height;

	bz_list_append(surface_data->pending_state->surface_damage, damage);

	return;

	damage_alloc_failed:
		bz_error(BZ_LOG_WL_DISPLAY, "Failed to record surface damage.");
}

static void bz_surface_frame(
	struct wl_client *client,
	struct wl_resource *resource,
	uint32_t callback
) {
	// Create the resource, bound to the data
	struct wl_resource *res = wl_resource_create(
		client,
		&wl_callback_interface,
		BZ_CALLBACK_VERSION,
		callback
	);
	if (res == nullptr) {
		wl_client_post_no_memory(client);
		goto resource_failed;
	}

	// Add this callback to our surface for tracking.
	const struct bz_surface *surf_data = wl_resource_get_user_data(resource);
	bz_list_append(surf_data->pending_state->frame_callbacks, res);

	// Everything succeeded!
	return;

	resource_failed:
		bz_error(BZ_LOG_WL_DISPLAY, "Failed to construct a new frame callback.");
}

static void bz_surface_set_opaque_region(
	struct wl_client * /*client*/,
	struct wl_resource *resource,
	struct wl_resource *region
) {
	struct bz_surface *surface_data = wl_resource_get_user_data(resource);

	// The current data gets replaced
	if (surface_data->pending_state->opaque_region != nullptr) {
		bz_list_free(surface_data->pending_state->opaque_region, free);
	}

	// A null region is allowed and meaningful for this handler.
	if (region == nullptr) {
		surface_data->pending_state->opaque_region = nullptr;
		surface_data->pending_state->dirty_opaque_region = true;
		return;
	}

	// Non-null value supplied, so copy the mutations over
	struct bz_region *region_data = wl_resource_get_user_data(region);
	struct bz_list *mutations = bz_list_clone(region_data->mutations, bz_clone_region_mutation);
	if (mutations == nullptr) {
		wl_resource_post_no_memory(resource);
		bz_error(BZ_LOG_WL_DISPLAY, "Failed to clone opaque region mutation list.");
		return;
	}
	surface_data->pending_state->opaque_region = mutations;
	surface_data->pending_state->dirty_opaque_region = true;
}

static void bz_surface_set_input_region(
	struct wl_client * /*client*/,
	struct wl_resource *resource,
	struct wl_resource *region
) {
	struct bz_surface *surface_data = wl_resource_get_user_data(resource);

	// The current data gets replaced
	if (surface_data->pending_state->input_region != nullptr) {
		bz_list_free(surface_data->pending_state->input_region, free);
	}

	// A null region is allowed and meaningful for this handler.
	if (region == nullptr) {
		surface_data->pending_state->input_region = nullptr;
		surface_data->pending_state->dirty_input_region = true;
		return;
	}

	// Non-null value supplied, so copy the mutations over
	struct bz_region *region_data = wl_resource_get_user_data(region);
	struct bz_list *mutations = bz_list_clone(region_data->mutations, bz_clone_region_mutation);
	if (mutations == nullptr) {
		wl_resource_post_no_memory(resource);
		bz_error(BZ_LOG_WL_DISPLAY, "Failed to clone input region mutation list.");
		return;
	}
	surface_data->pending_state->input_region = mutations;
	surface_data->pending_state->dirty_input_region = true;
}

static void bz_surface_commit(struct wl_client *client, struct wl_resource *resource)
{
	struct bz_surface *bzsurf = wl_resource_get_user_data(resource);

	// Verify state that spanned across multiple requests

	// >> Min/Max sizes must be compatible
	if (
		bzsurf->pending_state->min_size != nullptr &&
		bzsurf->pending_state->max_size != nullptr && (
			(bzsurf->pending_state->min_size->h > bzsurf->pending_state->max_size->h && bzsurf->pending_state->max_size->h != 0) ||
			(bzsurf->pending_state->min_size->w > bzsurf->pending_state->max_size->w && bzsurf->pending_state->max_size->w != 0)
		)
	) {
		wl_resource_post_error(resource, XDG_TOPLEVEL_ERROR_INVALID_SIZE,
			"Max size cannot be smaller than min size.");
		bz_warn(BZ_LOG_WL_DISPLAY, "Configured max size (%dx%d) smaller than min size (%dx%d)",
			bzsurf->pending_state->max_size->w,
			bzsurf->pending_state->max_size->h,
			bzsurf->pending_state->min_size->w,
			bzsurf->pending_state->min_size->h);
		return;
	}

	// >> Buffer size must be an even multiple of the scale.
	if (bzsurf->pending_state->buffer != nullptr) {
		struct wl_shm_buffer *shmbuf = wl_shm_buffer_get(bzsurf->pending_state->buffer);
		if (
			bzsurf->role != BZ_SURF_ROLE_WL_CURSOR && // Cursors don't always obey this requirement.
			bzsurf->pending_state->scale != 1 &&
			(wl_shm_buffer_get_width(shmbuf) % bzsurf->pending_state->scale != 0 ||
			wl_shm_buffer_get_height(shmbuf) % bzsurf->pending_state->scale != 0)
		) {
			wl_resource_post_error(resource, WL_SURFACE_ERROR_INVALID_SIZE,
				"Buffer size must be an even multiple of the buffer scale.");
			bz_error(BZ_LOG_WL_DISPLAY,
				"Configured buffer size (%dx%d) not a multiple of scale (%d)",
				wl_shm_buffer_get_width(shmbuf),
				wl_shm_buffer_get_height(shmbuf),
				bzsurf->pending_state->scale);
			return;
		}
	}

	// >> Viewport
	// "If src_width or src_height are not integers and destination size is not set, the bad_size
	//   protocol error is raised when the surface state is applied."
	if (bzsurf->pending_state->vp_source != nullptr && bzsurf->pending_state->vp_dest == nullptr) {
		struct bz_rect_dbl *src = bzsurf->pending_state->vp_source;
		if (!bz_dbl_is_int(src->w) || !bz_dbl_is_int(src->h)) {
			wl_resource_post_error(resource, WP_VIEWPORT_ERROR_BAD_SIZE,
				"No destination, and provided source w/h not integers.");
			bz_error(BZ_LOG_WL_DISPLAY,
				"No vp_dest set, and provided vp_source.w/h not integers (%f, %f).",
				src->w, src->h);
			return;
		}
	}
	// "If the source rectangle is partially or completely outside of the non-NULL wl_buffer, then
	//   the out_of_buffer protocol error is raised when the surface state is applied."
	if (bzsurf->pending_state->buffer != nullptr && bzsurf->pending_state->vp_source != nullptr) {
		struct wl_shm_buffer *shmbuf = wl_shm_buffer_get(bzsurf->pending_state->buffer);
		int32_t width = wl_shm_buffer_get_width(shmbuf);
		int32_t height = wl_shm_buffer_get_height(shmbuf);
		struct bz_rect_dbl *src = bzsurf->pending_state->vp_source;
		if (src->x + src->w > width || src->y + src->h > height) {
			wl_resource_post_error(resource, WP_VIEWPORT_ERROR_OUT_OF_BUFFER,
				"Viewport source extends beyond the provided buffer.");
			bz_error(BZ_LOG_WL_DISPLAY,
				"Viewport source (%f, %f, %f, %f) extends beyond the provided buffer (%d, %d).",
				src->x, src->y, src->w, src->h, width, height);
			return;
		}
	}

	// Send initial state values
	struct bz_client *client_data = wl_client_get_user_data(client);
	struct bz_output *current_output = client_data->breezy->drm.current_output;
	if (wl_resource_get_version(resource) >= WL_SURFACE_PREFERRED_BUFFER_SCALE_SINCE_VERSION) {
		wl_surface_send_preferred_buffer_scale(resource, ceil(current_output->scale/120.0));
	}
	if (wl_resource_get_version(resource) >= WL_SURFACE_PREFERRED_BUFFER_TRANSFORM_SINCE_VERSION) {
		wl_surface_send_preferred_buffer_transform(resource, current_output->transform);
	}
	if (bzsurf->fractional_scale != nullptr && bzsurf->fractional_scale->last_sent_scale != current_output->scale) {
		wp_fractional_scale_v1_send_preferred_scale(
			bzsurf->fractional_scale->resource,
			current_output->scale);
		bzsurf->fractional_scale->last_sent_scale = current_output->scale;
	}

	// Copy over our pending state into a content update
	struct bz_surface_state *cu_state = bz_promote_pending_to_content_update(bzsurf->pending_state);
	if (cu_state == nullptr) {
		wl_client_post_no_memory(client);
		goto cu_state_alloc_failed;
	}

	// Create that content update
	struct bz_content_update *cu = calloc(1, sizeof(*cu));
	if (cu == nullptr) {
		wl_client_post_no_memory(client);
		goto cu_alloc_failed;
	}
	cu->surface = bzsurf;
	cu->state = cu_state;
	cu->is_sync = bz_is_effectively_sync(bzsurf);
	cu->dependencies = bz_list_create();
	if (cu->dependencies == nullptr) {
		wl_client_post_no_memory(client);
		goto cu_claims_alloc_failed;
	}

	// Add it to our list of content updates, taking note of the CU that comes before it.
	struct bz_content_update *preceding_cu = bzsurf->content_updates->tail
		? bzsurf->content_updates->tail->data
		: nullptr;
	bz_list_append(bzsurf->content_updates, cu);

	// This CU depends on the item before it in the queue
	if (preceding_cu != nullptr) {
		preceding_cu->depended_on_by = cu;
		bz_list_append(cu->dependencies, preceding_cu);
	}
	// This CU claims on all SCU's at the end of each direct child's queue.
	struct bz_surface *child; bz_list_foreach(child, bzsurf->pending_state->surface_stack) {
		if (child == bzsurf) { continue; } // Ignore self.
		if (child->content_updates->tail != nullptr) {
			struct bz_content_update *child_cu = child->content_updates->tail->data;
			if (child_cu->is_sync && child_cu->claimed_by == nullptr) {
				child_cu->claimed_by = cu;
				bz_list_append(cu->dependencies, child_cu);
			}
		}
	}

	// Walk the content update queue to try and resolve any candidates. If the current commit
	//   created an SCU, then there's no reason to walk because it didn't create a candidate.
	if (bzsurf->role != BZ_SURF_ROLE_WL_SUBSURFACE || (bzsurf->subsurface && !bzsurf->subsurface->is_sync)) {
		bz_walk_content_update_queue(cu);
	}

	// After creating an XDG role, the client must perform an initial commit w/o a buffer. The
	//   compositor will reply with initial wl_surface state, followed by xdg_surface.configure.
	//   The client must acknowledge it, and can then proceed to attach a buffer / map the surface.
	if ((bzsurf->role == BZ_SURF_ROLE_XDG_TOPLEVEL || bzsurf->role == BZ_SURF_ROLE_XDG_POPUP)
			&& (bzsurf->xdgtoplevel != nullptr || bzsurf->xdgpopup != nullptr)
			&& bzsurf->pending_state->buffer == nullptr
			// Also checking active because user might commit a NULL buffer to clear the surface.
			&& bzsurf->active_state->buffer == nullptr
			// Make sure it's not already reserving space
			&& bzsurf->section == nullptr
	) {
		if (bzsurf->xdgsurface == nullptr) {
			bz_error(BZ_LOG_WL_DISPLAY,
				"XDG surface object was null on wl_surface after being assigned. "
				"THIS SHOULD NEVER HAPPEN.");
			wl_client_post_implementation_error(client,
				"XDG surface object does not exist on the wl_surface.");
			return;
		}
		if (bzsurf->role == BZ_SURF_ROLE_XDG_TOPLEVEL) {
			bz_window_place_window(&client_data->breezy->window_mgmt, bzsurf);
		}
		bz_xdg_surface_initial_configure(bzsurf);
	}

	return;

	cu_claims_alloc_failed:
		free(cu);
	cu_alloc_failed:
		bz_free_surface_state(cu_state);
	cu_state_alloc_failed:
		bz_error(BZ_LOG_WL_DISPLAY, "Failed to commit the wl_surface.");
}

static void bz_surface_set_buffer_transform(
	struct wl_client * /*client*/,
	struct wl_resource *resource,
	int32_t transform
) {
	struct bz_surface *surface_data = wl_resource_get_user_data(resource);

	if (transform < 0 || transform > 7) {
		wl_resource_post_error(resource, WL_SURFACE_ERROR_INVALID_TRANSFORM,
			"Invalid transform supplied to surface.");
		bz_warn(BZ_LOG_WL_DISPLAY, "Invalid transform supplied to surface: %d", transform);
		return;
	}
	enum wl_output_transform xform = transform;
	surface_data->pending_state->transform = xform;
}

static void bz_surface_set_buffer_scale(
	struct wl_client * /*client*/,
	struct wl_resource *resource,
	int32_t scale
) {
	struct bz_surface *surface_data = wl_resource_get_user_data(resource);

	if (scale <= 0) {
		wl_resource_post_error(resource, WL_SURFACE_ERROR_INVALID_SCALE,
			"Invalid scale supplied to surface.");
		bz_warn(BZ_LOG_WL_DISPLAY, "Invalid scale supplied to surface: %d", scale);
		return;
	}
	surface_data->pending_state->scale = scale;
}

static void bz_surface_damage_buffer(
	struct wl_client * /*client*/,
	struct wl_resource *resource,
	int32_t x,
	int32_t y,
	int32_t width,
	int32_t height
) {
	struct bz_surface *surface_data = wl_resource_get_user_data(resource);

	struct bz_rect *damage = calloc(1, sizeof(*damage));
	if (damage == nullptr) {
		wl_resource_post_no_memory(resource);
		goto damage_alloc_failed;
	}
	damage->x = x;
	damage->y = y;
	damage->w = width;
	damage->h = height;

	bz_list_append(surface_data->pending_state->buffer_damage, damage);

	return;

	damage_alloc_failed:
		bz_error(BZ_LOG_WL_DISPLAY, "Failed to record buffer damage.");
}

static void bz_surface_offset(
	struct wl_client * /*client*/,
	struct wl_resource *resource,
	int32_t x,
	int32_t y
) {
	struct bz_surface *surface = wl_resource_get_user_data(resource);
	if (surface->role == BZ_SURF_ROLE_WL_CURSOR && surface->cursor != nullptr) {
		surface->cursor->hotspot.x -= x;
		surface->cursor->hotspot.y -= y;
	} else if (surface->role != BZ_SURF_ROLE_WL_SUBSURFACE) {
		surface->pending_state->offset.x = x;
		surface->pending_state->offset.y = y;
	}
}

// ---  Helpers  -----------------------------------------------------------------------------------

void bz_recompute_physical_position(struct bz_surface *surface, uint64_t timestamp)
{
	// Initialize the x/y based on the compositor bounds
	surface->renderable.render_bounds.x = surface->renderable.compositor_bounds.x;
	surface->renderable.render_bounds.y = surface->renderable.compositor_bounds.y;
	surface->renderable.render_bounds.w = surface->renderable.compositor_bounds.w;
	surface->renderable.render_bounds.h = surface->renderable.compositor_bounds.h;

	// ...but when resizing toplevels, there's some jumpy behavior due to the client not having
	//   committed a new surface yet. To account for that, we'll override the compositor_bounds in
	//   these situations.
	if (
		surface->role == BZ_SURF_ROLE_XDG_TOPLEVEL &&
		// Don't override for windows that insist on being a different size than we ask.
		surface->active_state->size_matches_recommendation
	) {
		surface->renderable.render_bounds = surface->section->bounds;
	}

	// Shift by the window geometry (when set)
	if (surface->active_state->window_geometry) {
		surface->renderable.render_bounds.x -= surface->active_state->window_geometry->x;
		surface->renderable.render_bounds.y -= surface->active_state->window_geometry->y;
	}

	// Shift by the accumulated offset.
	surface->renderable.render_bounds.x += surface->active_state->offset.x;
	surface->renderable.render_bounds.y += surface->active_state->offset.y;

	// Transformations
	surface->renderable.opacity = 1.0f;
	struct bz_animation *xform; bz_list_foreach(xform, surface->transformations) {
		struct bz_animation_result result = bz_get_animation_frame(xform, timestamp);
		switch (result.type) {
		case BZ_BOUNDS:
			surface->renderable.render_bounds.x -= result.delta_bounds.x;
			surface->renderable.render_bounds.y -= result.delta_bounds.y;
			surface->renderable.render_bounds.w -= result.delta_bounds.w;
			surface->renderable.render_bounds.h -= result.delta_bounds.h;
			break;
		case BZ_SCALE:
			struct bz_rect base = surface->renderable.render_bounds;
			surface->renderable.render_bounds.w *= result.scale.multiplier;
			surface->renderable.render_bounds.h *= result.scale.multiplier;
			float x_percent = (result.scale.relative_to.x - base.x) * 1.0f / base.w;
			float y_percent = (result.scale.relative_to.y - base.y) * 1.0f / base.h;
			surface->renderable.render_bounds.x -= (surface->renderable.render_bounds.w - base.w) * x_percent;
			surface->renderable.render_bounds.y -= (surface->renderable.render_bounds.h - base.h) * y_percent;
			break;
		case BZ_OPACITY:
			surface->renderable.opacity *= result.opacity;
			break;
		case BZ_NOOP:
			break;
		}
	}
	bz_anim_remove_completed_animations(surface);

	if (surface->role == BZ_SURF_ROLE_WL_SUBSURFACE && surface->subsurface) {
		// Shift by the parent location
		struct bz_surface *parent = surface->subsurface->parent;
		surface->renderable.render_bounds.x += parent->renderable.render_bounds.x;
		surface->renderable.render_bounds.y += parent->renderable.render_bounds.y;
		// And also by the subsurface's relative location
		surface->renderable.render_bounds.x += surface->subsurface->position.x;
		surface->renderable.render_bounds.y += surface->subsurface->position.y;
	}

	if (surface->role == BZ_SURF_ROLE_XDG_POPUP && surface->xdgpopup) {
		// Shift by the parent's WINDOW GEOMETRY location
		struct bz_surface *parent = surface->xdgpopup->parent;
		surface->renderable.render_bounds.x += parent->renderable.compositor_bounds.x;
		surface->renderable.render_bounds.y += parent->renderable.compositor_bounds.y;
	}

	// Update all child surfaces, recursively.
	struct bz_surface *child; bz_list_foreach(child, surface->active_state->surface_stack) {
		if (child == surface) continue;
		bz_recompute_physical_position(child, timestamp);
	}

	// Update all popups, recursively.
	struct bz_xdg_popup *popup; bz_list_foreach(popup, surface->popups) {
		if (popup->wlsurface == surface) continue;
		bz_recompute_physical_position(popup->wlsurface, timestamp);
	}
}

struct bz_surface *bz_get_root_surface(struct bz_surface *surface)
{
	if (surface == nullptr) return nullptr;

	struct bz_surface *root = surface;
	while (
		(root->role == BZ_SURF_ROLE_WL_SUBSURFACE && root->subsurface != nullptr) ||
		(root->role == BZ_SURF_ROLE_XDG_POPUP && root->xdgpopup != nullptr)
	) {
		if (root->role == BZ_SURF_ROLE_WL_SUBSURFACE && root->subsurface != nullptr) {
			root = root->subsurface->parent;
		} else if (root->role == BZ_SURF_ROLE_XDG_POPUP && root->xdgpopup != nullptr) {
			root = root->xdgpopup->parent;
		}
	}
	return (root->role != BZ_SURF_ROLE_WL_SUBSURFACE && root->role != BZ_SURF_ROLE_XDG_POPUP)
		? root : nullptr;
}

static void bz_write_surface_texture(struct bz_surface *surface_data, bool full_redraw)
{
	// Initialize the texture
	bool init_needed = surface_data->renderable.texture == 0;
	if (init_needed) {
		bz_info(BZ_LOG_WL_DEVICES, "Initializing OpenGL texture for surface.");
		glGenTextures(1, &surface_data->renderable.texture);
		glBindTexture(GL_TEXTURE_2D, surface_data->renderable.texture);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	}

	// Make sure we have a buffer ready to go
	if (surface_data->active_state->buffer == nullptr) {
		return;
	}

	// Copy in the surface
	struct wl_shm_buffer *shmbuf = wl_shm_buffer_get(surface_data->active_state->buffer);
	uint32_t *data = wl_shm_buffer_get_data(shmbuf);
	int32_t width = wl_shm_buffer_get_width(shmbuf); // Pixels per row
	int32_t stride = wl_shm_buffer_get_stride(shmbuf); // Bytes per row
	int32_t height = wl_shm_buffer_get_height(shmbuf);
	glBindTexture(GL_TEXTURE_2D, surface_data->renderable.texture);
	glPixelStorei(GL_UNPACK_ROW_LENGTH, stride / 4); // 4 bytes per pixel. MUST use stride.

	wl_shm_buffer_begin_access(shmbuf);
	// --- Buffer Access Begin ---------------------------------------------------------------------

	if (init_needed || full_redraw) {
		glTexImage2D(
			GL_TEXTURE_2D,
			0,                // mipmap level
			GL_BGRA_EXT,      // format
			width,
			height,
			0,                // border
			GL_BGRA_EXT,      // format
			GL_UNSIGNED_BYTE, // type
			data              // pointer to new data
		);
	} else {
		// First, we'll apply buffer damage (no transformation needed here)
		bz_apply_buffer_damage(data, width, height, surface_data->active_state->buffer_damage);

		// Then, apply surface damage, first transforming the damage into buffer coords.
		struct bz_list *transformed_damage = bz_list_create();
		struct bz_rect *rect; bz_list_foreach(rect, surface_data->active_state->surface_damage) {
			struct bz_rect *transformed = calloc(1, sizeof(*transformed));
			*transformed = *rect;

			// 1. Apply viewport
			struct bz_rect_dbl *vp_source = surface_data->active_state->vp_source != nullptr
				? surface_data->active_state->vp_source
				: &(struct bz_rect_dbl){ .x = 0, .y = 0, .w = width, .h = height };
			struct bz_size *vp_dest = surface_data->active_state->vp_dest != nullptr
				? surface_data->active_state->vp_dest
				: &(struct bz_size){ .w = vp_source->w, .h = vp_source->h };
			transformed->x *= (vp_source->w / vp_dest->w);
			transformed->y *= (vp_source->h / vp_dest->h);
			transformed->w *= (vp_source->w / vp_dest->w);
			transformed->h *= (vp_source->h / vp_dest->h);
			transformed->x += vp_source->x;
			transformed->y += vp_source->y;

			// 2. Apply buffer scale
			transformed->x *= surface_data->active_state->scale;
			transformed->y *= surface_data->active_state->scale;
			transformed->w *= surface_data->active_state->scale;
			transformed->h *= surface_data->active_state->scale;

			// 3. Apply buffer transform
			if (surface_data->active_state->transform >= 4) { // "if flipped vertically"
				transformed->x = width - transformed->x - transformed->w;
			}
			int32_t tx = transformed->x; // Swap var
			int32_t tw = transformed->w; // Swap var
			switch (surface_data->active_state->transform & 3) { // Flip already addressed.
			case 0: break;
			case 1: // 90 CCW
				transformed->x = transformed->y;
				transformed->y = height - tx - transformed->w;
				transformed->w = transformed->h;
				transformed->h = tw;
				break;
			case 2: // 180 CCW
				transformed->x = width - transformed->x - transformed->w;
				transformed->y = height - transformed->y - transformed->h;
				break;
			case 3: // 270 CCW
				transformed->x = width - transformed->y - transformed->h;
				transformed->y = tx;
				transformed->w = transformed->h;
				transformed->h = tw;
				break;
			}

			// Pad by 1 to cover potential rounding issues
			transformed->x -= 1;
			transformed->y -= 1;
			transformed->w += 2;
			transformed->h += 2;

			bz_list_append(transformed_damage, transformed);
		}
		bz_apply_buffer_damage(data, width, height, transformed_damage);
		bz_list_free(transformed_damage, free);
	}

	// --- Buffer Access End -----------------------------------------------------------------------
	wl_shm_buffer_end_access(shmbuf);
}

static void bz_apply_buffer_damage(
	uint32_t *shm_data,
	int32_t buff_w,
	int32_t buff_h,
	struct bz_list *damage
) {
	struct bz_rect *rect; bz_list_foreach(rect, damage) {
		// May want to update these..?
		int32_t x = bz_clamp(rect->x, 0, buff_w);
		int32_t y = bz_clamp(rect->y, 0, buff_h);
		int32_t w = bz_clamp(rect->w, 0, buff_w - x); // minux 'x' so it doesn't overflow when copying
		int32_t h = bz_clamp(rect->h, 0, buff_h - y); // minux 'y' so it doesn't overflow when copying
		glPixelStorei(GL_UNPACK_SKIP_PIXELS, x);
		glPixelStorei(GL_UNPACK_SKIP_ROWS, y);
		glTexSubImage2D(
			GL_TEXTURE_2D,
			0,          // Mipmap level
			x, y, w, h, // Area to update
			GL_BGRA_EXT,
			GL_UNSIGNED_BYTE,
			shm_data
		);
	}
	// Safety cleanup
	glPixelStorei(GL_UNPACK_SKIP_PIXELS, 0);
	glPixelStorei(GL_UNPACK_SKIP_ROWS, 0);
}

static bool bz_is_effectively_sync(struct bz_surface *surface_data)
{
	// Only subsurfaces can be sync.
	if (surface_data->role != BZ_SURF_ROLE_WL_SUBSURFACE || surface_data->subsurface == nullptr) {
		return false;
	}
	// If it's sync ... then it's sync.
	if (surface_data->subsurface->is_sync) {
		return true;
	}
	// If any of its parents are sync, then it's sync.
	return bz_is_effectively_sync(surface_data->subsurface->parent);
}

static struct bz_surface_state *bz_promote_pending_to_content_update(
	struct bz_surface_state *pending_state
) {
	// Allocation
	struct bz_surface_state *cu_state = bz_init_surface_state();
	if (cu_state == nullptr) {
		return nullptr;
	}

	// Buffer-related
	cu_state->buffer = pending_state->buffer;
	pending_state->buffer = nullptr;
	{
		// Out with the old listener...
		wl_list_remove(&pending_state->buffer_destroy_listener.link);
		wl_list_init(&pending_state->buffer_destroy_listener.link); // Reinit for safety.
		// ...in with the new!
		wl_list_remove(&cu_state->buffer_destroy_listener.link);
		wl_list_init(&cu_state->buffer_destroy_listener.link); // Reinit for safety.
		if (cu_state->buffer != nullptr) {
			wl_resource_add_destroy_listener(cu_state->buffer, &cu_state->buffer_destroy_listener);
		}
	}

	bz_list_move_to_end(pending_state->frame_callbacks, cu_state->frame_callbacks);

	// Subsurface-related
	free(cu_state->surface_stack);
	cu_state->surface_stack = bz_list_clone(pending_state->surface_stack, nullptr);
	bz_list_move_to_end(pending_state->subsurface_states, cu_state->subsurface_states);

	// Damage
	bz_list_move_to_end(pending_state->surface_damage, cu_state->surface_damage);
	bz_list_move_to_end(pending_state->buffer_damage, cu_state->buffer_damage);

	// Regions
	if (pending_state->dirty_opaque_region) {
		pending_state->dirty_opaque_region = false; // Clear the dirty flag.
		cu_state->dirty_opaque_region = true;
		cu_state->opaque_region = bz_list_clone(pending_state->opaque_region, bz_clone_region_mutation);
	}
	if (pending_state->dirty_input_region) {
		pending_state->dirty_input_region = false; // Clear the dirty flag.
		cu_state->dirty_input_region = true;
		cu_state->input_region = bz_list_clone(pending_state->input_region, bz_clone_region_mutation);
	}

	// Viewport State
	cu_state->vp_source = bz_clone_rect_dbl(pending_state->vp_source);
	cu_state->vp_dest = bz_clone_size(pending_state->vp_dest);

	// XDG State
	if (pending_state->window_geometry != nullptr) {
		cu_state->window_geometry = calloc(1, sizeof(*cu_state->window_geometry));
		*cu_state->window_geometry = *pending_state->window_geometry;
	}
	if (pending_state->max_size != nullptr) {
		cu_state->max_size = calloc(1, sizeof(*cu_state->max_size));
		*cu_state->max_size = *pending_state->max_size;
	}
	if (pending_state->min_size != nullptr) {
		cu_state->min_size = calloc(1, sizeof(*cu_state->min_size));
		*cu_state->min_size = *pending_state->min_size;
	}

	// Buffer transform/scale
	cu_state->offset = pending_state->offset;
	pending_state->offset = (struct bz_position){ .x = 0, .y = 0 };
	cu_state->transform = pending_state->transform;
	cu_state->scale = pending_state->scale;

	return cu_state;
}

static void bz_walk_content_update_queue(struct bz_content_update *cu)
{
	// Walk upwards to find the root-level DCU
	struct bz_content_update *root_cu = nullptr;
	struct bz_content_update *parent_cu = cu;
	while (parent_cu != nullptr) {
		root_cu = parent_cu;
		parent_cu = (parent_cu->claimed_by != nullptr)
			? parent_cu->claimed_by
			: parent_cu->depended_on_by;
	}
	if (root_cu->is_sync) {
		return; // We hit a dead end. There is no parent DCU, just some SCUs.
	}
	if (root_cu->surface->content_updates->head->data != root_cu) {
		return; // This graph depends on another graph to complete first.
	}

	// Walk all the branches claimed by the root DCU, checking if their dependencies are satisfied.
	if (bz_is_content_update_satisfied(root_cu)) {
		struct wl_client *client = wl_resource_get_client(cu->surface->resource);
		struct bz_client *client_data = wl_client_get_user_data(client);

		// Apply our content updates, and then prune them out of our treelists.
		struct bz_list *processed_CUs = bz_apply_content_update(root_cu);
		struct bz_content_update *curr_cu;
		while ((curr_cu = bz_list_shift(processed_CUs)) != nullptr) {
			bz_free_content_update(curr_cu);
		}
		bz_list_free(processed_CUs, nullptr);

		// Schedule a repaint
		bz_graphics_schedule_render(client_data->breezy);
	}
}

/**
 * A content update is satisfied if:
 *   (1) all of its dependencies are satisfied, and...
 *   (2) it has no blockers.
 */
static bool bz_is_content_update_satisfied(struct bz_content_update *cu)
{
	// First, check to make sure all its dependencies are satisfied.
	struct bz_content_update *child_cu; bz_list_foreach(child_cu, cu->dependencies) {
		if (!bz_is_content_update_satisfied(child_cu)) {
			return false;
		}
	}

	// Synchronized commits that haven't been claimed are blockers.
	if (cu->is_sync && cu->claimed_by == nullptr && cu->depended_on_by == nullptr) {
		return false;
	}

	// If we made it here, all constraints have been satisfied!
	return true;
}

/**
 * Applies the full tree of content updates, starting with the deepest CUs (leaves) first and
 * working backwards to the root. It's assumed that the full tree of the provided CU has all of
 * its constraints fully satisfied already.
 *
 * All CUs that were applied are returned in a single list in the order that they were applied.
 */
static struct bz_list *bz_apply_content_update(struct bz_content_update *cu)
{
	struct bz_list *applied_CUs = bz_list_create();

	// First, apply all the CUs this depends on, starting at the leaf nodes.
	struct bz_content_update *cu_node; bz_list_foreach(cu_node, cu->dependencies) {
		struct bz_list *dep_CUs = bz_apply_content_update(cu_node);
		bz_list_move_to_end(dep_CUs, applied_CUs);
		bz_list_free(dep_CUs, nullptr);
	}

	// Then, apply the current CU. (This is the base case.)
	struct bz_surface *surface = cu->surface;
	struct bz_surface_state *active_state = surface->active_state;

	// "When the buffer size, scale, transform, or viewport changes in a commit, treat the whole
	//   surface as damaged regardless of what the client sent."
	bool full_redraw = false;

	// >> Buffer-related
	if (cu->state->buffer != nullptr) { // If new commit includes a buffer
		struct wl_shm_buffer *shmbuf = wl_shm_buffer_get(cu->state->buffer);
		if (surface->renderable.buffer_size == nullptr) { // If old commit didn't have a buffer
			surface->renderable.buffer_size = calloc(1, sizeof(*surface->renderable.buffer_size));
			full_redraw = true;
		} else { // If both new and old commits had buffers
			full_redraw |= full_redraw || (surface->renderable.buffer_size->w != wl_shm_buffer_get_width(shmbuf));
			full_redraw |= full_redraw || (surface->renderable.buffer_size->h != wl_shm_buffer_get_height(shmbuf));
		}
		surface->renderable.buffer_size->w = wl_shm_buffer_get_width(shmbuf);
		surface->renderable.buffer_size->h = wl_shm_buffer_get_height(shmbuf);
	} else if (surface->renderable.buffer_size != nullptr) { // If old commit had a buffer, but new didn't.
		free(surface->renderable.buffer_size);
		surface->renderable.buffer_size = nullptr;
	}
	active_state->buffer = cu->state->buffer;
	cu->state->buffer = nullptr;
	{
		// Out with the old listener...
		wl_list_remove(&cu->state->buffer_destroy_listener.link);
		wl_list_init(&cu->state->buffer_destroy_listener.link); // Reinit for safety.
		// ...in with the new!
		wl_list_remove(&active_state->buffer_destroy_listener.link);
		wl_list_init(&active_state->buffer_destroy_listener.link); // Reinit for safety.
		if (active_state->buffer != nullptr) {
			wl_resource_add_destroy_listener(active_state->buffer, &active_state->buffer_destroy_listener);
		}
	}
	bz_list_move_to_end(cu->state->frame_callbacks, active_state->frame_callbacks);

	// >> Subsurface-related
	if (active_state->surface_stack != nullptr) {
		bz_list_free(active_state->surface_stack, nullptr);
	}
	active_state->surface_stack = bz_list_clone(cu->state->surface_stack, nullptr);
	bz_apply_subsurface_cu_state(cu->state->subsurface_states);

	// >> Damage
	bz_list_clear(active_state->surface_damage, free);
	bz_list_move_to_end(cu->state->surface_damage, active_state->surface_damage);
	bz_list_clear(active_state->buffer_damage, free);
	bz_list_move_to_end(cu->state->buffer_damage, active_state->buffer_damage);

	// >> Opaque/input regions
	if (cu->state->dirty_opaque_region) {
		active_state->dirty_opaque_region = true;
		if (active_state->opaque_region != nullptr) {
			bz_list_free(active_state->opaque_region, free);
		}
		active_state->opaque_region = bz_list_clone(cu->state->opaque_region, bz_clone_region_mutation);
	}
	if (cu->state->dirty_input_region) {
		active_state->dirty_input_region = true;
		if (active_state->input_region != nullptr) {
			bz_list_free(active_state->input_region, free);
		}
		active_state->input_region = bz_list_clone(cu->state->input_region, bz_clone_region_mutation);
	}

	// >> Viewporter stuff
	full_redraw |= !bz_dbl_rects_are_equal(active_state->vp_source, cu->state->vp_source);
	full_redraw |= !bz_sizes_are_equal(active_state->vp_dest, cu->state->vp_dest);
	if (active_state->vp_source) { free(active_state->vp_source); }
	if (active_state->vp_dest)   { free(active_state->vp_dest); }
	active_state->vp_source = bz_clone_rect_dbl(cu->state->vp_source);
	active_state->vp_dest = bz_clone_size(cu->state->vp_dest);

	// >> XDG State
	if (cu->state->window_geometry != nullptr) {
		if (active_state->window_geometry == nullptr) {
			active_state->window_geometry = calloc(1, sizeof(*active_state->window_geometry));
		}
		*active_state->window_geometry = *cu->state->window_geometry;
	}
	if (cu->state->min_size != nullptr) {
		if (active_state->min_size == nullptr) {
			active_state->min_size = calloc(1, sizeof(*active_state->min_size));
		}
		*active_state->min_size = *cu->state->min_size;
	}
	if (cu->state->max_size != nullptr) {
		if (active_state->max_size == nullptr) {
			active_state->max_size = calloc(1, sizeof(*active_state->max_size));
		}
		*active_state->max_size = *cu->state->max_size;
	}

	// >> Buffer transform and scale
	full_redraw |= full_redraw || (cu->state->offset.x != 0) || (cu->state->offset.y != 0);
	full_redraw |= full_redraw || (active_state->transform != cu->state->transform);
	full_redraw |= full_redraw || (active_state->scale != cu->state->scale);
	active_state->offset.x += cu->state->offset.x;
	active_state->offset.y += cu->state->offset.y;
	active_state->transform = cu->state->transform;
	active_state->scale = cu->state->scale;

	// When a CU is applied, the buffer is applied first. This means all other coordinates are
	//   relative to the new buffer. If there is no new buffer, the coordinates are relative to
	//   the previous CU.
	if (active_state->buffer != nullptr) {
		// Update our OpenGL texture
		bz_write_surface_texture(surface, full_redraw);

		// Update our displayed window size
		if (active_state->vp_dest != nullptr) {
			// If destination is set, it alone determines the surface size.
			surface->renderable.compositor_bounds.w = active_state->vp_dest->w;
			surface->renderable.compositor_bounds.h = active_state->vp_dest->h;
		} else if (active_state->vp_source != nullptr) {
			// If only set_source is set, the surface size is the source size, which must then be an integer.
			surface->renderable.compositor_bounds.w = active_state->vp_source->w;
			surface->renderable.compositor_bounds.h = active_state->vp_source->h;
		} else {
			// If neither is set, the surface size is the buffer size after transform and scale.
			surface->renderable.compositor_bounds.w = surface->renderable.buffer_size->w / (surface->active_state->scale);
			surface->renderable.compositor_bounds.h = surface->renderable.buffer_size->h / (surface->active_state->scale);
			if (surface->active_state->transform & 1) { // "is an odd transform"
				int32_t swap = surface->renderable.compositor_bounds.w;
				surface->renderable.compositor_bounds.w = surface->renderable.compositor_bounds.h;
				surface->renderable.compositor_bounds.h = swap;
			}
		}
		if (surface->role == BZ_SURF_ROLE_XDG_TOPLEVEL && surface->xdgsurface != nullptr) {
			struct bz_xdg_surface_configure *last_acked = surface->xdgsurface->last_acked_configure;
			if (last_acked &&
				last_acked->toplevel.recommended_size.w == surface->renderable.compositor_bounds.w &&
				last_acked->toplevel.recommended_size.h == surface->renderable.compositor_bounds.h
			) {
				surface->active_state->size_matches_recommendation = true;
			}
		}

		// Since the buffer contents are saved on our OpenGL texture, release the buffer.
		// TODO: This might need to be deferred for the DMA-BUF protocol..?
		wl_buffer_send_release(surface->active_state->buffer);

		// Since the surface was just mapped (and therefore displayed), let's focus the surface
		if (surface->role == BZ_SURF_ROLE_XDG_TOPLEVEL || surface->role == BZ_SURF_ROLE_XDG_POPUP) {
			struct wl_client *client = wl_resource_get_client(surface->resource);
			struct bz_client *client_data = wl_client_get_user_data(client);
			bz_window_display_window(client_data->breezy, surface);
		} else {
			struct bz_surface *toplevel = bz_get_root_surface(surface);
			if (toplevel && toplevel->appears_focused) {
				bz_focus_update_focus_for_children(surface, true);
			}
		}
	}

	bz_list_append(applied_CUs, cu);
	return applied_CUs;
}

static void bz_apply_subsurface_cu_state(struct bz_list *subsurface_states) {
	struct bz_subsurface_state *subsurf_state; bz_list_foreach(subsurf_state, subsurface_states) {
		// Update the relative render position
		subsurf_state->subsurface->position.x = subsurf_state->position.x;
		subsurf_state->subsurface->position.y = subsurf_state->position.y;
	}
}

static void bz_free_content_update(struct bz_content_update *content_update)
{
	struct bz_content_update *cu = content_update;

	if (cu->claimed_by != nullptr) {
		bz_list_remove(cu->claimed_by->dependencies, cu, nullptr);
	}
	if (cu->depended_on_by != nullptr) {
		bz_list_remove(cu->depended_on_by->dependencies, cu, nullptr);
	}
	bz_list_remove(cu->surface->content_updates, cu, nullptr);
	bz_list_free(cu->dependencies, nullptr);

	bz_free_surface_state(cu->state);

	free(cu);
}

/** Parameter and return type are both "struct bz_region_mutation *". */
static void *bz_clone_region_mutation(void *input)
{
	struct bz_region_mutation *in = input;
	struct bz_region_mutation *result = calloc(1, sizeof(*result));
	result->op = in->op;
	result->x = in->x;
	result->y = in->y;
	result->w = in->w;
	result->h = in->h;
	return result;
}

static void bz_sever_child_from_parent(struct bz_surface *child)
{
	// Data validation. Return quietly so we don't need to repeat these checks everywhere we call this.
	if (child == nullptr) {
		return;
	}
	if (child->role != BZ_SURF_ROLE_WL_SUBSURFACE || child->subsurface == nullptr || child->subsurface->parent == nullptr) {
		return;
	}

	struct bz_surface *parent = child->subsurface->parent;

	// (We'll be iterating on this a few times below.)
	struct bz_content_update *cu;

	// Remove child references from parent surface stacks
	bz_list_remove(parent->pending_state->surface_stack, child, nullptr);
	bz_list_remove(parent->active_state->surface_stack, child, nullptr);
	bz_list_foreach(cu, parent->content_updates) {
		bz_list_remove(cu->state->surface_stack, child, nullptr);
	}

	// Remove child subsurface state updates from parent
	bz_list_filter(parent->pending_state->subsurface_states, child, bz_subsurface_state_matches, free);
	bz_list_filter(parent->active_state->subsurface_states, child, bz_subsurface_state_matches, free);
	bz_list_foreach(cu, parent->content_updates) {
		bz_list_filter(cu->state->subsurface_states, child, bz_subsurface_state_matches, free);
	}

	// Remove references to each other.
	child->subsurface->parent = nullptr;
}


// =================================================================================================
//  wl_subsurface
// -------------------------------------------------------------------------------------------------

void bz_subsurface_dtor(struct wl_resource *subsurface)
{
	struct bz_subsurface *subsurface_data = wl_resource_get_user_data(subsurface);

	if (subsurface_data->surface != nullptr) {
		// Sever the ties to its parent (if not already done by the parent surface dtor).
		bz_sever_child_from_parent(subsurface_data->surface);

		// Sever the wl_surface ties to this resource.
		subsurface_data->surface->subsurface = nullptr;
	}

	free(subsurface_data);
}

const struct wl_subsurface_interface bz_subsurface_implementation = {
	.destroy = bz_subsurface_destroy,
	.set_position = bz_subsurface_set_position,
	.place_above = bz_subsurface_place_above,
	.place_below = bz_subsurface_place_below,
	.set_sync = bz_subsurface_set_sync,
	.set_desync = bz_subsurface_set_desync,
};

const struct wl_subsurface_interface bz_subsurface_implementation;

static void bz_subsurface_destroy(struct wl_client * /*client*/, struct wl_resource *resource)
{
	wl_resource_destroy(resource);
}

static void bz_subsurface_set_position(
	struct wl_client * /*client*/,
	struct wl_resource *resource,
	int32_t x,
	int32_t y
) {
	struct bz_subsurface *subsurface_data = wl_resource_get_user_data(resource);
	struct bz_subsurface_state *state = bz_subsurface_get_pending_state(subsurface_data);

	if (state == nullptr) {
		wl_resource_post_no_memory(resource);
		bz_error(BZ_LOG_WL_DISPLAY, "Failed to look up state on parent surface.");
		return;
	}

	// (No restrictions on these. Negative values are allowed.)
	state->position.x = x;
	state->position.y = y;
}

static void bz_subsurface_place_above(
	struct wl_client * /*client*/,
	struct wl_resource *resource,
	struct wl_resource *sibling
) {
	struct bz_subsurface *subsurface_data = wl_resource_get_user_data(resource);
	struct bz_surface *sibling_data = wl_resource_get_user_data(sibling);

	// Make sure the sibling is not itself
	if (subsurface_data->surface == sibling_data) {
		wl_resource_post_error(resource, WL_SUBSURFACE_ERROR_BAD_SURFACE,
			"Sibling cannot equal self.");
		goto validation_failure;
	}

	// Make sure the given sibling is in the parent's surface stack.
	if (!bz_list_contains(subsurface_data->parent->pending_state->surface_stack, sibling_data)) {
		wl_resource_post_error(resource, WL_SUBSURFACE_ERROR_BAD_SURFACE,
			"Sibling not found in parent surface.");
		goto validation_failure;
	}

	// Look up the subsurface's state on the parent
	struct bz_subsurface_state *state = bz_subsurface_get_pending_state(subsurface_data);
	if (state == nullptr) {
		wl_resource_post_no_memory(resource);
		return;
	}

	// Make the change. Surface should be placed AFTER the sibling in parent's stack
	struct bz_list *parent_stack = subsurface_data->parent->pending_state->surface_stack;
	bz_list_remove(parent_stack, subsurface_data->surface, nullptr);
	bz_list_insert(parent_stack, subsurface_data->surface, sibling_data);

	return;

	validation_failure:
		bz_error(BZ_LOG_WL_DISPLAY, "Failed to place subsurface above sibling.");
}

static void bz_subsurface_place_below(
	struct wl_client * /*client*/,
	struct wl_resource *resource,
	struct wl_resource *sibling
) {
	struct bz_subsurface *subsurface_data = wl_resource_get_user_data(resource);
	struct bz_surface *sibling_data = wl_resource_get_user_data(sibling);

	// Make sure the sibling is not itself
	if (subsurface_data->surface == sibling_data) {
		wl_resource_post_error(resource, WL_SUBSURFACE_ERROR_BAD_SURFACE,
			"Sibling cannot equal self.");
		goto validation_failure;
	}

	// Make sure the given sibling is in the parent's surface stack.
	if (!bz_list_contains(subsurface_data->parent->pending_state->surface_stack, sibling_data)) {
		wl_resource_post_error(resource, WL_SUBSURFACE_ERROR_BAD_SURFACE,
			"Sibling not found in parent surface.");
		goto validation_failure;
	}

	// Look up the subsurface's state on the parent
	struct bz_subsurface_state *state = bz_subsurface_get_pending_state(subsurface_data);
	if (state == nullptr) {
		wl_resource_post_no_memory(resource);
		return;
	}

	// Make the change
	// Subsurface should be placed BEFORE the sibling in parent's stack
	struct bz_list *parent_stack = subsurface_data->parent->pending_state->surface_stack;
	bz_list_remove(parent_stack, subsurface_data->surface, nullptr);
	struct bz_surface *after_sibling = nullptr;
	struct bz_surface *data; bz_list_foreach(data, parent_stack) {
		if (data == sibling_data) {
			break;
		}
		after_sibling = data;
	}
	bz_list_insert(parent_stack, subsurface_data->surface, after_sibling);

	return;

	validation_failure:
		bz_error(BZ_LOG_WL_DISPLAY, "Failed to place subsurface below sibling.");
}

static void bz_subsurface_set_sync(struct wl_client * /*client*/, struct wl_resource *resource)
{
	struct bz_subsurface *subsurface_data = wl_resource_get_user_data(resource);

	// Already sync.
	if (subsurface_data->is_sync) {
		return;
	}

	subsurface_data->is_sync = true;
}

static void bz_subsurface_set_desync(struct wl_client * /*client*/, struct wl_resource *resource)
{
	struct bz_subsurface *subsurface_data = wl_resource_get_user_data(resource);

	// Already desync.
	if (!subsurface_data->is_sync) {
		return;
	}

	subsurface_data->is_sync = false;

	// When a surface changes to desync, all UNREACHABLE SCUs in its CU queue become desync, and
	//   any dependencies leading into these CUs are severed.
	struct bz_list *eval_candidates = nullptr;
	struct bz_content_update *cu; bz_list_foreach(cu, subsurface_data->surface->content_updates) {
		// First, check itself. If it's already desync, then it doesn't matter.
		if (!cu->is_sync) { continue; }

		// Next, walk up its content update tree, looking for a DCU.
		struct bz_content_update *parent_cu = cu;
		while (parent_cu != nullptr) {
			if (!parent_cu->is_sync) { break; }
			parent_cu = parent_cu->claimed_by != nullptr
				? parent_cu->claimed_by
				: parent_cu->depended_on_by;
		}
		if (parent_cu != nullptr && !parent_cu->is_sync) {
			continue; // Found a desync, so no need to change the current CU into a DCU.
		}

		// If we made it here, then it's unreachable. Change its type, and sever its dependencies.
		cu->is_sync = false;
		if (cu->claimed_by != nullptr) {
			bz_list_remove(cu->claimed_by->dependencies, cu, nullptr);
			cu->claimed_by = nullptr;
		}

		// Record all DCU candidates for possible evaluation once we exit this loop.
		if (eval_candidates == nullptr) {
			eval_candidates = bz_list_create();
			if (eval_candidates == nullptr) {
				wl_resource_post_no_memory(resource);
				bz_error(BZ_LOG_WL_DISPLAY, "Failed to allocate memory for eval list.");
				return;
			}
		}
		bz_list_append(eval_candidates, cu);
	}

	// Try evaluating all of our candidates. Since they're now desync, maybe they can activate.
	if (eval_candidates != nullptr) {
		struct bz_content_update *eval_cu; bz_list_foreach(eval_cu, eval_candidates) {
			bz_walk_content_update_queue(eval_cu);
		}
		bz_list_free(eval_candidates, nullptr);
	}
}

// ---  Helpers  -----------------------------------------------------------------------------------

static struct bz_subsurface_state *bz_subsurface_get_pending_state(struct bz_subsurface *for_child)
{
	// Look up the state object on the parent
	struct bz_surface *parent = for_child->parent;
	if (parent != nullptr) {
		struct bz_subsurface_state *state = bz_list_find(parent->pending_state->subsurface_states, for_child, bz_subsurface_state_matches);
		if (state == nullptr) {
			state = calloc(1, sizeof(*state));
			state->subsurface = for_child;
			bz_list_append(parent->pending_state->subsurface_states, state);
		}
		return state;
	}

	// Shouldn't be able to get here. Return null to indicate an error.
	return nullptr;
}

static bool bz_subsurface_state_matches(void *list_item, void *match_data)
{
	struct bz_subsurface *subsurface = match_data;
	struct bz_subsurface_state *state = list_item;

	return state->subsurface == subsurface;
}
