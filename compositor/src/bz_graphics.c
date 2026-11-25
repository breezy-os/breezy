
#include "breezy/bz_graphics.h"
#include "breezy/bz_shaders.h"

#include <string.h>
#include <stdlib.h>

#include <gbm.h>
#include <wayland-server.h>
#include <xf86drm.h>
#include <xf86drmMode.h>
#include <glad/gles2.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <libdisplay-info/edid.h>
#include <libdisplay-info/info.h>
#include <X11/Xcursor/Xcursor.h>

#include "breezy/bz_animation.h"
#include "breezy/bz_list.h"
#include "breezy/bz_logger.h"
#include "breezy/bz_math.h"
#include "breezy/bz_seat.h"
#include "breezy/bz_wayland.h"
#include "breezy/bz_window_management.h"
#include "breezy/bz_wl_devices.h"
#include "breezy/bz_wl_display.h"
#include "breezy/bz_xdg_shell.h"


// =================================================================================================
//  File Variables / Declarations
// -------------------------------------------------------------------------------------------------

// -- DRM --

static struct bz_drm_prop_ids prop_id_lookup = { 0 };
// Init
static int bz_drm_init(struct bz_breezy *breezy);
// DRM resource
static struct bz_output *bz_drm_get_output_data(struct bz_breezy *breezy, struct bz_connector_data *conn_data, drmModeModeInfo *mode);
static struct bz_connector_data *bz_drm_get_first_valid_connector(int drm_fd, const drmModeRes *resources);
static void bz_drm_print_modes(const drmModeConnector *connector);
static uint32_t bz_drm_find_valid_crtc(int drm_fd, const drmModeRes *resources, const drmModeConnector *connector, int *crtc_index);
static uint32_t bz_drm_find_valid_plane(int drm_fd, int crtc_index);
static uint32_t bz_drm_get_prop_id(int drm_fd, uint32_t object_type, uint32_t object_id, char *prop_name);
// GBM / buffer
static void bz_drm_handle_pageflip(int /*fd*/, uint32_t /*sequence*/, uint32_t tv_sec, uint32_t tv_usec, void *user_data);
static void bz_drm_gbm_bo_destructor(struct gbm_bo *bo, void *data);
static uint32_t bz_drm_gbm_get_bo_fb(struct bz_breezy *breezy, struct gbm_bo *bo);
// Commit
static int bz_drm_clear_plane(struct bz_breezy *breezy);
static int bz_drm_atomic_commit_initial(struct bz_breezy *breezy, uint32_t fb_id);
static int bz_drm_atomic_commit_recurring(struct bz_breezy *breezy, uint32_t fb_id);

// -- OpenGL --

// Init
static int bz_gles_init(struct bz_breezy *breezy);
static int bz_gles_load_egl_extensions(void);
static int bz_gles_load_gles_extensions(void);
static void bz_gles_create_unit_quad(struct bz_breezy *breezy);
static void bz_gles_init_compositor_cursor(struct bz_breezy *breezy);
// Helpers
static int bz_gles_assert_extension(const char *extensionList, const char *extensionName);
static char *bz_get_egl_error_text(EGLint error);
static void bz_gles_print_egl_error(char *function_name, EGLint error);
static void bz_gles_render_and_commit(void *data);
static void bz_gles_render_background(struct bz_breezy *breezy);
static void bz_gles_render_applications(struct bz_breezy *breezy, struct bz_active_output *output);
static void bz_gles_render_workspace(struct bz_breezy *breezy, struct bz_workspace *workspace, GLuint client_program);
static void bz_gles_render_surface(GLuint client_program, struct bz_surface *surface, uint32_t corner_radius);
static void bz_gles_draw_surface(GLuint client_program, struct bz_surface *surface, uint32_t corner_radius);
static void bz_gles_render_cursor(struct bz_breezy *breezy);
static void bz_gles_build_uv_projection(bz_mat3 result, bool flip, double radians, struct bz_rect_dbl *viewport, struct bz_size *buff_size, int32_t buff_scale);
// Shaders
static GLuint bz_gles_create_client_shader_program(void);
static GLuint compile_shader(GLenum type, const char *code);


// =================================================================================================
//  DRM Device
// -------------------------------------------------------------------------------------------------

/**
 * Initializes our DRM resources by verifying the machine's capabilities, finding a valid connector,
 * mode, encoder, CRTC, and plane, preparing the atomic prop ID lookup map, and initializing the
 * GBM device.
 *
 * Returns 0 on success, or a negative value on failure.
 */
static int bz_drm_init(struct bz_breezy *breezy)
{
	int retval = 0;

	const int drm_fd = breezy->drm.fd;

	// Make sure our inputs are good.
	if (drm_fd < 0) {
		bz_error(BZ_LOG_GRAPHICS, "Failed to initialize DRM: drm_fd was not set.");
		retval = -1;
		goto exit;
	}

	// Set our expected capabilities
	if (drmSetClientCap(drm_fd, DRM_CLIENT_CAP_ATOMIC, 1) < 0) {
		bz_error(BZ_LOG_GRAPHICS, "Atomic modesetting not supported.");
		retval = -2;
		goto exit;
	}
	if (drmSetClientCap(drm_fd, DRM_CLIENT_CAP_UNIVERSAL_PLANES, 1) < 0) {
		bz_error(BZ_LOG_GRAPHICS, "Universal planes not supported.");
		retval = -3;
		goto exit;
	}

	// Get all of our DRM resources so we can sift through our options.
	drmModeRes *resources = drmModeGetResources(drm_fd);
	if (resources == nullptr) {
		bz_error(BZ_LOG_GRAPHICS, "Failed to get DRM resources.");
		retval = -4;
		goto exit;
	}

	// Grab our first connected connector
	struct bz_connector_data *conn_data = bz_drm_get_first_valid_connector(drm_fd, resources);
	drmModeConnector *connector = conn_data->connector;
	if (connector == nullptr) {
		bz_error(BZ_LOG_GRAPHICS, "Failed to find a suitable connector.");
		retval = -5;
		goto clean_resources;
	}
	breezy->drm.connector_id = connector->connector_id;

	// Set up our chosen mode
	bz_drm_print_modes(connector);
	drmModeModeInfo mode_info = connector->modes[0];
	const int result = drmModeCreatePropertyBlob(
		drm_fd,
		&mode_info,
		sizeof(mode_info),
		&breezy->drm.mode_blob_id
	);
	if (result != 0) {
		bz_error(BZ_LOG_GRAPHICS, "Failed to create mode_info blob.");
		retval = -6;
		goto clean_connector;
	}
	bz_info(BZ_LOG_GRAPHICS, "Chosen Mode: %dx%d", mode_info.hdisplay, mode_info.vdisplay);

	// Get an encoder / CRTC from the connector
	int crtc_index = -1;
	breezy->drm.crtc_id = bz_drm_find_valid_crtc(drm_fd, resources, connector, &crtc_index);
	if (breezy->drm.crtc_id == 0 || crtc_index == -1) {
		bz_error(BZ_LOG_GRAPHICS, "Failed to find a suitable CRTC.");
		retval = -7;
		goto clean_connector;
	}

	breezy->drm.plane_id = bz_drm_find_valid_plane(drm_fd, crtc_index);
	if (breezy->drm.plane_id == 0) {
		bz_error(BZ_LOG_GRAPHICS, "Failed to find a suitable Plane.");
		retval = -8;
		goto clean_connector;
	}

	// Build up a lookup map for all the properties we care about
	const uint32_t connector_id = breezy->drm.connector_id;
	const uint32_t crtc_id = breezy->drm.crtc_id;
	const uint32_t plane_id = breezy->drm.plane_id;
	// -- Connector --
	prop_id_lookup.connector_crtc_id = bz_drm_get_prop_id(drm_fd, DRM_MODE_OBJECT_CONNECTOR, connector_id, "CRTC_ID");
	// -- CRTC --
	prop_id_lookup.crtc_active  = bz_drm_get_prop_id(drm_fd, DRM_MODE_OBJECT_CRTC, crtc_id, "ACTIVE");
	prop_id_lookup.crtc_mode_id = bz_drm_get_prop_id(drm_fd, DRM_MODE_OBJECT_CRTC, crtc_id, "MODE_ID");
	// -- Plane --
	prop_id_lookup.plane_fb_id   = bz_drm_get_prop_id(drm_fd, DRM_MODE_OBJECT_PLANE, plane_id, "FB_ID");
	prop_id_lookup.plane_crtc_id = bz_drm_get_prop_id(drm_fd, DRM_MODE_OBJECT_PLANE, plane_id, "CRTC_ID");
	prop_id_lookup.plane_src_x   = bz_drm_get_prop_id(drm_fd, DRM_MODE_OBJECT_PLANE, plane_id, "SRC_X");
	prop_id_lookup.plane_src_y   = bz_drm_get_prop_id(drm_fd, DRM_MODE_OBJECT_PLANE, plane_id, "SRC_Y");
	prop_id_lookup.plane_src_w   = bz_drm_get_prop_id(drm_fd, DRM_MODE_OBJECT_PLANE, plane_id, "SRC_W");
	prop_id_lookup.plane_src_h   = bz_drm_get_prop_id(drm_fd, DRM_MODE_OBJECT_PLANE, plane_id, "SRC_H");
	prop_id_lookup.plane_crtc_x  = bz_drm_get_prop_id(drm_fd, DRM_MODE_OBJECT_PLANE, plane_id, "CRTC_X");
	prop_id_lookup.plane_crtc_y  = bz_drm_get_prop_id(drm_fd, DRM_MODE_OBJECT_PLANE, plane_id, "CRTC_Y");
	prop_id_lookup.plane_crtc_w  = bz_drm_get_prop_id(drm_fd, DRM_MODE_OBJECT_PLANE, plane_id, "CRTC_W");
	prop_id_lookup.plane_crtc_h  = bz_drm_get_prop_id(drm_fd, DRM_MODE_OBJECT_PLANE, plane_id, "CRTC_H");

	// Fill in our chosen output data.
	breezy->drm.current_output = bz_drm_get_output_data(breezy, conn_data, &mode_info);
	if (breezy->drm.current_output == nullptr) {
		retval = -9;
		goto clean_connector;
	}

	// Create our GBM device.
	breezy->gbm.device = gbm_create_device(drm_fd);
	if (breezy->gbm.device == nullptr) {
		bz_error(BZ_LOG_GRAPHICS, "Failed to create GBM device.");
		retval = -10;
		goto clean_connector;
	}

clean_connector:
	if (connector != nullptr) { drmModeFreeConnector(connector); }
	if (conn_data != nullptr) { free(conn_data); }
clean_resources:
	if (resources != nullptr) { drmModeFreeResources(resources); }

exit:
	return retval;
}

