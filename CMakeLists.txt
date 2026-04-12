cmake_minimum_required(VERSION 3.14)
project(gst-alphapack C)

if(WIN32)
  if(NOT DEFINED ENV{GSTREAMER_1_0_ROOT_MSVC_X86_64})
    message(FATAL_ERROR "Set GSTREAMER_1_0_ROOT_MSVC_X86_64 to your GStreamer MSVC SDK root")
  endif()

  set(GST_ROOT "$ENV{GSTREAMER_1_0_ROOT_MSVC_X86_64}")
  set(GST_PLUGIN_DIR "${GST_ROOT}/lib/gstreamer-1.0")
  set(GST_INCLUDE_DIRS
    "${GST_ROOT}/include/gstreamer-1.0"
    "${GST_ROOT}/include/glib-2.0"
    "${GST_ROOT}/lib/glib-2.0/include"
  )
  set(GST_LIBRARIES
    gstreamer-1.0
    gstbase-1.0
    gstvideo-1.0
    gobject-2.0
    glib-2.0
  )
  link_directories("${GST_ROOT}/lib")
else()
  if(NOT PKG_CONFIG_EXECUTABLE OR NOT EXISTS "${PKG_CONFIG_EXECUTABLE}")
    if(DEFINED ENV{PKG_CONFIG} AND EXISTS "$ENV{PKG_CONFIG}")
      set(PKG_CONFIG_EXECUTABLE "$ENV{PKG_CONFIG}" CACHE FILEPATH "pkg-config path" FORCE)
    endif()
  endif()

  find_package(PkgConfig REQUIRED)
  pkg_check_modules(GST      REQUIRED gstreamer-1.0>=1.16)
  pkg_check_modules(GST_BASE REQUIRED gstreamer-base-1.0>=1.16)
  pkg_check_modules(GST_VIDEO REQUIRED gstreamer-video-1.0>=1.16)

  execute_process(
    COMMAND ${PKG_CONFIG_EXECUTABLE} --variable=pluginsdir gstreamer-1.0
    OUTPUT_VARIABLE GST_PLUGIN_DIR
    OUTPUT_STRIP_TRAILING_WHITESPACE
  )
  if(NOT GST_PLUGIN_DIR)
    set(GST_PLUGIN_DIR "/usr/lib/gstreamer-1.0")
  endif()
  list(APPEND GST_INCLUDE_DIRS ${GST_BASE_INCLUDE_DIRS} ${GST_VIDEO_INCLUDE_DIRS})
  list(APPEND GST_LIBRARIES ${GST_BASE_LIBRARIES} ${GST_VIDEO_LIBRARIES})
endif()

message(STATUS "GStreamer plugin dir: ${GST_PLUGIN_DIR}")

add_library(gstalphapack MODULE gstalphapack.c)

# GStreamer plugins have no "lib" prefix
set_target_properties(gstalphapack PROPERTIES PREFIX "")

target_include_directories(gstalphapack PRIVATE
  ${GST_INCLUDE_DIRS}
  ${GST_BASE_INCLUDE_DIRS}
  ${GST_VIDEO_INCLUDE_DIRS}
)

target_compile_options(gstalphapack PRIVATE
  ${GST_CFLAGS}
  -DGST_USE_UNSTABLE_API
)

target_link_libraries(gstalphapack
  ${GST_LIBRARIES}
  ${GST_BASE_LIBRARIES}
  ${GST_VIDEO_LIBRARIES}
)

install(TARGETS gstalphapack LIBRARY DESTINATION ${GST_PLUGIN_DIR})
