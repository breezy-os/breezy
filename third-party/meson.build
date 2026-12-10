
# Configure Unity as a dependency
unity_inc = include_directories('unity')
unity_lib = static_library('unity', 'unity/unity.c', include_directories: unity_inc)
unity_dep = declare_dependency(link_with: unity_lib, include_directories: unity_inc)

# Configure FFF as a dependency
fff_dep = declare_dependency(include_directories: include_directories('fff'))

# Configure STB as a dependency
stb_inc = include_directories('stb', is_system: true)
stb_lib = static_library(
    'stb',
    'stb/stb.c',
    include_directories: stb_inc,
    override_options: ['warning_level=0'],
    c_args: cc.get_supported_arguments('-w'),
)
stb_dep = declare_dependency(link_with: stb_lib, include_directories: stb_inc)