static struct bz_output *bz_drm_get_output_data(struct bz_breezy *breezy, struct bz_connector_data *conn_data, drmModeModeInfo *mode)
{
	// Initialize our output/monitor data
	struct bz_output *out = calloc(1, sizeof(*out));
	if (out == nullptr) {
		bz_error(BZ_LOG_GRAPHICS, "Failed to allocate memory for output data.");
		return nullptr;
	}

	// Figure out subpixel
	enum wl_output_subpixel subpixel = WL_OUTPUT_SUBPIXEL_UNKNOWN;
	switch (conn_data->connector->subpixel) {
	case DRM_MODE_SUBPIXEL_UNKNOWN:        subpixel = WL_OUTPUT_SUBPIXEL_UNKNOWN; break;
	case DRM_MODE_SUBPIXEL_HORIZONTAL_RGB: subpixel = WL_OUTPUT_SUBPIXEL_HORIZONTAL_RGB; break;
	case DRM_MODE_SUBPIXEL_HORIZONTAL_BGR: subpixel = WL_OUTPUT_SUBPIXEL_HORIZONTAL_BGR; break;
	case DRM_MODE_SUBPIXEL_VERTICAL_RGB:   subpixel = WL_OUTPUT_SUBPIXEL_VERTICAL_RGB; break;
	case DRM_MODE_SUBPIXEL_VERTICAL_BGR:   subpixel = WL_OUTPUT_SUBPIXEL_VERTICAL_BGR; break;
	case DRM_MODE_SUBPIXEL_NONE:           subpixel = WL_OUTPUT_SUBPIXEL_NONE; break;
	}

	size_t index_digits = (conn_data->index == 0) ? 1 : ((int)log10(conn_data->index) + 1);
	size_t name_len = strlen(conn_data->type) + index_digits + 1 + 1;
	char *name = calloc(name_len, sizeof(char));  // "HDMI-A-1"; // <connector-type>-<index> from DRM connector
	snprintf(name, name_len, "%s-%d", conn_data->type, conn_data->index, name);

	size_t desc_len = strlen(conn_data->make) + strlen(conn_data->model) + strlen(name) + 4 + 1;
	char *description = calloc(desc_len, sizeof(char));
	snprintf(description, desc_len, "%s %s (%s)", conn_data->make, conn_data->model, name);

	// Set all values
	out->scale = breezy->user_config.output_scale; // Numerator over 120 (fractional scale protocol support)
	out->transform = breezy->user_config.output_transform;
	out->output_bounds = (struct bz_rect){ .x = 0, .y = 0, .w = mode->hdisplay, .h = mode->vdisplay };
	out->compositor_bounds = (struct bz_rect){
		.x = out->output_bounds.x / (out->scale/120.0),
		.y = out->output_bounds.y / (out->scale/120.0),
		.w = (out->transform & 1 ? out->output_bounds.h : out->output_bounds.w) / (out->scale/120.0),
		.h = (out->transform & 1 ? out->output_bounds.w : out->output_bounds.h) / (out->scale/120.0)
	};
	out->refresh_rate = mode->vrefresh * 1000;
	out->size_in_mms = (struct bz_size){
		.w = conn_data->connector->mmWidth,
		.h = conn_data->connector->mmHeight
	};
	out->make = conn_data->make;
	out->model = conn_data->model;
	out->name = name;
	out->description = description;
	out->subpixel = subpixel;

	// Create the buffer transformation
	enum wl_output_transform transform = out->transform;
	// > Rotation and vertical flip
	bz_mat3 vflip = {0};       bz_fill_projection_matrix(vflip, 0, 0, 1, 1, 0, 0, transform >= 4 ? -1 : 1, 1);
	bz_mat3 rotate = {0};      bz_fill_rotation_matrix(rotate, (transform & 3) * BZ_PI_2);
	bz_mat3 rotate_flip = {0}; bz_multiply_matrices(rotate_flip, vflip, rotate);
	// > Scale and translation
	bz_mat3 scale_translate = {0};
	bz_fill_projection_matrix(
		scale_translate,
		out->compositor_bounds.x, out->compositor_bounds.y, out->compositor_bounds.w, out->compositor_bounds.h,
		-1, 1, 2, -2 // OpenGL's coordinate system
	);
	// > Put 'em together for the final output projection
	bz_multiply_matrices(out->projection, rotate_flip, scale_translate);

	return out;
}

/**
 * Find a connected connector. We're just using the first connected connector for now, but we'll
 * want to allow for multiple in the future. If a suitable connector is not found, then a nullptr
 * is returned.
 *
 * It's up to the caller to call "drmModeFreeConnector()" on the returned value when
 * they are finished with it.
 */
static struct bz_connector_data *bz_drm_get_first_valid_connector(const int drm_fd, const drmModeRes *resources)
{
	struct bz_connector_data *data = calloc(1, sizeof(*data));

	// Find a connector
	drmModeConnector *connector = nullptr;
	bz_debug(BZ_LOG_GRAPHICS, "Found %d connectors.", resources->count_connectors);
	for (int i = 0; i < resources->count_connectors; i++) {
		connector = drmModeGetConnector(drm_fd, resources->connectors[i]);
		if (!connector) {
			bz_warn(BZ_LOG_GRAPHICS, "Failed to get data for DRM connector.");
			continue;
		}
		if (connector->connection == DRM_MODE_CONNECTED) {
			bz_debug(BZ_LOG_GRAPHICS, "  Using connector %d.", i);
			data->connector = connector;
			data->index = i;
			data->type = drmModeGetConnectorTypeName(connector->connector_type);
			if (data->type == nullptr) {
				data->type = "Unknown";
			}
			break;
		}
		drmModeFreeConnector(connector);
	}
	if (connector == nullptr) {
		bz_error(BZ_LOG_GRAPHICS, "  Could not find valid connector.");
		return nullptr;
	}

	// Look up make and model
	drmModeObjectProperties *props = drmModeObjectGetProperties(drm_fd, connector->connector_id, DRM_MODE_OBJECT_CONNECTOR);
	bz_debug(BZ_LOG_GRAPHICS, "Found %d object properties", props->count_props);
	for (uint32_t j = 0; j < props->count_props && data->make == nullptr; j++) {
		drmModePropertyRes *p = drmModeGetProperty(drm_fd, props->props[j]);

		if (strcmp(p->name, "EDID") == 0) {
			bz_debug(BZ_LOG_GRAPHICS, "  Found %s with id %d", p->name, p->prop_id);

			drmModePropertyBlobPtr blob = drmModeGetPropertyBlob(drm_fd, props->prop_values[j]);
			if (!blob) { continue; }
			struct di_info *info = di_info_parse_edid(blob->data, blob->length);
			if (!info) { continue; }

			data->make = di_info_get_make(info);
			data->model = di_info_get_model(info);
			bz_debug(BZ_LOG_GRAPHICS, "    Make: %s, Model: %s", data->make, data->model);

			di_info_destroy(info);
			drmModeFreePropertyBlob(blob);
		}
		drmModeFreeProperty(p);
	}
	drmModeFreeObjectProperties(props);

