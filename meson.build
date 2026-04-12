project('gst-alphapack', 'c',
  version : '1.2.0',
  license : 'LGPL',
  default_options : [
    'c_std=c99',
    'warning_level=2',
  ]
)

gst_dep      = dependency('gstreamer-1.0',       version : '>= 1.16')
gst_base_dep = dependency('gstreamer-base-1.0',  version : '>= 1.16')
gst_video_dep= dependency('gstreamer-video-1.0', version : '>= 1.16')

# Plugin install dir: drop next to the distro plugins
plugin_dir = gst_dep.get_variable('pluginsdir', default_value : '/usr/lib/gstreamer-1.0')

gstalphapack_plugin = shared_library('gstalphapack',
  sources : [
    'gstalphapack.c',
  ],
  dependencies : [gst_dep, gst_base_dep, gst_video_dep],
  install : true,
  install_dir : plugin_dir,
  name_prefix : '',          # GStreamer convention: no "lib" prefix
  c_args : [
    '-DGST_USE_UNSTABLE_API',
    '-DHAVE_CONFIG_H',
  ],
)

subdir('tests')

# Optional: pkg-config file so others can find the plugin
# (not strictly needed for a plugin – they're found via gst-registry)
