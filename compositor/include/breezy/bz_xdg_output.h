#ifndef BZ_XDG_OUTPUT_H
#define BZ_XDG_OUTPUT_H
// #################################################################################################

#include <stdint.h>

#include <wayland-server.h>


// -- zxdg_output_manager_v1 --

void bz_zxdg_output_manager_v1_constructor(struct wl_client *client, void *data, uint32_t version, uint32_t id);


// #################################################################################################
#endif