	if (data == nullptr) {
		bz_error(BZ_LOG_GRAPHICS, "  Could not find make/model for given connector.");
		return nullptr;
	}
	return data;
}

/**
 * Just a utility/debug function for now. Prints all available modes for the given connector.
 */
static void bz_drm_print_modes(const drmModeConnector *connector)
{
	bz_debug(BZ_LOG_GRAPHICS, "Found %d modes.", connector->count_modes);
	for (int i = 0; i < connector->count_modes; i++) {
		const drmModeModeInfo mode = connector->modes[i];
		bz_debug(BZ_LOG_GRAPHICS, "  Mode: %dx%d, %d",
			mode.hdisplay, mode.vdisplay, mode.vrefresh);
	}
}

/**
 * Returns the id of the first valid CRTC for the given connector, or 0 if no valid CRTCs are found.
 * The provided "crtc_index" is populated with the index of the CRTC inside the "resources->crtcs"
 * array, which is a necessary value for finding a valid plane later on.
 */
static uint32_t bz_drm_find_valid_crtc(
	const int drm_fd,
	const drmModeRes *resources,
	const drmModeConnector *connector,
	int *crtc_index
) {
	uint32_t crtc = 0;

	// Search all possible encoders to find a valid one.
	bz_debug(BZ_LOG_GRAPHICS, "Found %d encoders.", connector->count_encoders);
	for (int i = 0; i < connector->count_encoders && crtc == 0; ++i) {
		drmModeEncoder *encoder = drmModeGetEncoder(drm_fd, connector->encoders[i]);
		if (!encoder) {
			bz_warn(BZ_LOG_GRAPHICS, "Failed to get data for DRM encoder.");
			continue;
		}

		// "possible_crtcs" is a bitmask where each set bit is an index into "resources->crtcs[]"
		// that this encoder is wired to.
		for (int j = 0; j < resources->count_crtcs; j++) {
			if (encoder->possible_crtcs & (1 << j)) {
				crtc = resources->crtcs[j];
				*crtc_index = j;
				bz_debug(BZ_LOG_GRAPHICS, "  Using CRTC ID %d with index %d.", crtc, j);
				break;
			}
		}

		drmModeFreeEncoder(encoder);
	}

	return crtc;
}

/**
 * Looks up and returns the id for a valid plane for the given CRTC index. Note that the CRTC index
 * is the INDEX of the CRTC connector inside the DRM resources->crtcs array, and *not* the ID of the
 * CRTC connector.
 *
 * If no valid planes are found, then a plane ID of 0 is returned;
 */
static uint32_t bz_drm_find_valid_plane(const int drm_fd, const int crtc_index)
{
	uint32_t _plane_id = 0;

	drmModePlaneRes *planes = drmModeGetPlaneResources(drm_fd);
	bz_debug(BZ_LOG_GRAPHICS, "Found %d planes.", planes->count_planes);
	for (uint32_t i = 0; i < planes->count_planes && _plane_id == 0; i++) {
		drmModePlane *plane = drmModeGetPlane(drm_fd, planes->planes[i]);
		if (!plane) {
			bz_warn(BZ_LOG_GRAPHICS, "Failed to get data for DRM plane.");
			continue;
		}

		// Determine if this plane works with our chosen CRTC
		if (plane->possible_crtcs & (1 << crtc_index)) {
			_plane_id = plane->plane_id;
			bz_debug(BZ_LOG_GRAPHICS, "  Using Plane ID %d.", _plane_id);
		}

		drmModeFreePlane(plane);
	}
	drmModeFreePlaneResources(planes);

	return _plane_id;
}

/**
 * Looks up the property id for the given object type, object id, and property name. Returns the id
 * if the property is found, or 0 if not.
 */
static uint32_t bz_drm_get_prop_id(
	const int drm_fd,
	const uint32_t object_type,
	const uint32_t object_id,
	char *prop_name
) {
	uint32_t prop_id = 0;
	drmModeObjectProperties *props = drmModeObjectGetProperties(drm_fd, object_id, object_type);
	bz_debug(BZ_LOG_GRAPHICS, "Found %d object properties", props->count_props);
	for (uint32_t j = 0; j < props->count_props && prop_id == 0; j++) {
		drmModePropertyRes *p = drmModeGetProperty(drm_fd, props->props[j]);
		if (strcmp(p->name, prop_name) == 0) {
			bz_debug(BZ_LOG_GRAPHICS, "  Found %s with id %d", p->name, p->prop_id);
			prop_id = p->prop_id;
		}
		drmModeFreeProperty(p);
	}
	drmModeFreeObjectProperties(props);

	if (prop_id == 0) {
		bz_error(BZ_LOG_GRAPHICS, "  Could not find property with name %s.", prop_name);
	}

	return prop_id;
}

/**
 * This function is registered as a callback to our drmEventContext as the page flip handler, and
 * is called whenever the DRM file descriptor has a page flip event published to it. This releases
 * the previous GBM buffer object for reuse and records the new one.
 */
void bz_drm_handle_pageflip(
	int /*fd*/,
	uint32_t /*sequence*/,
	uint32_t tv_sec,
	uint32_t tv_usec,
	void *user_data
) {
	struct bz_breezy *breezy = user_data;

	// Release the previously-displayed buffer (if applicable)
	if (breezy->gbm.prev_bo) {
		gbm_surface_release_buffer(breezy->gbm.surface, breezy->gbm.prev_bo);
	}
	// Record the just-applied buffer for the next iteration.
	breezy->gbm.prev_bo = breezy->gbm.new_bo;
	breezy->gbm.new_bo = nullptr;

	// Emit the Wayland "done" event for all active frame callbacks.
	uint32_t timestamp = (uint32_t)((uint64_t)tv_sec * 1000 + tv_usec / 1000);
	struct bz_active_output *output; bz_list_foreach(output, breezy->window_mgmt.active_outputs) {
		struct bz_surface *surface; bz_list_foreach(surface, output->current_space->activable_surfaces) {
			// TODO-dl14: I don't know why we're limiting to just TOPLEVELS, or why we treat popups separate
			//   in the function itself. Just handle all activable surfaces here..?
			if (surface->role == BZ_SURF_ROLE_XDG_TOPLEVEL) {
				bz_graphics_process_frame_callbacks(surface, timestamp);
			}
		}
	}

	// Occasionally, a render will fail due to both GBM buffers being unreleased. When that happens,
	//   this flag gets set to true, prompting us to retry during this "release" step.
	if (breezy->drm.retry_render_on_page_flip) {
		breezy->drm.retry_render_on_page_flip = false;
		bz_graphics_schedule_render(breezy);
	}
}

/**
 * This function is registered as a callback to each of our GBM buffer objects, and is called
 * whenever a buffer object is destroyed (expected to be during app shutdown). Its purpose is to
 * free custom-allocated user data.
 */
static void bz_drm_gbm_bo_destructor(struct gbm_bo * /*bo*/, void *data)
{
	struct bz_gbm_bo_data *d = data;
	drmModeRmFB(d->breezy->drm.fd, d->fb_id);
	free(d);
}

/**
 * Returns the framebuffer ID associated with the given buffer object. If the buffer object doesn't
 * yet have an associated framebuffer, then a new one is created with the DRM and saved to the
 * buffer object's internal user data.
 */
static uint32_t bz_drm_gbm_get_bo_fb(struct bz_breezy *breezy, struct gbm_bo *bo)
{
	// If we've already processed this buffer object, then no need to reregister it.
	struct bz_gbm_bo_data *data = gbm_bo_get_user_data(bo);
	if (data) return data->fb_id;

	// Otherwise, initialize/register it and save off what we need.
	data = malloc(sizeof(*data)); // This *is* being freed in the bz_drm_gbm_bo_destructor above.
	data->fb_id = 0;
	data->breezy = breezy;

	// These are DIFFERENT planes than DRM planes. These planes are for representing memory regions
	// within the same buffer, commonly used for color formats like NV12. XRGB8888 only uses the
	// first plane, which means this should only iterate once, but the drmModeAddFB2 has an API
	// that accepts arrays for the maximum 4 planes.
	uint32_t handles[4] = {0}, strides[4] = {0}, offsets[4] = {0};
	for (int i = 0; i < gbm_bo_get_plane_count(bo); i++) {
		handles[i] = gbm_bo_get_handle_for_plane(bo, i).u32;
		strides[i] = gbm_bo_get_stride_for_plane(bo, i);
		offsets[i] = gbm_bo_get_offset(bo, i);
	}

	drmModeAddFB2(
		breezy->drm.fd,
		gbm_bo_get_width(bo),
		gbm_bo_get_height(bo),
		gbm_bo_get_format(bo),
		handles,
		strides,
		offsets,
		&data->fb_id,
		0
	);
	gbm_bo_set_user_data(bo, data, bz_drm_gbm_bo_destructor);

	return data->fb_id;
}

