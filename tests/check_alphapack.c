#include <gst/check/gstcheck.h>
#include <gst/check/gstharness.h>
#include <gst/gst.h>
#include <string.h>

static GstBuffer *
make_pattern_buffer (gsize size)
{
  GstBuffer *buffer = gst_buffer_new_allocate (NULL, size, NULL);
  GstMapInfo map;
  gsize i;

  fail_unless (gst_buffer_map (buffer, &map, GST_MAP_WRITE));
  for (i = 0; i < size; i++)
    map.data[i] = (guint8) ((i * 37 + 19) & 0xff);
  gst_buffer_unmap (buffer, &map);

  return buffer;
}

static void
assert_buffer_equal (GstBuffer *expected, GstBuffer *actual)
{
  GstMapInfo a, b;

  fail_unless_equals_uint64 (gst_buffer_get_size (expected),
      gst_buffer_get_size (actual));
  fail_unless (gst_buffer_map (expected, &a, GST_MAP_READ));
  fail_unless (gst_buffer_map (actual, &b, GST_MAP_READ));
  fail_unless (memcmp (a.data, b.data, a.size) == 0);
  gst_buffer_unmap (expected, &a);
  gst_buffer_unmap (actual, &b);
}

GST_START_TEST (test_rgba_roundtrip)
{
  const gint width = 160;
  const gint height = 90;
  GstHarness *h = gst_harness_new_parse (
      "alphapack ! capsfilter caps=video/x-raw,format=RGBA ! "
      "alphaunpack ! capsfilter caps=video/x-raw,format=RGBA");
  GstBuffer *in = make_pattern_buffer ((gsize) width * height * 4);
  GstBuffer *out;

  gst_harness_set_src_caps_str (h,
      "video/x-raw,format=RGBA,width=160,height=90,framerate=30/1");
  fail_unless_equals_int (gst_harness_push (h, gst_buffer_ref (in)), GST_FLOW_OK);
  out = gst_harness_pull (h);
  fail_unless (out != NULL);
  assert_buffer_equal (in, out);

  gst_buffer_unref (out);
  gst_buffer_unref (in);
  gst_harness_teardown (h);
}
GST_END_TEST;

GST_START_TEST (test_ayuv_roundtrip)
{
  const gint width = 160;
  const gint height = 90;
  GstHarness *h = gst_harness_new_parse (
      "alphapack ! capsfilter caps=video/x-raw,format=Y444 ! "
      "alphaunpack ! capsfilter caps=video/x-raw,format=AYUV");
  GstBuffer *in = make_pattern_buffer ((gsize) width * height * 4);
  GstBuffer *out;

  gst_harness_set_src_caps_str (h,
      "video/x-raw,format=AYUV,width=160,height=90,framerate=30/1");
  fail_unless_equals_int (gst_harness_push (h, gst_buffer_ref (in)), GST_FLOW_OK);
  out = gst_harness_pull (h);
  fail_unless (out != NULL);
  assert_buffer_equal (in, out);

  gst_buffer_unref (out);
  gst_buffer_unref (in);
  gst_harness_teardown (h);
}
GST_END_TEST;

GST_START_TEST (test_vuya_roundtrip)
{
  const gint width = 160;
  const gint height = 90;
  GstHarness *h = gst_harness_new_parse (
      "alphapack ! capsfilter caps=video/x-raw,format=Y444 ! "
      "alphaunpack ! capsfilter caps=video/x-raw,format=VUYA");
  GstBuffer *in = make_pattern_buffer ((gsize) width * height * 4);
  GstBuffer *out;

  gst_harness_set_src_caps_str (h,
      "video/x-raw,format=VUYA,width=160,height=90,framerate=30/1");
  fail_unless_equals_int (gst_harness_push (h, gst_buffer_ref (in)), GST_FLOW_OK);
  out = gst_harness_pull (h);
  fail_unless (out != NULL);
  assert_buffer_equal (in, out);

  gst_buffer_unref (out);
  gst_buffer_unref (in);
  gst_harness_teardown (h);
}
GST_END_TEST;

GST_START_TEST (test_invalid_odd_height_rejected)
{
  GstHarness *h = gst_harness_new_parse ("alphaunpack");
  GstBuffer *in = make_pattern_buffer ((gsize) 160 * 181 * 3);

  gst_harness_set_src_caps_str (h,
      "video/x-raw,format=RGB,width=160,height=181,framerate=30/1");
  fail_unless (gst_harness_push (h, in) != GST_FLOW_OK);

  gst_harness_teardown (h);
}
GST_END_TEST;

GST_START_TEST (test_invalid_yuv_to_rgb_rejected)
{
  GstHarness *h = gst_harness_new_parse (
      "alphapack ! capsfilter caps=video/x-raw,format=RGB");
  GstBuffer *in = make_pattern_buffer ((gsize) 160 * 90 * 4);

  gst_harness_set_src_caps_str (h,
      "video/x-raw,format=AYUV,width=160,height=90,framerate=30/1");
  fail_unless (gst_harness_push (h, in) != GST_FLOW_OK);

  gst_harness_teardown (h);
}
GST_END_TEST;

static Suite *
alphapack_suite (void)
{
  Suite *s = suite_create ("alphapack");
  TCase *tc = tcase_create ("general");

  tcase_add_test (tc, test_rgba_roundtrip);
  tcase_add_test (tc, test_ayuv_roundtrip);
  tcase_add_test (tc, test_vuya_roundtrip);
  tcase_add_test (tc, test_invalid_odd_height_rejected);
  tcase_add_test (tc, test_invalid_yuv_to_rgb_rejected);
  suite_add_tcase (s, tc);

  return s;
}

GST_CHECK_MAIN (alphapack);
