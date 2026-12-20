project(
  'quux',
  ['c', 'cpp'],
  version: '0.0.1',
  meson_version: '>= 1.8.0',
  default_options: [
    'warning_level=3',
    'cpp_std=c++23',
    'buildtype=debugoptimized',
    'default_library=static',
  ],
)
cmake = import('cmake')

wl_mod = import('wayland')
wl_client_dep = dependency('wayland-client')

# Locate xdg-shell.xml from the system's wayland-protocols installation
xdg_shell_xml = wl_mod.find_protocol('xdg-shell')
xdg_decoration_xml = wl_mod.find_protocol('xdg-decoration', state: 'unstable', version: 1)

# Generate xdg-shell-protocol.c and xdg-shell-client-protocol.h
xdg_shell = wl_mod.scan_xml(xdg_shell_xml)
xdg_decoration = wl_mod.scan_xml(xdg_decoration_xml)

nographicsapi_opt_var = cmake.subproject_options()
nographicsapi_opt_var.add_cmake_defines(
  {
    'BUILD_SHARED_LIBS': false,
    'ENABLE_TESTS': false,
    'CMAKE_SYSTEM_NAME': 'Linux',
    'CMAKE_SYSTEM_PROCESSOR': 'x86_64',
    'CMAKE_C_COMPILER_ID': 'Clang',
    'CMAKE_CXX_COMPILER_ID': 'Clang',
    'CMAKE_CXX_COMPILE_FEATURES': 'cxx_std_11;cxx_std_14;cxx_std_17;cxx_std_20',
  },
)

nographicsapi_subproj = cmake.subproject('NoGraphicsAPI', options: nographicsapi_opt_var)
nographicsapi_dep = nographicsapi_subproj.dependency('NoGraphicsAPI')
nographicsapi_allocators_dep = nographicsapi_subproj.dependency('NoGraphicsAPIUtility_allocators')
nographicsapi_textures_dep = nographicsapi_subproj.dependency('NoGraphicsAPIUtility_textures')
nographicsapi_uploads_dep = nographicsapi_subproj.dependency('NoGraphicsAPIUtility_uploads')

sdl3_dep = dependency('sdl3', fallback: ['sdl3', 'sdl3_dep'])
vulkan_dep = dependency('vulkan')

py_mod = import('python')
py = py_mod.find_installation('python3')

compile_shader_script = files('tools/compile_shader.py')

NOGRAPHICSAPI_SHADER_EXTENSION = 'shader'

project_shader_root = meson.project_source_root()
nographicsapi_shader_root = meson.project_source_root() / 'subprojects/NoGraphicsAPI/include'
nographicsapi_utility_shader_root = meson.project_source_root() / 'subprojects/NoGraphicsAPI/utility/include'

vulkan_shader_root = vulkan_dep.get_variable('includedir')

slangc = find_program('slangc', required: true)
slangc_path = slangc.full_path()

spirv_val = find_program('spirv-val', required: true)
spirv_val_path = spirv_val.full_path()

generated_vertex_shader = custom_target(
  'generate-vertex-shader',
  input: 'cube.slang',
  output: 'cube.vert.shader',
  depfile: 'cube.vert.shader.d',
  command: [
    py,
    compile_shader_script,
    '@INPUT@',
    '-o', '@OUTPUT@',
    '--entry', 'vertexMain',
    '--stage', 'vertex',
    f'--slang', f'@slangc_path@',
    f'--spirv-val', f'@spirv_val_path@',
    '--depfile', '@DEPFILE@',
    '--', f'-I@project_shader_root@',
    f'-I@nographicsapi_shader_root@',
    f'-I@vulkan_shader_root@',
    f'-I@nographicsapi_utility_shader_root@',
  ],
)

generated_fragment_shader = custom_target(
  'generate-fragment-shader',
  input: 'cube.slang',
  output: 'cube.frag.shader',
  depfile: 'cube.frag.shader.d',
  command: [
    py,
    compile_shader_script,
    '@INPUT@',
    '-o', '@OUTPUT@',
    '--entry', 'fragmentMain',
    '--stage', 'fragment',
    f'--slang', f'@slangc_path@',
    f'--spirv-val', f'@spirv_val_path@',
    '--depfile', '@DEPFILE@',
    '--', f'-I@project_shader_root@',
    f'-I@nographicsapi_shader_root@',
    f'-I@vulkan_shader_root@',
    f'-I@nographicsapi_utility_shader_root@',
  ],
)

fs = import('fs')

generated_texture = fs.copyfile('lunarg_logo_256x256.rgba8')

dependencies = [
  sdl3_dep,
  vulkan_dep,
  wl_client_dep,
  nographicsapi_dep,
  nographicsapi_allocators_dep,
  nographicsapi_textures_dep,
  nographicsapi_uploads_dep,
]

cc = meson.get_compiler('c') # or 'cpp' for C++

if host_machine.cpu_family() in ['x86', 'x86_64']
  if cc.get_argument_syntax() == 'msvc'
    simd_args = cc.get_supported_arguments(['/arch:AVX2'])
  else
    simd_args = cc.get_supported_arguments(['-mavx2', '-mfma'])
  endif

  add_project_arguments(simd_args, language: ['c', 'cpp'])
endif

sources = [
  'quux.cpp',
  xdg_shell,
  xdg_decoration,
  'imgui/imgui_demo.cpp',
  'imgui/imgui_draw.cpp',
  'imgui/imgui_tables.cpp',
  'imgui/imgui_widgets.cpp',
  'imgui/imgui.cpp',
  'imgui_impl_nographicsapi.cpp',
]

exe = executable(
  'quux',
  sources,
  install: true,
  dependencies: dependencies,
  link_depends: [generated_vertex_shader, generated_fragment_shader, generated_texture],
)

test('basic', exe)