/**
 * Clears the plane with a synchronous, atomic modeset. Returns the value of submitting the atomic
 * commit.
 */
static int bz_drm_clear_plane(struct bz_breezy *breezy)
{
	drmModeAtomicReq *req = drmModeAtomicAlloc();
	drmModeAtomicAddProperty(req, breezy->drm.plane_id, prop_id_lookup.plane_fb_id, 0);
	drmModeAtomicAddProperty(req, breezy->drm.plane_id, prop_id_lookup.plane_crtc_id, 0);

	const int retVal = drmModeAtomicCommit(breezy->drm.fd, req, DRM_MODE_ATOMIC_ALLOW_MODESET, breezy);
	drmModeAtomicFree(req);

	return retVal;
}

/**
 * Submits the initial atomic commit needed to configure all of our DRM resources. This is a
 * blocking call. Returns the value of submitting the atomic commit.
 */
static int bz_drm_atomic_commit_initial(struct bz_breezy *breezy, const uint32_t fb_id)
{
	drmModeAtomicReq *req = drmModeAtomicAlloc();
	const uint32_t connector_id = breezy->drm.connector_id;
	const uint32_t crtc_id = breezy->drm.crtc_id;
	const uint32_t mode_blob_id = breezy->drm.mode_blob_id;
	const uint32_t plane_id = breezy->drm.plane_id;

	// Set Connector properties
	drmModeAtomicAddProperty(req, connector_id, prop_id_lookup.connector_crtc_id, crtc_id);

	// Set CRTC properties
	drmModeAtomicAddProperty(req, crtc_id, prop_id_lookup.crtc_active, 1);
	drmModeAtomicAddProperty(req, crtc_id, prop_id_lookup.crtc_mode_id, mode_blob_id);

	// Set Plane properties
	const uint32_t width = breezy->drm.current_output->output_bounds.w;
	const uint32_t height = breezy->drm.current_output->output_bounds.h;
	drmModeAtomicAddProperty(req, plane_id, prop_id_lookup.plane_fb_id, fb_id);
	drmModeAtomicAddProperty(req, plane_id, prop_id_lookup.plane_crtc_id, crtc_id);
	drmModeAtomicAddProperty(req, plane_id, prop_id_lookup.plane_src_x, 0 << 16);
	drmModeAtomicAddProperty(req, plane_id, prop_id_lookup.plane_src_y, 0 << 16);
	drmModeAtomicAddProperty(req, plane_id, prop_id_lookup.plane_src_w, width << 16);
	drmModeAtomicAddProperty(req, plane_id, prop_id_lookup.plane_src_h, height << 16);
	drmModeAtomicAddProperty(req, plane_id, prop_id_lookup.plane_crtc_x, 0);
	drmModeAtomicAddProperty(req, plane_id, prop_id_lookup.plane_crtc_y, 0);
	drmModeAtomicAddProperty(req, plane_id, prop_id_lookup.plane_crtc_w, width);
	drmModeAtomicAddProperty(req, plane_id, prop_id_lookup.plane_crtc_h, height);

	const int retVal = drmModeAtomicCommit(breezy->drm.fd, req, DRM_MODE_ATOMIC_ALLOW_MODESET | DRM_MODE_PAGE_FLIP_EVENT, breezy);
	drmModeAtomicFree(req);

	return retVal;
}

/**
 * Submits the recurring atomic commits needed to update the framebuffer ID for our
 * double-buffering. This is a non-blocking call. Returns the value of submitting the atomic commit.
 */
static int bz_drm_atomic_commit_recurring(struct bz_breezy *breezy, const uint32_t fb_id)
{
	// Only need to update the framebuffer id for most frames.
	drmModeAtomicReq *req = drmModeAtomicAlloc();
	drmModeAtomicAddProperty(req, breezy->drm.plane_id, prop_id_lookup.plane_fb_id, fb_id);

	constexpr uint32_t flags = DRM_MODE_ATOMIC_NONBLOCK | DRM_MODE_PAGE_FLIP_EVENT;
	const int retVal = drmModeAtomicCommit(breezy->drm.fd, req, flags, breezy);
	drmModeAtomicFree(req);

	return retVal;
}


// =================================================================================================
//  OpenGL
// -------------------------------------------------------------------------------------------------

/**
 * Initializes EGL and OpenGL ES, loading the APIs through GLAD. Also loads and compiles our shader
 * programs. A negative integer is returned on failure, or 0 for success.
 */
static int bz_gles_init(struct bz_breezy *breezy)
{
	// Create the EGL display
	breezy->gl.display = eglGetPlatformDisplay(EGL_PLATFORM_GBM_KHR, breezy->gbm.device, nullptr);
	if (breezy->gl.display == EGL_NO_DISPLAY) {
		bz_gles_print_egl_error("eglGetPlatformDisplay()", eglGetError());
		return -1;
	}

	// Initialize the EGL display
	int major_egl_version;
	int minor_egl_version;
	if (!eglInitialize(breezy->gl.display, &major_egl_version, &minor_egl_version)) {
		bz_gles_print_egl_error("eglInitialize()", eglGetError());
		return -2;
	}
	bz_debug(BZ_LOG_GRAPHICS, "EGL initialized with version %d.%d",
		major_egl_version, minor_egl_version);

	// Bind to OpenGL ES
	if (!eglBindAPI(EGL_OPENGL_ES_API)) {
		bz_gles_print_egl_error("eglBindAPI()", eglGetError());
		return -3;
	}

	// Configure EGL
	const EGLint config_attributes[] = {
		EGL_SURFACE_TYPE, EGL_WINDOW_BIT,
		EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT,
		EGL_RED_SIZE, 8,
		EGL_GREEN_SIZE, 8,
		EGL_BLUE_SIZE, 8,
		EGL_ALPHA_SIZE, 0,
		EGL_DEPTH_SIZE, 16,
		EGL_STENCIL_SIZE, 8,
		EGL_NONE
	};
	EGLint num_configs;
	if (!eglChooseConfig(breezy->gl.display, config_attributes, &breezy->gl.config, 1, &num_configs)) {
		bz_gles_print_egl_error("eglChooseConfig()", eglGetError());
		return -4;
	}
	if (num_configs == 0) {
		bz_error(BZ_LOG_GRAPHICS, "No matching EGL configs found.");
		return -5;
	}

	// Create the EGL context
	const EGLint ctx_attrs[] = {
		EGL_CONTEXT_MAJOR_VERSION, 3,
		EGL_CONTEXT_MINOR_VERSION, 2,
		EGL_CONTEXT_OPENGL_DEBUG, EGL_FALSE, // "EGL_TRUE" for debugging.
		EGL_NONE
	};
	breezy->gl.context = eglCreateContext(breezy->gl.display, breezy->gl.config, EGL_NO_CONTEXT, ctx_attrs);
	if (breezy->gl.context == EGL_NO_CONTEXT) {
		bz_gles_print_egl_error("eglCreateContext()", eglGetError());
		return -6;
	}

	// Create the GBM surface
	breezy->gbm.surface = gbm_surface_create(
		breezy->gbm.device,
		breezy->drm.current_output->output_bounds.w,
		breezy->drm.current_output->output_bounds.h,
		GBM_FORMAT_XRGB8888,
		GBM_BO_USE_SCANOUT | GBM_BO_USE_RENDERING
	);
	if (breezy->gbm.surface == nullptr) {
		bz_error(BZ_LOG_GRAPHICS, "Failed to create GBM surface.");
		return -7;
	}

	// Create the EGL surface
	breezy->gl.surface = eglCreatePlatformWindowSurface(
		breezy->gl.display,
		breezy->gl.config,
		breezy->gbm.surface,
		nullptr
	);
	if (breezy->gl.surface == EGL_NO_SURFACE) {
		bz_gles_print_egl_error("eglCreatePlatformWindowSurface()", eglGetError());
		return -8;
	}

	if (!eglMakeCurrent(breezy->gl.display, breezy->gl.surface, breezy->gl.surface, breezy->gl.context)) {
		bz_gles_print_egl_error("eglMakeCurrent()", eglGetError());
		return -9;
	}

	// Load our OpenGL ES API through GLAD
	const int glad_version = gladLoadGLES2(eglGetProcAddress);
	if (glad_version == 0) {
		bz_error(BZ_LOG_GRAPHICS, "Failed to laod OpenGL ES via GLAD.");
		return -10;
	}
	bz_debug(BZ_LOG_GRAPHICS, "GLAD Version: %d.%d",
		GLAD_VERSION_MAJOR(glad_version), GLAD_VERSION_MINOR(glad_version));

	// Define some GLES configs
	glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
	bz_gles_create_unit_quad(breezy);
	bz_gles_init_compositor_cursor(breezy);

	// Create our "client shader program" for drawing connected clients
	GLuint program = bz_gles_create_client_shader_program();
	if (program == 0) {
		return -11;
	}
	breezy->gl.client_shader_program = program;

	bz_debug(BZ_LOG_GRAPHICS, "Successfully initialized GLES.");
	return 0;
}

