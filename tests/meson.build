gst_check_dep = dependency('gstreamer-check-1.0', version : '>= 1.16')

check_alphapack = executable('check_alphapack',
  sources : ['check_alphapack.c'],
  dependencies : [gst_dep, gst_base_dep, gst_video_dep, gst_check_dep],
)

test_env = environment()
test_env.prepend('GST_PLUGIN_PATH', meson.project_build_root())

test('check_alphapack', check_alphapack,
  env : test_env,
  depends : gstalphapack_plugin,
)
