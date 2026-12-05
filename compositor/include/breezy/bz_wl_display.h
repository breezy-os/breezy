#ifndef BZ_WL_DISPLAY_H
#define BZ_WL_DISPLAY_H
// #################################################################################################

#include <stdint.h>

#include <wayland-server.h>

#include "breezy/bz_breezy.h"
#include "breezy/bz_math.h"
#include "glad/gles2.h"


// -- wl_compositor --

#define BZ_COMPOSITOR_VERSION 6 // TODO: Latest is 7

void bz_compositor_constructor(struct wl_client *client, void *data, uint32_t version, uint32_t id);


// -- wl_subcompositor --

#define BZ_SUBCOMPOSITOR_VERSION 1

void bz_subcompositor_constructor(struct wl_client *client, void *data, uint32_t version, uint32_t id);


// -- wl_region --

#define BZ_REGION_VERSION 6

struct bz_region {
	struct wl_resource *resource;
	struct bz_list *mutations; // List of "struct bz_region_mutation *"
};

enum bz_region_op { OP_ADD, OP_SUBTRACT };
struct bz_region_mutation {
	enum bz_region_op op;
	int32_t x;
	int32_t y;
	int32_t w;
	int32_t h;
};

void bz_region_dtor(struct wl_resource *data);
bool bz_region_contain_point(struct bz_rect *bounds, struct bz_list *mutations, struct bz_position *point);


// -- wl_surface --

#define BZ_SURFACE_VERSION 6 // TODO: latest is 7

enum bz_surface_role {
	BZ_SURF_ROLE_NONE,
	BZ_SURF_ROLE_XDG_TOPLEVEL,  // xdg_surface      :: get_toplevel()
	BZ_SURF_ROLE_XDG_POPUP,     // xdg_surface      :: get_popup()
	BZ_SURF_ROLE_WL_CURSOR,     // wl_pointer       :: set_cursor()
	BZ_SURF_ROLE_WL_SUBSURFACE, // wl_subcompositor :: get_subsurface()
	BZ_SURF_ROLE_WL_DRAG_ICON,  // wl_data_device   :: start_drag()
};

struct bz_surface_state {
	struct wl_resource *buffer;
	struct wl_listener buffer_destroy_listener;

	struct bz_list *frame_callbacks; // List of "struct wl_resource *" (wl_callback objects)

	// Last item is "on top". Includes the current surface and all child subsurfaces.
	struct bz_list *surface_stack; // List of "struct bz_surface *".

	// These are SUBsurface settings that need to be applied when the PARENT's CU is applied:
	struct bz_list *subsurface_states; // List of "struct bz_subsurface_state *"

	struct bz_list *surface_damage;  // List of "struct bz_rect *"
	struct bz_list *buffer_damage;   // List of "struct bz_rect *"

	// TODO-dl??: Make use of opaque regions
	bool dirty_opaque_region;
	struct bz_list *opaque_region;   // List of "struct bz_region_mutation *". Nullable. Surface-level coordinates.
	bool dirty_input_region;
	struct bz_list *input_region;    // List of "struct bz_region_mutation *". Nullable. Surface-level coordinates.

	// Viewport state
	struct bz_rect_dbl *vp_source;
	struct bz_size *vp_dest;

	// XDG state
	struct bz_rect *window_geometry; // Nullable
	struct bz_size *min_size;   // Nullable
	struct bz_size *max_size;   // Nullable
	// True if committed size matches what we recommended in XDG toplevel sequence. The value is
	//   only meaningful for "active state" on toplevels. Ignore the value for pending states.
	bool size_matches_recommendation;

	struct bz_position offset;
	enum wl_output_transform transform;
	int32_t scale;
};

struct bz_subsurface_state {
	struct bz_subsurface *subsurface; // So the parent knows what subsurface to apply this state to.
	// For x/y positioning (subsurface.set_position)
	struct bz_position position;
};

struct bz_surface {
	struct wl_resource *resource;
	struct bz_xdg_surface *xdgsurface; // nullptr for non-xdg surfaces.

	// Role tracking
	enum bz_surface_role role;
	union {
		// We use these pointers to know if the role object was destroyed. (nullptr == destroyed)
		struct bz_xdg_toplevel *xdgtoplevel;
		struct bz_xdg_popup *xdgpopup;
		struct bz_subsurface *subsurface;
		struct bz_cursor *cursor;
		// ...etc...
	};

	// Double-buffered state management
	struct bz_surface_state *pending_state;
	struct bz_list *content_updates; // List of "struct bz_content_update *"
	struct bz_surface_state *active_state;

	// Display data
	struct bz_renderable renderable;
	struct bz_wp_viewport *viewport; // Nullable
	struct bz_wp_fractional_scale *fractional_scale; // Nullable
	bool appears_focused;
	struct bz_section *section; // Location in the tiled layout; toplevels only right now.
	struct bz_list *transformations; // List of "struct bz_animation *"

	struct bz_list *popups; // List of "struct bz_xdg_popup *"
};

struct bz_content_update {
	struct bz_surface *surface;
	struct bz_surface_state *state;

	bool is_sync;

	struct bz_content_update *claimed_by; // Nullptr when not claimed.
	struct bz_content_update *depended_on_by; // Nullptr when nothing comes after it in its queue
	struct bz_list *dependencies; // List of "struct bz_content_update *".
};

void bz_surface_dtor(struct wl_resource *data);
void bz_recompute_physical_position(struct bz_surface *surface, uint64_t timestamp);
struct bz_surface *bz_get_root_surface(struct bz_surface *surface);


// -- wl_subsurface --

#define BZ_SUBSURFACE_VERSION 1

struct bz_subsurface {
	struct wl_resource *resource;
	struct bz_surface *surface;
	struct bz_surface *parent;

	struct bz_position position;
	bool is_sync;
};

void bz_subsurface_dtor(struct wl_resource *subsurface);


// #################################################################################################
#endif