/**
 * Verifies all necessary EGL extensions are installed and available. Returns 0 on success, or a
 * negative value on failure.
 */
static int bz_gles_load_egl_extensions(void)
{
	const char *extensions = eglQueryString(EGL_NO_DISPLAY, EGL_EXTENSIONS);
	bz_debug(BZ_LOG_GRAPHICS, "EGL Extensions: %s", extensions);

	// Make sure the necessary extension(s) exist
	int failure = 0;
	failure |= bz_gles_assert_extension(extensions, "EGL_KHR_platform_gbm");
	if (failure) return -1;

	return 0;
}

/**
 * Verifies all necessary GLES extensions are installed and available. Returns 0 on success, or a
 * negative value on failure.
 */
static int bz_gles_load_gles_extensions(void)
{
	GLint num_ext = 0;
	glGetIntegerv(GL_NUM_EXTENSIONS, &num_ext);
	for (uint32_t i = 0; i < num_ext; i++) {
		const GLubyte *extension = glGetStringi(GL_EXTENSIONS, i);
		bz_debug(BZ_LOG_GRAPHICS, "GLES Extension: %s", extension);
		// We only care about this one extension for now, so to keep this logic simple, just return
		//   when it's found.
		if (strstr((const char *)extension, "GL_EXT_texture_format_BGRA8888")) {
			return 0;
		}
	}

	// If we didn't return from the above loop, then we must be missing the extension we need.
	return -1;
}

static void bz_gles_create_unit_quad(struct bz_breezy *breezy)
{
	// VBO uses a unit quad, and just gets transformed at render time by both an output-level
	//   projection (to screen pixels) and surface-level projection (surface x/y,w/h).
	static GLfloat vertices[] = {
		// Position (xy)  // Texture (uv)
		0.0f, 0.0f,       0.0f, 0.0f, // Top left
		1.0f, 0.0f,       1.0f, 0.0f, // Top right
		0.0f, 1.0f,       0.0f, 1.0f, // Bottom left
		1.0f, 1.0f,       1.0f, 1.0f, // Bottom right
	};
	glGenBuffers(1, &breezy->gl.vbo);
	glBindBuffer(GL_ARRAY_BUFFER, breezy->gl.vbo);
	glBufferData(GL_ARRAY_BUFFER, sizeof(vertices), vertices, GL_STATIC_DRAW);
}

static void bz_gles_init_compositor_cursor(struct bz_breezy *breezy)
{
	struct bz_renderable *cursor = &breezy->gl.cursor;
	cursor->compositor_bounds.x = breezy->drm.current_output->compositor_bounds.w/2;
	cursor->compositor_bounds.y = breezy->drm.current_output->compositor_bounds.h/2;
	uint32_t *pixels;

	XcursorImage *img = XcursorLibraryLoadImage("left_ptr", "Adwaita", 24);
	if (img) {
		cursor->compositor_bounds.w = img->width;
		cursor->compositor_bounds.h = img->height;
		breezy->gl.cursor_offset.x = img->xhot;
		breezy->gl.cursor_offset.y = img->yhot;
		pixels = img->pixels;
	} else {
		cursor->compositor_bounds.w = 24;
		cursor->compositor_bounds.h = 24;
		breezy->gl.cursor_offset.x = 12;
		breezy->gl.cursor_offset.y = 12;

		pixels = calloc(cursor->compositor_bounds.w * cursor->compositor_bounds.h, sizeof(*pixels));
		for (int32_t row = 0; row < cursor->compositor_bounds.h; row++) {
			for (int32_t col = 0; col < cursor->compositor_bounds.w; col++) {
				pixels[row * cursor->compositor_bounds.w + col] = col < row ? 0xffff0000 : 0x00000000;
			}
		}
	}

	glGenTextures(1, &breezy->gl.cursor.texture);
	glBindTexture(GL_TEXTURE_2D, breezy->gl.cursor.texture);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	glTexImage2D(
		GL_TEXTURE_2D,
		0,
		GL_BGRA_EXT,
		cursor->compositor_bounds.w,
		cursor->compositor_bounds.h,
		0,
		GL_BGRA_EXT,
		GL_UNSIGNED_BYTE,
		pixels
	);

	if (img) {
		XcursorImageDestroy(img);
	} else {
		free(pixels);
	}
}

/**
 * Helper function that returns a value of "1" if the given extension name doesn't exist in the
 * provided extensionList, or "0" otherwise. The extensionList is a space-separated list of EGL
 * extensions.
 */
static int bz_gles_assert_extension(const char *extensionList, const char *extensionName)
{
	if (!strstr(extensionList, extensionName)) {
		bz_error(BZ_LOG_GRAPHICS, "Missing extension: %s", extensionName);
		return 1;
	}
	return 0;
}

/** Helper function that returns a human-readable string name for the given EGL error code. */
static char *bz_get_egl_error_text(const EGLint error)
{
	if (error == EGL_SUCCESS)             { return "EGL_SUCCESS"; } // Task failed successfully!
	if (error == EGL_NOT_INITIALIZED)     { return "EGL_NOT_INITIALIZED"; }
	if (error == EGL_BAD_ACCESS)          { return "EGL_BAD_ACCESS"; }
	if (error == EGL_BAD_ALLOC)           { return "EGL_BAD_ALLOC"; }
	if (error == EGL_BAD_ATTRIBUTE)       { return "EGL_BAD_ATTRIBUTE"; }
	if (error == EGL_BAD_CONTEXT)         { return "EGL_BAD_CONTEXT"; }
	if (error == EGL_BAD_CONFIG)          { return "EGL_BAD_CONFIG"; }
	if (error == EGL_BAD_CURRENT_SURFACE) { return "EGL_BAD_CURRENT_SURFACE"; }
	if (error == EGL_BAD_DISPLAY)         { return "EGL_BAD_DISPLAY"; }
	if (error == EGL_BAD_SURFACE)         { return "EGL_BAD_SURFACE"; }
	if (error == EGL_BAD_MATCH)           { return "EGL_BAD_MATCH"; }
	if (error == EGL_BAD_PARAMETER)       { return "EGL_BAD_PARAMETER"; }
	if (error == EGL_BAD_NATIVE_PIXMAP)   { return "EGL_BAD_NATIVE_PIXMAP"; }
	if (error == EGL_BAD_NATIVE_WINDOW)   { return "EGL_BAD_NATIVE_WINDOW"; }
	if (error == EGL_CONTEXT_LOST)        { return "EGL_CONTEXT_LOST"; }
	return "(unrecognized error code)";
}

/** Helper function that prints a formatted error for a given, failed EGL function call. */
static void bz_gles_print_egl_error(char *function_name, const EGLint error)
{
	bz_error(BZ_LOG_GRAPHICS, "Failed to call %s: %s",
		function_name, bz_get_egl_error_text(error));
}

