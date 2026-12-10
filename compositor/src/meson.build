
wl_mod = import('wayland')

# Import the XDG Shell protocol extension
xdg_shell_xml = wl_mod.find_protocol('xdg-shell')
xdg_shell_code = wl_mod.scan_xml(
    xdg_shell_xml,
    client: false,
    server: true,
    public: false,
    include_core_only: false)

# Import the XDG Output protocol extension
xdg_output_xml = wl_mod.find_protocol('xdg-output', state: 'unstable', version: 1)
xdg_output_code = wl_mod.scan_xml(
    xdg_output_xml,
    client: false,
    server: true,
    public: false,
    include_core_only: false)

# Import the XDG Decoration protocol extension
xdg_decoration_xml = wl_mod.find_protocol('xdg-decoration', state: 'unstable', version: 1)
xdg_decoration_code = wl_mod.scan_xml(
    xdg_decoration_xml,
    client: false,
    server: true,
    public: false,
    include_core_only: false)

# Import the WP Viewporter protocol extension
viewporter_xml = wl_mod.find_protocol('viewporter')
viewporter_code = wl_mod.scan_xml(
    viewporter_xml,
    client: false,
    server: true,
    public: false,
    include_core_only: false)

# Import the WP Fractional Scale protocol extension
fractional_scale_xml = wl_mod.find_protocol('fractional-scale', state: 'staging', version: 1)
fractional_scale_code = wl_mod.scan_xml(
    fractional_scale_xml,
    client: false,
    server: true,
    public: false,
    include_core_only: false)

# Build our library/dependency
bz_main_lib = static_library(
    'breezy-main',
    sources: [
        './bz_seat.c',
        './bz_graphics.c',
        './bz_input.c',
        './bz_user_configuration.c',
        './bz_wayland.c',
        './bz_window_management.c',
        './gles2.c',
        './wayland/bz_wl_display.c',
        './wayland/bz_wl_devices.c',
        './wayland/bz_wp_fractional_scale.c',
        './wayland/bz_wp_viewporter.c',
        './wayland/bz_xdg_decoration.c',
        './wayland/bz_xdg_output.c',
        './wayland/bz_xdg_shell.c',
        xdg_output_code,
        xdg_decoration_code,
        xdg_shell_code,
        viewporter_code,
        fractional_scale_code,
    ],
    include_directories: compositor_inc,
    dependencies: [
        dependency('libseat'),
        dependency('libdrm'),
        dependency('gbm'),
        dependency('egl'),
        dependency('libudev'),
        dependency('libinput'),
        dependency('xkbcommon'),
        dependency('wayland-server'),
        dependency('libdisplay-info'),
        dependency('xcursor'),
        stb_dep,
        bz_utils_dep,
    ])
bz_main_dep = declare_dependency(link_with: bz_main_lib, include_directories: compositor_inc)