/** Renders via OpenGL, and then swaps and commits our buffer to DRM. */
static void bz_gles_render_and_commit(void *data) {
	bz_debug(BZ_LOG_GRAPHICS, "Rendering!");
	struct bz_breezy *breezy = data;

	// No point in trying this render. We don't have any GBM buffers ready. This flag gets cleared
	//   when a buffer gets released.
	if (breezy->drm.retry_render_on_page_flip) {
		return;
	}

	// Only redraw if our buffer changed.
	if (!breezy->gl.is_dirty) { return; }
	breezy->gl.is_dirty = false;

	if (!gbm_surface_has_free_buffers(breezy->gbm.surface)) {
		bz_debug(BZ_LOG_GRAPHICS, "GBM surface has no free buffers.");
		breezy->drm.retry_render_on_page_flip = true;
		return;
	}

	// TODO: Support multiple outputs. We may want to provide "output" as a parameter to this fn?
	struct bz_active_output *output = breezy->window_mgmt.active_outputs->head->data;

	// -- Render time! --
	glViewport(0, 0, breezy->drm.current_output->output_bounds.w, breezy->drm.current_output->output_bounds.h);
	glClear(GL_COLOR_BUFFER_BIT);
	glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);

	glEnable(GL_BLEND);
	// glDisable(GL_BLEND); // TODO-dl??: Disable blend for full-screen windows. (actually, skip composition for those.)

	// Schedule a new render if we have active animations. Comes before animation processing so the
	//   screen doesn't get stuck displaying the final frame of the previous animation(s).
	if (output->current_space->active_animations->length > 0 ||
	(
		output->transitioning_space != nullptr &&
		output->transitioning_space->active_animations->length > 0
	)) {
		bz_graphics_schedule_render(breezy);
	}

	if (breezy->gl.vbo != 0) {
		bz_gles_render_background(breezy);   // First, render the desktop background,
		bz_gles_render_applications(breezy, output); // ...then the applications,
		bz_gles_render_cursor(breezy);       // ...and lastly put the cursor on the top.
	}

	// Buffer switcheroo
	eglSwapBuffers(breezy->gl.display, breezy->gl.surface);
	struct gbm_bo *bo = gbm_surface_lock_front_buffer(breezy->gbm.surface);
	const uint32_t fb_id = bz_drm_gbm_get_bo_fb(breezy, bo);

	// Scanout!
	int retval = 0;
	breezy->gbm.new_bo = bo;
	retval = (breezy->gbm.prev_bo == nullptr)
		? bz_drm_atomic_commit_initial(breezy, fb_id)
		: bz_drm_atomic_commit_recurring(breezy, fb_id);
	// (When the DRM page flip completes, "bz_drm_handle_pageflip()" is called, which releases
	//   the old buffer object.)

	if (retval != 0) {
		bz_error(BZ_LOG_GRAPHICS, "Failed to make an atomic commit.");
	}
}

static void bz_gles_render_background(struct bz_breezy *breezy)
{
	// Load our program
	GLuint client_program = breezy->gl.client_shader_program;
	glUseProgram(client_program);
	// ...our projection matrix
	GLint outputProj = glGetUniformLocation(client_program, "u_outputProj");
	glUniformMatrix3fv(outputProj, 1, GL_FALSE, breezy->drm.current_output->projection);
	// ...and our unit quad vbo
	glBindBuffer(GL_ARRAY_BUFFER, breezy->gl.vbo);
	glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), (void *)0);
	glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), (void *)(2 * sizeof(float)));
	glEnableVertexAttribArray(0);
	glEnableVertexAttribArray(1);

	// ...then render the background image fullscreen
	GLuint bg_tex = breezy->user_config.bg_texture;
	if (bg_tex != 0) {
		// Load our surface projection matrix
		bz_mat3 projection = {0};
		struct bz_rect *out_bounds = &breezy->drm.current_output->compositor_bounds;
		bz_fill_projection_matrix(projection,
			0, 0, 1, 1,
			out_bounds->x, out_bounds->y, out_bounds->w, out_bounds->h
		);
		GLint surfaceProj = glGetUniformLocation(client_program, "u_surfaceProj");
		glUniformMatrix3fv(surfaceProj, 1, GL_FALSE, projection);

		// Invert the buffer transformation
		bz_mat3 uv_proj = {0};
		bz_gles_build_uv_projection(uv_proj, false, 0, nullptr, nullptr, 1);
		GLint uvProjId = glGetUniformLocation(client_program, "u_surfaceUVProj");
		glUniformMatrix3fv(uvProjId, 1, GL_FALSE, uv_proj);

		// Prep the texture
		glActiveTexture(GL_TEXTURE0);
		glBindTexture(GL_TEXTURE_2D, bg_tex);
		GLint textureLocation = glGetUniformLocation(client_program, "u_texture");
		glUniform1i(textureLocation, 0); // "0" corresponds to "GL_TEXTURE0" above

		// Set our alpha to "fully opaque"
		GLint alphaLocation = glGetUniformLocation(client_program, "u_alpha");
		glUniform1f(alphaLocation, 1.0f);

		// Set our render size
		GLint sizeLocation = glGetUniformLocation(client_program, "u_size");
		glUniform2f(sizeLocation, out_bounds->w, out_bounds->h);

		// Set our corner radius
		GLint radiusLocation = glGetUniformLocation(client_program, "u_radius");
		glUniform1f(radiusLocation, 0.0f);

		// Render!
		glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
	}
}

static void bz_gles_render_applications(struct bz_breezy *breezy, struct bz_active_output *output)
{
	// Load our program
	GLuint client_program = breezy->gl.client_shader_program;
	glUseProgram(client_program);
	// ...our projection matrix
	GLint outputProj = glGetUniformLocation(client_program, "u_outputProj");
	glUniformMatrix3fv(outputProj, 1, GL_FALSE, breezy->drm.current_output->projection);
	// ...and our unit quad vbo
	glBindBuffer(GL_ARRAY_BUFFER, breezy->gl.vbo);
	glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), (void *)0);
	glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), (void *)(2 * sizeof(float)));
	glEnableVertexAttribArray(0);
	glEnableVertexAttribArray(1);

	// ...then render each activable surface
	if (output->transition_on_top) {
		bz_gles_render_workspace(breezy, output->current_space, client_program);
	}
	if (
		output->transitioning_space != nullptr &&
		output->transitioning_space->active_animations->length > 0
	) {
		bz_gles_render_workspace(breezy, output->transitioning_space, client_program);
	}
	if (!output->transition_on_top) {
		bz_gles_render_workspace(breezy, output->current_space, client_program);
	}
}

static void bz_gles_render_workspace(
	struct bz_breezy *breezy,
	struct bz_workspace *workspace,
	GLuint client_program
) {
	uint64_t current_time = bz_get_current_time_ms(); // Synchronizes the animations

	struct bz_surface *main_surface; bz_list_foreach(main_surface, workspace->activable_surfaces) {
		if (main_surface->role == BZ_SURF_ROLE_XDG_TOPLEVEL) {
			bz_recompute_physical_position(main_surface, current_time); // TODO-dl13: Cache to optimize..? and/or put after commit?
			bz_gles_render_surface(client_program, main_surface, breezy->user_config.tile_gap);
		}
	}
}

static void bz_gles_render_surface(GLuint client_program, struct bz_surface *surface, uint32_t corner_radius)
{
	// First, render each item in the surface stack.
	struct bz_surface *stack_item; bz_list_foreach(stack_item, surface->active_state->surface_stack) {
		if (stack_item == surface) {
			// Full-screen and non-toplevel windows get no radius
			uint32_t radius =
					surface->role != BZ_SURF_ROLE_XDG_TOPLEVEL ||
					surface->section == nullptr ||
					surface->section->parent == nullptr
				? 0 : corner_radius;
			bz_gles_draw_surface(client_program, stack_item, radius);
		} else {
			bz_gles_render_surface(client_program, stack_item, corner_radius);
		}
	}

	// Next, render each popup.
	struct bz_xdg_popup *popup; bz_list_foreach(popup, surface->popups) {
		bz_gles_render_surface(client_program, popup->wlsurface, corner_radius);
	}
}

static void bz_gles_draw_surface(GLuint client_program, struct bz_surface *surface, uint32_t corner_radius)
{
	struct bz_renderable renderable = surface->renderable;
	if (renderable.texture != 0 && surface->active_state->buffer != nullptr) {
		// Load our surface projection matrix
		bz_mat3 projection = {0};
		struct bz_rect *bounds = &renderable.render_bounds;
		bz_fill_projection_matrix(projection,
			0, 0, 1, 1,
			bounds->x, bounds->y, bounds->w, bounds->h
		);
		GLint surfaceProj = glGetUniformLocation(client_program, "u_surfaceProj");
		glUniformMatrix3fv(surfaceProj, 1, GL_FALSE, projection);

		// Invert the buffer transformation
		enum wl_output_transform transform = surface->active_state->transform;
		bz_mat3 uv_proj = {0};
		bz_gles_build_uv_projection(uv_proj,
			transform >= 4,
			2*BZ_PI - (transform & 3) * BZ_PI_2,
			surface->active_state->vp_source,
			surface->renderable.buffer_size,
			surface->active_state->scale
		);
		GLint uvProjId = glGetUniformLocation(client_program, "u_surfaceUVProj");
		glUniformMatrix3fv(uvProjId, 1, GL_FALSE, uv_proj);

		// Prep the texture
		glActiveTexture(GL_TEXTURE0);
		glBindTexture(GL_TEXTURE_2D, renderable.texture);
		GLint textureLocation = glGetUniformLocation(client_program, "u_texture");
		glUniform1i(textureLocation, 0); // "0" corresponds to "GL_TEXTURE0" above

		// Set our alpha
		GLint alphaLocation = glGetUniformLocation(client_program, "u_alpha");
		float opacity = renderable.opacity;
		if (!surface->appears_focused) { opacity *= 0.8f; }
		glUniform1f(alphaLocation, opacity);

		// Set our render size
		GLint sizeLocation = glGetUniformLocation(client_program, "u_size");
		glUniform2f(sizeLocation, bounds->w, bounds->h);

		// Set our corner radius
		GLint radiusLocation = glGetUniformLocation(client_program, "u_radius");
		glUniform1f(radiusLocation, corner_radius);

		// Render!
		glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
	}
}

static void bz_gles_render_cursor(struct bz_breezy *breezy)
{
	struct bz_renderable *cursor = nullptr;
	struct bz_rect_dbl *viewport = nullptr;
	struct bz_size *buff_size = nullptr;
	int32_t buff_scale = 1;
	if (breezy->window_mgmt.pointer_focus == nullptr) {
		cursor = &breezy->gl.cursor;
		cursor->render_bounds.x = cursor->compositor_bounds.x - breezy->gl.cursor_offset.x;
		cursor->render_bounds.y = cursor->compositor_bounds.y - breezy->gl.cursor_offset.x;
		cursor->render_bounds.w = cursor->compositor_bounds.w;
		cursor->render_bounds.h = cursor->compositor_bounds.h;
	} else {
		struct wl_resource *focused_surf = breezy->window_mgmt.pointer_focus->resource;
		struct wl_client *client = wl_resource_get_client(focused_surf);
		struct bz_client *client_data = wl_client_get_user_data(client);
		if (client_data->cursor_surface && client_data->cursor_surface->cursor) {
			cursor = &client_data->cursor_surface->renderable;
			cursor->render_bounds.x = cursor->compositor_bounds.x - client_data->cursor_surface->cursor->hotspot.x;
			cursor->render_bounds.y = cursor->compositor_bounds.y - client_data->cursor_surface->cursor->hotspot.y;
			cursor->render_bounds.w = cursor->compositor_bounds.w;
			cursor->render_bounds.h = cursor->compositor_bounds.h;
			viewport = client_data->cursor_surface->active_state->vp_source;
			buff_size = client_data->cursor_surface->renderable.buffer_size;
			buff_scale = client_data->cursor_surface->active_state->scale;
		}
	}
	if (cursor != nullptr && cursor->texture != 0) {
		// Load our program
		GLuint client_program = breezy->gl.client_shader_program;
		glUseProgram(client_program);
		// ...our output projection matrix
		GLint outputProj = glGetUniformLocation(client_program, "u_outputProj");
		glUniformMatrix3fv(outputProj, 1, GL_FALSE, breezy->drm.current_output->projection);
		// ...and our unit quad vbo
		glBindBuffer(GL_ARRAY_BUFFER, breezy->gl.vbo);
		glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), (void *)0);
		glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), (void *)(2 * sizeof(float)));
		glEnableVertexAttribArray(0);
		glEnableVertexAttribArray(1);

		// Load our surface projection matrix
		bz_mat3 projection = {0};
		struct bz_rect *bounds = &cursor->render_bounds;
		bz_fill_projection_matrix(projection,
			0, 0, 1, 1,
			bounds->x, bounds->y, bounds->w, bounds->h
		);
		GLint surfaceProj = glGetUniformLocation(client_program, "u_surfaceProj");
		glUniformMatrix3fv(surfaceProj, 1, GL_FALSE, projection);

		// Invert the buffer transformation
		bz_mat3 transform = {0}; bz_gles_build_uv_projection(transform, false, 0, viewport, buff_size, buff_scale);
		GLint uvProj = glGetUniformLocation(client_program, "u_surfaceUVProj");
		glUniformMatrix3fv(uvProj, 1, GL_FALSE, transform);

		// Prep the texture
		glActiveTexture(GL_TEXTURE0);
		glBindTexture(GL_TEXTURE_2D, cursor->texture);
		GLint textureLocation = glGetUniformLocation(client_program, "u_texture");
		glUniform1i(textureLocation, 0); // "0" corresponds to "GL_TEXTURE0" above

		// Set our alpha to "fully opaque"
		GLint alphaLocation = glGetUniformLocation(client_program, "u_alpha");
		glUniform1f(alphaLocation, 1.0f);

		// Set our render size
		GLint sizeLocation = glGetUniformLocation(client_program, "u_size");
		glUniform2f(sizeLocation, bounds->w, bounds->h);

		// Set our corner radius
		GLint radiusLocation = glGetUniformLocation(client_program, "u_radius");
		glUniform1f(radiusLocation, 0.0f);

		// Render!
		glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
	}
}

static void bz_gles_build_uv_projection(bz_mat3 result, bool flip, double radians, struct bz_rect_dbl *viewport, struct bz_size *buff_size, int32_t buff_scale)
{
	// First, our flip/rotation matrix
	bz_mat3 vflip = {0};     bz_fill_projection_matrix(vflip, 0, 0, 1, 1, 0, 0, flip ? -1 : 1, 1);
	bz_mat3 rotate = {0};    bz_fill_rotation_matrix(rotate, radians);
	bz_mat3 transform = {0}; bz_multiply_matrices(transform, vflip, rotate);

	// Need our result matrix to apply the transform around the origin, so multiply through
	//   something that shifts it up/left by half size, then back down/right by half size.
	bz_mat3 negshift = {0};  bz_fill_projection_matrix(negshift, 0, 0, 1, 1, -0.5, -0.5, 1, 1);
	bz_mat3 posshift = {0};  bz_fill_projection_matrix(posshift, 0, 0, 1, 1, 0.5, 0.5, 1, 1);
	// Multiply them out! ([vp *] pos * transform * neg)
	bz_mat3 translated_neg = {0};
	bz_mat3 translated_pos = {0};

	if (viewport != nullptr && buff_size != nullptr) {
		bz_mat3 vp = {0}; bz_fill_projection_matrix(vp,
			0, 0, 1, 1,
			(viewport->x) / (buff_size->w/buff_scale),
			(viewport->y) / (buff_size->h/buff_scale),
			(viewport->w) / (buff_size->w/buff_scale),
			(viewport->h) / (buff_size->h/buff_scale)
		);

		bz_multiply_matrices(translated_neg, transform, negshift);
		bz_multiply_matrices(translated_pos, posshift, translated_neg);
		bz_multiply_matrices(result, vp, translated_pos);
	} else {
		bz_multiply_matrices(translated_neg, transform, negshift);
		bz_multiply_matrices(result, posshift, translated_neg);
	}
}

static GLuint bz_gles_create_client_shader_program(void)
{
	// Compile our shaders
	GLuint client_vert_shader = compile_shader(GL_VERTEX_SHADER,   CLIENT_VERT_SRC);
	GLuint client_frag_shader = compile_shader(GL_FRAGMENT_SHADER, CLIENT_FRAG_SRC);

	// Create/link our OpenGL program
	GLuint client_shader_program = glCreateProgram();
	glAttachShader(client_shader_program, client_vert_shader);
	glAttachShader(client_shader_program, client_frag_shader);
	glLinkProgram(client_shader_program);

	GLint status;
	glGetProgramiv(client_shader_program, GL_LINK_STATUS, &status);
	if (status == GL_FALSE) {
		char message[512];
		glGetProgramInfoLog(client_shader_program, 512, nullptr, message);
		bz_error(BZ_LOG_GRAPHICS, "Shader link error: %s", message);
		return 0;
	}

	glDeleteShader(client_vert_shader);
	glDeleteShader(client_frag_shader);

	return client_shader_program;
}

static GLuint compile_shader(GLenum type, const char *code)
{
	// Create / compile the shader
	GLuint shader = glCreateShader(type);
	glShaderSource(shader, 1, &code, NULL);
	glCompileShader(shader);

	// Error checking / handling
	GLint status;
	glGetShaderiv(shader, GL_COMPILE_STATUS, &status);
	if (status == GL_FALSE) {
		// It failed, so print the latest message from the OpenGL shader log
		char message[512];
		glGetShaderInfoLog(shader, 512, NULL, message);
		bz_error(BZ_LOG_GRAPHICS, "Shader error: %s", message);
	}

	// It all worked, return the goods!
	return shader;
}


// =================================================================================================
//  Exposed API
// -------------------------------------------------------------------------------------------------

/**
 * Initializes our rendering pipeline by verifying the necessary EGL extensions exist, establishing
 * our DRM resource pipeline, and initializing EGL with OpenGL ES.
 *
 * Returns 0 on success, or a negative value on failure.
 *
 * During the application's final cleanup, the calling code is expected to call
 * "bz_graphics_cleanup()" to free and release all DRM-related resources whether this function
 * returned successfully or not.
 */
int bz_graphics_initialize(struct bz_breezy *breezy) {
	// Make sure our EGL extensions are available
	int retval = bz_gles_load_egl_extensions();
	if (retval != 0) {
		bz_error(BZ_LOG_GRAPHICS, "Failed to load EGL extensions. Code: %d", retval);
		return -1;
	}

	// Open our DRM device / graphics card, and claim master
	// TODO: Swap this out to choose a graphics device more intelligently with udev.
	breezy->drm.device_id = bz_seat_open_device(breezy, "/dev/dri/card1", &breezy->drm.fd);
	if (breezy->drm.fd < 0) {
		bz_error(BZ_LOG_GRAPHICS, "Failed to open DRM device.");
		return -2;
	}
	bz_debug(BZ_LOG_GRAPHICS, "Successfully opened DRM device.");

	// (Make sure we're master)
	if (!drmIsMaster(breezy->drm.fd)) {
		bz_error(BZ_LOG_GRAPHICS, "Failed to claim DRM master.");
		return -3;
	}
	bz_debug(BZ_LOG_GRAPHICS, "Successfully claimed DRM master.");

	retval = bz_drm_init(breezy);
	if (retval != 0) {
		bz_error(BZ_LOG_GRAPHICS, "Failed to initialize DRM. Code: %d", retval);
		return -4;
	}
	bz_debug(BZ_LOG_GRAPHICS, "Successfully initialized DRM resources.");

	retval = bz_gles_init(breezy);
	if (retval != 0) {
		bz_error(BZ_LOG_GRAPHICS, "Failed to initialize GLES. Code: %d", retval);
		return -5;
	}
	bz_debug(BZ_LOG_GRAPHICS, "Successfully initialized EGL/GLES.");

	retval = bz_gles_load_gles_extensions();
	if (retval != 0) {
		bz_error(BZ_LOG_GRAPHICS, "Failed to load GLES extensions. Code: %d", retval);
		return -6;
	}

	bz_info(BZ_LOG_GRAPHICS, "Successfully initialized our graphics system.");
	return 0;
}

/**
 * Schedules a render if one is not already scheduled. There's no danger to calling this repeatedly.
 */
void bz_graphics_schedule_render(struct bz_breezy *breezy)
{
	// Only schedule if we're not already scheduled
	if (!breezy->is_terminating &&
		breezy->wayland.display &&
		!breezy->drm.retry_render_on_page_flip &&
		!breezy->gl.is_dirty
	) {
		bz_debug(BZ_LOG_GRAPHICS, "Scheduling render.");
		breezy->gl.is_dirty = true;
		struct wl_event_loop *evt_loop = wl_display_get_event_loop(breezy->wayland.display);
		wl_event_loop_add_idle(evt_loop, bz_gles_render_and_commit, breezy);
	}
}

/**
 * Does the final tear-down our graphics system, destroying or clearing all values that may have
 * been initialized. It's safe (and expected) to call this even if initialization failed, and is
 * expected to call this when the application is terminated. No guarantees are made around trying
 * to re-initialize the graphics system after calling this cleanup function.
 */
void bz_graphics_cleanup(struct bz_breezy *breezy) {
	bz_debug(BZ_LOG_GRAPHICS, "Cleaning up bz_graphics.");

	// -- GLES --
	if (breezy->gl.vbo != 0) {
		glDeleteBuffers(1, &breezy->gl.vbo);
	}
	if (breezy->gl.client_shader_program != 0) {
		glDeleteProgram(breezy->gl.client_shader_program);
	}

	// -- EGL --
	if (breezy->gl.display != nullptr) {
		eglMakeCurrent(breezy->gl.display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
	}
	if (breezy->gl.context) {
		eglDestroyContext(breezy->gl.display, breezy->gl.context);
		breezy->gl.context = nullptr;
	}
	if (breezy->gl.surface != nullptr) {
		eglDestroySurface(breezy->gl.display, breezy->gl.surface);
		breezy->gl.surface = nullptr;
	}
	if (breezy->gl.display && !eglTerminate(breezy->gl.display)) {
		bz_gles_print_egl_error("eglTerminate()", eglGetError());
	}
	breezy->gl.display = nullptr;
	if (!eglReleaseThread()) {
		bz_gles_print_egl_error("eglReleaseThread()", eglGetError());
	}

	// -- GBM --
	if (breezy->gbm.surface != nullptr && breezy->gbm.prev_bo != nullptr) {
		gbm_surface_release_buffer(breezy->gbm.surface, breezy->gbm.prev_bo);
		breezy->gbm.prev_bo = nullptr;
	}
	if (breezy->gbm.surface != nullptr) {
		gbm_surface_destroy(breezy->gbm.surface);
		breezy->gbm.surface = nullptr;
	}
	if (breezy->gbm.device != nullptr) {
		gbm_device_destroy(breezy->gbm.device);
		breezy->gbm.device = nullptr;
	}

	// -- DRM --
	if (breezy->drm.current_output != nullptr) {
		free(breezy->drm.current_output->name);
		free(breezy->drm.current_output->description);
		free(breezy->drm.current_output->make);
		free(breezy->drm.current_output->model);
		free(breezy->drm.current_output);
	}
	if (breezy->drm.plane_id != 0) {
		bz_drm_clear_plane(breezy);
	}
	if (breezy->drm.mode_blob_id != 0 && breezy->drm.fd != -1) {
		drmModeDestroyPropertyBlob(breezy->drm.fd, breezy->drm.mode_blob_id);
		breezy->drm.mode_blob_id = 0;
	}
	if (breezy->drm.device_id != -1) {
		bz_seat_close_device(breezy, breezy->drm.device_id);
		breezy->drm.device_id = -1;
		breezy->drm.fd = -1;
	}

	bz_debug(BZ_LOG_GRAPHICS, "DRM clean-up complete!");
}

/** Handles a pending DRM event. This should only be called when there are events pending. */
int bz_graphics_handle_drm_event(int /*fd*/, uint32_t /*mask*/, void *data)
{
	struct bz_breezy *breezy = data;
	bz_debug(BZ_LOG_GRAPHICS, "Handling drm_fd event.");
	drmEventContext drm_event_context = {
		.version = DRM_EVENT_CONTEXT_VERSION,
		.page_flip_handler = bz_drm_handle_pageflip,
	};
	drmHandleEvent(breezy->drm.fd, &drm_event_context);

	return 0;
}

/**
 * Turns on all of our DRM settings whenever we reclaim DRM master. Returns the value of submitting
 * the atomic commit.
 */
int bz_graphics_activate(struct bz_breezy *breezy)
{
	// Restore our latest, saved settings from our most recent framebuffer
	if (breezy->gbm.prev_bo != nullptr) {
		const uint32_t fb_id = bz_drm_gbm_get_bo_fb(breezy, breezy->gbm.prev_bo);
		return bz_drm_atomic_commit_initial(breezy, fb_id);
	}
	return 0;
}

/**
 * Clears all of our DRM settings whenever we give up DRM master. Returns the value of submitting
 * the atomic commit.
 */
int bz_graphics_deactivate(struct bz_breezy *breezy)
{
	drmModeAtomicReq *req = drmModeAtomicAlloc();

	// Clear CRTC properties
	drmModeAtomicAddProperty(req, breezy->drm.crtc_id, prop_id_lookup.crtc_active, 0);
	drmModeAtomicAddProperty(req, breezy->drm.crtc_id, prop_id_lookup.crtc_mode_id, 0);
	// Clear framebuffer properties FOR ALL PLANES
	drmModeAtomicAddProperty(req, breezy->drm.plane_id, prop_id_lookup.plane_fb_id, 0);
	drmModeAtomicAddProperty(req, breezy->drm.plane_id, prop_id_lookup.plane_crtc_id, 0);

	const int retVal = drmModeAtomicCommit(breezy->drm.fd, req, DRM_MODE_ATOMIC_ALLOW_MODESET, breezy);
	drmModeAtomicFree(req);

	return retVal;
}

/** (Exposed as "public" for testing purposes only.) */
void bz_graphics_process_frame_callbacks(struct bz_surface *surface, uint32_t timestamp)
{
	// First, process the callbacks for each item in the surface stack.
	struct bz_surface *stack_item; bz_list_foreach(stack_item, surface->active_state->surface_stack) {
		if (stack_item == surface) {
			// TODO-dl14: Only emit for surfaces that are visible.
			struct wl_resource *curr_cb;
			bz_list_foreach(curr_cb, stack_item->active_state->frame_callbacks) {
				wl_callback_send_done(curr_cb, timestamp);
				wl_resource_destroy(curr_cb);
			}
			bz_list_clear(stack_item->active_state->frame_callbacks, nullptr);
		} else {
			bz_graphics_process_frame_callbacks(stack_item, timestamp);
		}
	}

	// Next, process the callbacks for each popup.
	struct bz_xdg_popup *popup; bz_list_foreach(popup, surface->popups) {
		bz_graphics_process_frame_callbacks(popup->wlsurface, timestamp);
	}
}
