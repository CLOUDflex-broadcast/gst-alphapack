/**
 * gst-alphapack  –  Alpha channel encoding helpers for SRT broadcast
 *
 * Stacked-alpha elements:
 *
 *  alphapack    RGBA (W×H)   → RGB (W×2H)          single-stream / double-tall
 *  alphaunpack  RGB (W×2H)   → RGBA (W×H)           inverse
 *
 * Wire format used by alphapack / alphaunpack :
 *
 *   ┌──────────────────────┐  ▲
 *   │   RGB colour (W×H)   │  │
 *   ├──────────────────────┤  2H
 *   │   Alpha grey (W×H)   │  │
 *   └──────────────────────┘  ▼
 *
 * Vertical stacking (double-tall) is preferred over double-wide because:
 *   - H.264/H.265 chroma subsampling is horizontal — no chroma bleed
 *     across the colour/alpha boundary line
 *   - 1920×2160 is a more natural encoder aspect ratio than 3840×1080
 *
 * ── Single-stream workflow (alphapack / alphaunpack) ─────────────────────────
 *
 *  Encoder:
 *    ndisrc ! videoconvert ! video/x-raw,format=RGBA !
 *    alphapack ! video/x-raw,format=RGB ! videoconvert ! video/x-raw,format=I420 !
 *    x264enc tune=zerolatency bitrate=8000 ! video/x-h264,profile=high !
 *    mpegtsmux ! srtsink uri="srt://0.0.0.0:5000?mode=listener"
 *
 *  Decoder:
 *    srtsrc uri="srt://HOST:5000" ! tsdemux ! avdec_h264 !
 *    alphaunpack ! video/x-raw,format=RGBA !
 *    ndisink ndi-name="Alpha Out"
 *
 */

#include "gstalphapack.h"
#include <string.h>

#if defined(_MSC_VER)
#include <intrin.h>
#elif defined(__SSSE3__)
#include <tmmintrin.h>
#endif

static gboolean gst_alpha_pack_yuv_set_info (GstVideoFilter *f,
    GstCaps *ic, GstVideoInfo *ii, GstCaps *oc, GstVideoInfo *oi);
static gboolean gst_alpha_unpack_yuv_set_info (GstVideoFilter *f,
    GstCaps *ic, GstVideoInfo *ii, GstCaps *oc, GstVideoInfo *oi);
static GstFlowReturn gst_alpha_pack_yuv_transform_frame (GstVideoFilter *filter,
    GstVideoFrame *in, GstVideoFrame *out);
static GstFlowReturn gst_alpha_unpack_yuv_transform_frame (GstVideoFilter *filter,
    GstVideoFrame *in, GstVideoFrame *out);

#ifndef PACKAGE
#define PACKAGE "gst-alphapack"
#endif

GST_DEBUG_CATEGORY_STATIC (alphapack_debug);
#define GST_CAT_DEFAULT alphapack_debug

static gboolean
alpha_rgba_offsets_from_format (GstVideoFormat format,
    gint *r_off, gint *g_off, gint *b_off, gint *a_off)
{
  switch (format) {
    case GST_VIDEO_FORMAT_RGBA:
      *r_off = 0; *g_off = 1; *b_off = 2; *a_off = 3;
      return TRUE;
    case GST_VIDEO_FORMAT_BGRA:
      *r_off = 2; *g_off = 1; *b_off = 0; *a_off = 3;
      return TRUE;
    case GST_VIDEO_FORMAT_ARGB:
      *r_off = 1; *g_off = 2; *b_off = 3; *a_off = 0;
      return TRUE;
    case GST_VIDEO_FORMAT_ABGR:
      *r_off = 3; *g_off = 2; *b_off = 1; *a_off = 0;
      return TRUE;
    default:
      return FALSE;
  }
}

static gboolean
alpha_yuva_offsets_from_format (GstVideoFormat format,
    gint *y_off, gint *u_off, gint *v_off, gint *a_off)
{
  switch (format) {
    case GST_VIDEO_FORMAT_AYUV:
      *a_off = 0; *y_off = 1; *u_off = 2; *v_off = 3;
      return TRUE;
    case GST_VIDEO_FORMAT_VUYA:
      *v_off = 0; *u_off = 1; *y_off = 2; *a_off = 3;
      return TRUE;
    default:
      return FALSE;
  }
}

static gboolean
alpha_structure_has_format (GstStructure *s, const gchar *format)
{
  const gchar *fixed = gst_structure_get_string (s, "format");

  return fixed && g_str_equal (fixed, format);
}

static gboolean
alpha_structure_is_rgba_family (GstStructure *s)
{
  return alpha_structure_has_format (s, "RGBA") ||
      alpha_structure_has_format (s, "BGRA") ||
      alpha_structure_has_format (s, "ARGB") ||
      alpha_structure_has_format (s, "ABGR");
}

static gboolean
alpha_structure_is_yuva_family (GstStructure *s)
{
  return alpha_structure_has_format (s, "AYUV") ||
      alpha_structure_has_format (s, "VUYA");
}

static gboolean
alpha_structure_is_rgb_packed (GstStructure *s)
{
  return alpha_structure_has_format (s, "RGB") ||
      alpha_structure_has_format (s, "RGBA");
}

static gboolean
alpha_cpu_has_ssse3 (void)
{
#if defined(_M_X64) || defined(_M_IX86)
  int info[4] = { 0, 0, 0, 0 };
  __cpuid (info, 1);
  return (info[2] & (1 << 9)) != 0;
#elif defined(__i386__) || defined(__x86_64__)
#if defined(__GNUC__) || defined(__clang__)
  return __builtin_cpu_supports ("ssse3");
#else
  return FALSE;
#endif
#else
  return FALSE;
#endif
}

#if defined(_MSC_VER) || defined(__SSSE3__)
static void
alpha_pack_yuv_ssse3_frame (const guint8 *src,
    guint8 *y_plane, guint8 *u_plane, guint8 *v_plane,
    gint width, gint height, gint si, gint ys, gint us, gint vs,
    gint y_off, gint u_off, gint v_off, gint a_off)
{
  const __m128i y_mask = _mm_setr_epi8 ((gchar) y_off, (gchar) (y_off + 4),
      (gchar) (y_off + 8), (gchar) (y_off + 12), -1, -1, -1, -1,
      -1, -1, -1, -1, -1, -1, -1, -1);
  const __m128i u_mask = _mm_setr_epi8 ((gchar) u_off, (gchar) (u_off + 4),
      (gchar) (u_off + 8), (gchar) (u_off + 12), -1, -1, -1, -1,
      -1, -1, -1, -1, -1, -1, -1, -1);
  const __m128i v_mask = _mm_setr_epi8 ((gchar) v_off, (gchar) (v_off + 4),
      (gchar) (v_off + 8), (gchar) (v_off + 12), -1, -1, -1, -1,
      -1, -1, -1, -1, -1, -1, -1, -1);
  const __m128i a_mask = _mm_setr_epi8 ((gchar) a_off, (gchar) (a_off + 4),
      (gchar) (a_off + 8), (gchar) (a_off + 12), -1, -1, -1, -1,
      -1, -1, -1, -1, -1, -1, -1, -1);
  gint y;

  for (y = 0; y < height; y++) {
    const guint8 *sr = src + y * si;
    guint8 *y_top = y_plane + y * ys;
    guint8 *u_top = u_plane + y * us;
    guint8 *v_top = v_plane + y * vs;
    guint8 *y_bot = y_plane + (y + height) * ys;
    guint8 *u_bot = u_plane + (y + height) * us;
    guint8 *v_bot = v_plane + (y + height) * vs;
    gint x = 0;

    for (; x <= width - 4; x += 4) {
      guint32 tmp;
      const __m128i px = _mm_loadu_si128 ((const __m128i *) (const void *) (sr + x * 4));

      tmp = (guint32) _mm_cvtsi128_si32 (_mm_shuffle_epi8 (px, y_mask));
      memcpy (y_top + x, &tmp, sizeof tmp);
      tmp = (guint32) _mm_cvtsi128_si32 (_mm_shuffle_epi8 (px, u_mask));
      memcpy (u_top + x, &tmp, sizeof tmp);
      tmp = (guint32) _mm_cvtsi128_si32 (_mm_shuffle_epi8 (px, v_mask));
      memcpy (v_top + x, &tmp, sizeof tmp);
      tmp = (guint32) _mm_cvtsi128_si32 (_mm_shuffle_epi8 (px, a_mask));
      memcpy (y_bot + x, &tmp, sizeof tmp);
    }

    for (; x < width; x++) {
      y_top[x] = sr[x * 4 + y_off];
      u_top[x] = sr[x * 4 + u_off];
      v_top[x] = sr[x * 4 + v_off];
      y_bot[x] = sr[x * 4 + a_off];
    }

    memset (u_bot, 128, (gsize) width);
    memset (v_bot, 128, (gsize) width);
  }
}
#endif

/* =========================================================================
 * alphapack  –  RGBA → double-tall RGB
 * ========================================================================= */

G_DEFINE_TYPE (GstAlphaPack, gst_alpha_pack, GST_TYPE_VIDEO_FILTER)

static GstCaps *
gst_alpha_pack_transform_caps (GstBaseTransform *trans,
    GstPadDirection dir, GstCaps *caps, GstCaps *filter)
{
  GstCaps *result = gst_caps_new_empty ();
  guint i;

  (void) trans;

  if (gst_caps_is_empty (caps))
    return result;

  if (gst_caps_is_any (caps)) {
    const gchar *caps_str = dir == GST_PAD_SINK ?
        "video/x-raw, format={ RGB, RGBA, Y444 }, width=(int)[2,16384], height=(int)[4,32768], framerate=" GST_VIDEO_FPS_RANGE :
        "video/x-raw, format={ RGBA, BGRA, ARGB, ABGR, AYUV, VUYA }, width=(int)[2,16384], height=(int)[2,16384], framerate=" GST_VIDEO_FPS_RANGE;
    gst_caps_unref (result);
    result = gst_caps_from_string (caps_str);
    if (filter) {
      GstCaps *tmp = gst_caps_intersect_full (result, filter, GST_CAPS_INTERSECT_FIRST);
      gst_caps_unref (result);
      result = tmp;
    }
    return result;
  }

  for (i = 0; i < gst_caps_get_size (caps); i++) {
    GstStructure *s = gst_caps_get_structure (caps, i);
    gint h = 0;

    if (dir == GST_PAD_SINK) {
      static const gchar *packed_formats[] = { "RGB", "RGBA", "Y444" };
      guint f;
      guint n_formats = G_N_ELEMENTS (packed_formats);
      guint first_format = 0;

      if (alpha_structure_is_yuva_family (s)) {
        first_format = 2;
      } else if (alpha_structure_is_rgba_family (s)) {
        n_formats = 2;
      }

      for (f = first_format; f < n_formats; f++) {
        GstStructure *out = gst_structure_copy (s);
        gst_structure_set_name (out, "video/x-raw");
        gst_structure_set (out, "format", G_TYPE_STRING, packed_formats[f], NULL);
        if (gst_structure_get_int (s, "height", &h))
          gst_structure_set (out, "height", G_TYPE_INT, h * 2, NULL);
        else
          gst_structure_set (out, "height", GST_TYPE_INT_RANGE, 4, 32768, NULL);
        gst_caps_append_structure (result, out);
      }
    } else {
      static const gchar *formats[] = { "RGBA", "BGRA", "ARGB", "ABGR", "AYUV", "VUYA" };
      guint f;
      guint n_formats = G_N_ELEMENTS (formats);
      guint first_format = 0;

      if (alpha_structure_has_format (s, "Y444")) {
        first_format = 4;
      } else if (alpha_structure_is_rgb_packed (s)) {
        n_formats = 4;
      }

      for (f = first_format; f < n_formats; f++) {
        GstStructure *out = gst_structure_copy (s);
        gst_structure_set_name (out, "video/x-raw");
        gst_structure_set (out, "format", G_TYPE_STRING, formats[f], NULL);
        if (gst_structure_get_int (s, "height", &h))
          gst_structure_set (out, "height", G_TYPE_INT, h / 2, NULL);
        else
          gst_structure_set (out, "height", GST_TYPE_INT_RANGE, 2, 16384, NULL);
        gst_caps_append_structure (result, out);
      }
    }
  }

  if (filter) {
    GstCaps *tmp = gst_caps_intersect_full (result, filter, GST_CAPS_INTERSECT_FIRST);
    gst_caps_unref (result);
    result = tmp;
  }
  return result;
}

static gboolean
gst_alpha_pack_set_info (GstVideoFilter *f,
    GstCaps *ic, GstVideoInfo *ii, GstCaps *oc, GstVideoInfo *oi)
{
  (void) ic; (void) oc;

  if (GST_VIDEO_INFO_FORMAT (oi) == GST_VIDEO_FORMAT_Y444)
    return gst_alpha_pack_yuv_set_info (f, ic, ii, oc, oi);

  gint ro = 0, go = 0, bo = 0, ao = 0;

  if (!alpha_rgba_offsets_from_format (GST_VIDEO_INFO_FORMAT (ii),
      &ro, &go, &bo, &ao)) {
    GST_ERROR_OBJECT (f, "alphapack: input must be an RGBA-family or YUVA format");
    return FALSE;
  }

  if (GST_VIDEO_INFO_FORMAT (oi) != GST_VIDEO_FORMAT_RGB &&
      GST_VIDEO_INFO_FORMAT (oi) != GST_VIDEO_FORMAT_RGBA) {
    GST_ERROR_OBJECT (f, "alphapack: RGB-family input must output RGB or RGBA");
    return FALSE;
  }

  if (GST_VIDEO_INFO_WIDTH (ii) != GST_VIDEO_INFO_WIDTH (oi)) {
    GST_ERROR_OBJECT (f, "alphapack: input/output widths must match");
    return FALSE;
  }
  if (GST_VIDEO_INFO_HEIGHT (oi) != GST_VIDEO_INFO_HEIGHT (ii) * 2) {
    GST_ERROR_OBJECT (f, "alphapack: output height must be exactly twice input height");
    return FALSE;
  }
  return TRUE;
}

/*
 * RGBA (W×H) → double-tall RGB (W×2H)
 * Top    H rows: R G B  (colour)
 * Bottom H rows: A A A  (alpha as grey)
 */
static GstFlowReturn
gst_alpha_pack_transform_frame (GstVideoFilter *filter,
    GstVideoFrame *in, GstVideoFrame *out)
{
  GstVideoFormat format = GST_VIDEO_FRAME_FORMAT (in);
  GstVideoFormat out_format = GST_VIDEO_FRAME_FORMAT (out);
  const gint w  = GST_VIDEO_FRAME_WIDTH  (in);
  const gint h  = GST_VIDEO_FRAME_HEIGHT (in);
  const gint si = GST_VIDEO_FRAME_PLANE_STRIDE (in,  0);
  const gint so = GST_VIDEO_FRAME_PLANE_STRIDE (out, 0);
  const guint8 *src = GST_VIDEO_FRAME_PLANE_DATA (in,  0);
        guint8 *dst = GST_VIDEO_FRAME_PLANE_DATA (out, 0);
  gint ro = 0, go = 1, bo = 2, ao = 3;
  gint y;
  const gint out_bpp = (out_format == GST_VIDEO_FORMAT_RGBA) ? 4 :
      (out_format == GST_VIDEO_FORMAT_RGB) ? 3 : 0;

  if (out_format == GST_VIDEO_FORMAT_Y444)
    return gst_alpha_pack_yuv_transform_frame (filter, in, out);

  if (!alpha_rgba_offsets_from_format (format, &ro, &go, &bo, &ao)) {
    GST_ERROR_OBJECT (filter, "alphapack: unsupported input format %d", format);
    return GST_FLOW_NOT_NEGOTIATED;
  }

  if (out_bpp == 0) {
    GST_ERROR_OBJECT (filter, "alphapack: unsupported output format %d", out_format);
    return GST_FLOW_NOT_NEGOTIATED;
  }

  for (y = 0; y < h; y++) {
    const guint8 *sr    = src + y * si;
          guint8 *d_rgb = dst + y * so;           /* top half    – colour */
          guint8 *d_key = dst + (y + h) * so;     /* bottom half – alpha  */

    if (format == GST_VIDEO_FORMAT_RGBA && out_bpp == 3) {
      const guint8 *ps = sr;
      guint8 *pr = d_rgb;
      guint8 *pk = d_key;
      gint x;

      for (x = 0; x < w; x++) {
        const guint8 a = ps[3];
        pr[0] = ps[0]; pr[1] = ps[1]; pr[2] = ps[2];
        pk[0] = a;     pk[1] = a;     pk[2] = a;
        ps += 4;
        pr += 3;
        pk += 3;
      }
    } else if (format == GST_VIDEO_FORMAT_RGBA && out_bpp == 4) {
      const guint8 *ps = sr;
      guint8 *pr = d_rgb;
      guint8 *pk = d_key;
      gint x;

      memcpy (d_rgb, sr, (gsize) w * 4);
      for (x = 0; x < w; x++) {
        const guint8 a = ps[3];
        pr[3] = 255;
        pk[0] = a; pk[1] = a; pk[2] = a; pk[3] = 255;
        ps += 4;
        pr += 4;
        pk += 4;
      }
    } else if (out_bpp == 3) {
      gint x;
      for (x = 0; x < w; x++) {
        guint8 r = sr[x*4+ro], g = sr[x*4+go], b = sr[x*4+bo], a = sr[x*4+ao];
        d_rgb[x*3+0] = r; d_rgb[x*3+1] = g; d_rgb[x*3+2] = b;
        d_key[x*3+0] = a; d_key[x*3+1] = a; d_key[x*3+2] = a;
      }
    } else {
      gint x;
      for (x = 0; x < w; x++) {
        guint8 r = sr[x*4+ro], g = sr[x*4+go], b = sr[x*4+bo], a = sr[x*4+ao];

        d_rgb[x*4+0] = r;  d_rgb[x*4+1] = g;
        d_rgb[x*4+2] = b;  d_rgb[x*4+3] = 255;
        d_key[x*4+0] = a;  d_key[x*4+1] = a;
        d_key[x*4+2] = a;  d_key[x*4+3] = 255;
      }
    }
  }
  return GST_FLOW_OK;
}

static void
gst_alpha_pack_class_init (GstAlphaPackClass *klass)
{
  GstElementClass      *ec  = GST_ELEMENT_CLASS      (klass);
  GstBaseTransformClass *bt = GST_BASE_TRANSFORM_CLASS(klass);
  GstVideoFilterClass  *vf  = GST_VIDEO_FILTER_CLASS  (klass);

  gst_element_class_set_static_metadata (ec,
      "Alpha Pack", "Filter/Video",
      "Pack alpha video into double-tall RGB/RGBA or Y444 frames. "
      "Receive with alphaunpack.",
      "Jonas Dautel <jonasd@cloudflexbroadcast.com>");

  gst_element_class_add_pad_template (ec,
      gst_pad_template_new ("sink", GST_PAD_SINK, GST_PAD_ALWAYS,
          gst_caps_from_string (
              "video/x-raw, format={ RGBA, BGRA, ARGB, ABGR, AYUV, VUYA }, "
              "width=(int)[2,16384], height=(int)[2,16384], "
              "framerate=" GST_VIDEO_FPS_RANGE)));

  /* src: same width, double height */
  gst_element_class_add_pad_template (ec,
      gst_pad_template_new ("src", GST_PAD_SRC, GST_PAD_ALWAYS,
          gst_caps_from_string (
              "video/x-raw, format={ RGB, RGBA, Y444 }, "
              "width=(int)[2,16384], height=(int)[4,32768], "
              "framerate=" GST_VIDEO_FPS_RANGE)));

  bt->transform_caps         = gst_alpha_pack_transform_caps;
  bt->passthrough_on_same_caps = FALSE;
  vf->set_info               = gst_alpha_pack_set_info;
  vf->transform_frame        = gst_alpha_pack_transform_frame;
}

static void gst_alpha_pack_init (GstAlphaPack *self) { (void)self; }


/* =========================================================================
 * alphaunpack  –  double-tall RGB → RGBA
 * ========================================================================= */

G_DEFINE_TYPE (GstAlphaUnpack, gst_alpha_unpack, GST_TYPE_VIDEO_FILTER)

static GstCaps *
gst_alpha_unpack_transform_caps (GstBaseTransform *trans,
    GstPadDirection dir, GstCaps *caps, GstCaps *filter)
{
  GstCaps *result = gst_caps_new_empty ();
  guint i;

  (void) trans;

  if (gst_caps_is_empty (caps))
    return result;

  if (gst_caps_is_any (caps)) {
    const gchar *caps_str = dir == GST_PAD_SINK ?
        "video/x-raw, format={ RGBA, AYUV, VUYA }, width=(int)[2,16384], height=(int)[2,16384], framerate=" GST_VIDEO_FPS_RANGE :
        "video/x-raw, format={ RGB, RGBA, Y444 }, width=(int)[2,16384], height=(int)[4,32768], framerate=" GST_VIDEO_FPS_RANGE;
    gst_caps_unref (result);
    result = gst_caps_from_string (caps_str);
    if (filter) {
      GstCaps *tmp = gst_caps_intersect_full (result, filter, GST_CAPS_INTERSECT_FIRST);
      gst_caps_unref (result);
      result = tmp;
    }
    return result;
  }

  for (i = 0; i < gst_caps_get_size (caps); i++) {
    GstStructure *s = gst_caps_get_structure (caps, i);
    gint h = 0;

    if (dir == GST_PAD_SINK) {
      static const gchar *out_formats[] = { "RGBA", "AYUV", "VUYA" };
      guint f;
      guint n_formats = G_N_ELEMENTS (out_formats);
      guint first_format = 0;

      if (alpha_structure_has_format (s, "Y444")) {
        first_format = 1;
      } else if (alpha_structure_is_rgb_packed (s)) {
        n_formats = 1;
      }

      for (f = first_format; f < n_formats; f++) {
        GstStructure *out = gst_structure_copy (s);
        gst_structure_set_name (out, "video/x-raw");
        gst_structure_set (out, "format", G_TYPE_STRING, out_formats[f], NULL);
        if (gst_structure_get_int (s, "height", &h))
          gst_structure_set (out, "height", G_TYPE_INT, h / 2, NULL);
        else
          gst_structure_set (out, "height", GST_TYPE_INT_RANGE, 2, 16384, NULL);
        gst_caps_append_structure (result, out);
      }
    } else {
      static const gchar *packed_formats[] = { "RGB", "RGBA", "Y444" };
      guint f;
      guint n_formats = G_N_ELEMENTS (packed_formats);
      guint first_format = 0;

      if (alpha_structure_is_yuva_family (s)) {
        first_format = 2;
      } else if (alpha_structure_has_format (s, "RGBA")) {
        n_formats = 2;
      }

      for (f = first_format; f < n_formats; f++) {
        GstStructure *out = gst_structure_copy (s);
        gst_structure_set_name (out, "video/x-raw");
        gst_structure_set (out, "format", G_TYPE_STRING, packed_formats[f], NULL);
        if (gst_structure_get_int (s, "height", &h))
          gst_structure_set (out, "height", G_TYPE_INT, h * 2, NULL);
        else
          gst_structure_set (out, "height", GST_TYPE_INT_RANGE, 4, 32768, NULL);
        gst_caps_append_structure (result, out);
      }
    }
  }

  if (filter) {
    GstCaps *tmp = gst_caps_intersect_full (result, filter, GST_CAPS_INTERSECT_FIRST);
    gst_caps_unref (result);
    result = tmp;
  }
  return result;
}

static gboolean
gst_alpha_unpack_set_info (GstVideoFilter *f,
    GstCaps *ic, GstVideoInfo *ii, GstCaps *oc, GstVideoInfo *oi)
{
  (void) ic; (void) oc;

  if (GST_VIDEO_INFO_FORMAT (ii) == GST_VIDEO_FORMAT_Y444)
    return gst_alpha_unpack_yuv_set_info (f, ic, ii, oc, oi);

  if (GST_VIDEO_INFO_FORMAT (oi) != GST_VIDEO_FORMAT_RGBA) {
    GST_ERROR_OBJECT (f, "alphaunpack: RGB-family input must output RGBA");
    return FALSE;
  }

  if (GST_VIDEO_INFO_HEIGHT (ii) % 2 != 0) {
    GST_ERROR_OBJECT (f, "alphaunpack: input height must be even");
    return FALSE;
  }
  if (GST_VIDEO_INFO_WIDTH (ii) != GST_VIDEO_INFO_WIDTH (oi)) {
    GST_ERROR_OBJECT (f, "alphaunpack: input/output widths must match");
    return FALSE;
  }
  if (GST_VIDEO_INFO_HEIGHT (ii) != GST_VIDEO_INFO_HEIGHT (oi) * 2) {
    GST_ERROR_OBJECT (f, "alphaunpack: input height must be exactly twice output height");
    return FALSE;
  }
  return TRUE;
}

/*
 * Double-tall RGB (W×2H) → RGBA (W×H)
 * Top    H rows → RGB colour
 * Bottom H rows → red channel → alpha
 */
static GstFlowReturn
gst_alpha_unpack_transform_frame (GstVideoFilter *filter,
    GstVideoFrame *in, GstVideoFrame *out)
{
  GstVideoFormat in_format = GST_VIDEO_FRAME_FORMAT (in);
  const gint w  = GST_VIDEO_FRAME_WIDTH  (in);
  const gint dh = GST_VIDEO_FRAME_HEIGHT (in);   /* 2H */
  const gint h  = dh / 2;
  const gint si = GST_VIDEO_FRAME_PLANE_STRIDE (in,  0);
  const gint so = GST_VIDEO_FRAME_PLANE_STRIDE (out, 0);
  const guint8 *src = GST_VIDEO_FRAME_PLANE_DATA (in,  0);
        guint8 *dst = GST_VIDEO_FRAME_PLANE_DATA (out, 0);
  gint y;
  const gint in_bpp = (in_format == GST_VIDEO_FORMAT_RGBA) ? 4 :
      (in_format == GST_VIDEO_FORMAT_RGB) ? 3 : 0;

  if (in_format == GST_VIDEO_FORMAT_Y444)
    return gst_alpha_unpack_yuv_transform_frame (filter, in, out);

  if (in_bpp == 0) {
    GST_ERROR_OBJECT (filter, "alphaunpack: unsupported input format %d", in_format);
    return GST_FLOW_NOT_NEGOTIATED;
  }

  for (y = 0; y < h; y++) {
    const guint8 *s_rgb = src + y * si;        /* top half    – colour */
    const guint8 *s_key = src + (y + h) * si;  /* bottom half – alpha  */
          guint8 *d     = dst + y * so;

    if (in_bpp == 3) {
      gint x;
      for (x = 0; x < w; x++) {
        d[x*4+0] = s_rgb[x*3+0];
        d[x*4+1] = s_rgb[x*3+1];
        d[x*4+2] = s_rgb[x*3+2];
        d[x*4+3] = s_key[x*3+0];
      }
    } else {
      gint x;
      memcpy (d, s_rgb, (gsize) w * 4);
      for (x = 0; x < w; x++) {
        d[x*4+3] = s_key[x*4+0];
      }
    }
  }
  return GST_FLOW_OK;
}

static void
gst_alpha_unpack_class_init (GstAlphaUnpackClass *klass)
{
  GstElementClass      *ec  = GST_ELEMENT_CLASS      (klass);
  GstBaseTransformClass *bt = GST_BASE_TRANSFORM_CLASS(klass);
  GstVideoFilterClass  *vf  = GST_VIDEO_FILTER_CLASS  (klass);

  gst_element_class_set_static_metadata (ec,
      "Alpha Unpack", "Filter/Video",
      "Reconstruct alpha video from double-tall RGB/RGBA or Y444 frames produced by alphapack.",
      "Jonas Dautel <jonasd@cloudflexbroadcast.com>");

  /* sink: double-tall RGB input */
  gst_element_class_add_pad_template (ec,
      gst_pad_template_new ("sink", GST_PAD_SINK, GST_PAD_ALWAYS,
          gst_caps_from_string (
              "video/x-raw, format={ RGB, RGBA, Y444 }, "
              "width=(int)[2,16384], height=(int)[4,32768], "
              "framerate=" GST_VIDEO_FPS_RANGE)));

  /* src: half height RGBA output */
  gst_element_class_add_pad_template (ec,
      gst_pad_template_new ("src", GST_PAD_SRC, GST_PAD_ALWAYS,
          gst_caps_from_string (
              "video/x-raw, format={ RGBA, AYUV, VUYA }, "
              "width=(int)[2,16384], height=(int)[2,16384], "
              "framerate=" GST_VIDEO_FPS_RANGE)));

  bt->transform_caps         = gst_alpha_unpack_transform_caps;
  bt->passthrough_on_same_caps = FALSE;
  vf->set_info               = gst_alpha_unpack_set_info;
  vf->transform_frame        = gst_alpha_unpack_transform_frame;
}

static void gst_alpha_unpack_init (GstAlphaUnpack *self) { (void)self; }


/* =========================================================================
 * YUV helpers used by alphapack / alphaunpack when caps select AYUV/VUYA/Y444.
 * ========================================================================= */

static GstCaps *
gst_alpha_pack_yuv_transform_caps (GstBaseTransform *trans,
    GstPadDirection dir, GstCaps *caps, GstCaps *filter)
{
  GstCaps *result = gst_caps_new_empty ();
  guint i;

  (void) trans;

  if (gst_caps_is_empty (caps))
    return result;

  if (gst_caps_is_any (caps)) {
    const gchar *caps_str = dir == GST_PAD_SINK ?
        "video/x-raw, format=Y444, width=(int)[2,16384], height=(int)[4,32768], framerate=" GST_VIDEO_FPS_RANGE :
        "video/x-raw, format={ AYUV, VUYA }, width=(int)[2,16384], height=(int)[2,16384], framerate=" GST_VIDEO_FPS_RANGE;
    gst_caps_unref (result);
    result = gst_caps_from_string (caps_str);
    if (filter) {
      GstCaps *tmp = gst_caps_intersect_full (result, filter, GST_CAPS_INTERSECT_FIRST);
      gst_caps_unref (result);
      result = tmp;
    }
    return result;
  }

  for (i = 0; i < gst_caps_get_size (caps); i++) {
    GstStructure *s = gst_caps_get_structure (caps, i);
    gint h = 0;

    if (dir == GST_PAD_SINK) {
      GstStructure *out = gst_structure_copy (s);
      gst_structure_set_name (out, "video/x-raw");
      gst_structure_set (out, "format", G_TYPE_STRING, "Y444", NULL);
      if (gst_structure_get_int (s, "height", &h))
        gst_structure_set (out, "height", G_TYPE_INT, h * 2, NULL);
      else
        gst_structure_set (out, "height", GST_TYPE_INT_RANGE, 4, 32768, NULL);
      gst_caps_append_structure (result, out);
    } else {
      static const gchar *in_formats[] = { "AYUV", "VUYA" };
      guint f;

      for (f = 0; f < G_N_ELEMENTS (in_formats); f++) {
        GstStructure *out = gst_structure_copy (s);
        gst_structure_set_name (out, "video/x-raw");
        gst_structure_set (out, "format", G_TYPE_STRING, in_formats[f], NULL);
        if (gst_structure_get_int (s, "height", &h))
          gst_structure_set (out, "height", G_TYPE_INT, h / 2, NULL);
        else
          gst_structure_set (out, "height", GST_TYPE_INT_RANGE, 2, 16384, NULL);
        gst_caps_append_structure (result, out);
      }
    }
  }

  if (filter) {
    GstCaps *tmp = gst_caps_intersect_full (result, filter, GST_CAPS_INTERSECT_FIRST);
    gst_caps_unref (result);
    result = tmp;
  }
  return result;
}

static GstCaps *
gst_alpha_unpack_yuv_transform_caps (GstBaseTransform *trans,
    GstPadDirection dir, GstCaps *caps, GstCaps *filter)
{
  return gst_alpha_pack_yuv_transform_caps (trans,
      dir == GST_PAD_SINK ? GST_PAD_SRC : GST_PAD_SINK,
      caps, filter);
}

static gboolean
gst_alpha_pack_yuv_set_info (GstVideoFilter *f,
    GstCaps *ic, GstVideoInfo *ii, GstCaps *oc, GstVideoInfo *oi)
{
  (void) ic; (void) oc;

  if (GST_VIDEO_INFO_WIDTH (ii) != GST_VIDEO_INFO_WIDTH (oi)) {
    GST_ERROR_OBJECT (f, "alphapack: YUV input/output widths must match");
    return FALSE;
  }
  if (GST_VIDEO_INFO_HEIGHT (oi) != GST_VIDEO_INFO_HEIGHT (ii) * 2) {
    GST_ERROR_OBJECT (f, "alphapack: YUV output height must be exactly twice input height");
    return FALSE;
  }
  if (GST_VIDEO_INFO_N_PLANES (oi) != 3) {
    GST_ERROR_OBJECT (f, "alphapack: YUV output must be planar Y444");
    return FALSE;
  }
  return TRUE;
}

static gboolean
gst_alpha_unpack_yuv_set_info (GstVideoFilter *f,
    GstCaps *ic, GstVideoInfo *ii, GstCaps *oc, GstVideoInfo *oi)
{
  (void) ic; (void) oc;

  if (GST_VIDEO_INFO_HEIGHT (ii) % 2 != 0) {
    GST_ERROR_OBJECT (f, "alphaunpack: YUV input height must be even");
    return FALSE;
  }
  if (GST_VIDEO_INFO_WIDTH (ii) != GST_VIDEO_INFO_WIDTH (oi)) {
    GST_ERROR_OBJECT (f, "alphaunpack: YUV input/output widths must match");
    return FALSE;
  }
  if (GST_VIDEO_INFO_HEIGHT (ii) != GST_VIDEO_INFO_HEIGHT (oi) * 2) {
    GST_ERROR_OBJECT (f, "alphaunpack: YUV input height must be exactly twice output height");
    return FALSE;
  }
  if (GST_VIDEO_INFO_N_PLANES (ii) != 3) {
    GST_ERROR_OBJECT (f, "alphaunpack: YUV input must be planar Y444");
    return FALSE;
  }
  return TRUE;
}

static GstFlowReturn
gst_alpha_pack_yuv_transform_frame (GstVideoFilter *filter,
    GstVideoFrame *in, GstVideoFrame *out)
{
  GstVideoFormat in_fmt = GST_VIDEO_FRAME_FORMAT (in);
  const gint w = GST_VIDEO_FRAME_WIDTH (in);
  const gint h = GST_VIDEO_FRAME_HEIGHT (in);
  const gint si = GST_VIDEO_FRAME_PLANE_STRIDE (in, 0);
  const guint8 *src = GST_VIDEO_FRAME_PLANE_DATA (in, 0);

  guint8 *y_plane = GST_VIDEO_FRAME_COMP_DATA (out, 0);
  guint8 *u_plane = GST_VIDEO_FRAME_COMP_DATA (out, 1);
  guint8 *v_plane = GST_VIDEO_FRAME_COMP_DATA (out, 2);
  const gint ys = GST_VIDEO_FRAME_COMP_STRIDE (out, 0);
  const gint us = GST_VIDEO_FRAME_COMP_STRIDE (out, 1);
  const gint vs = GST_VIDEO_FRAME_COMP_STRIDE (out, 2);

  gint y_off = 0, u_off = 1, v_off = 2, a_off = 3;
  gint y;
  const gboolean use_ssse3 = alpha_cpu_has_ssse3 ();

  if (!alpha_yuva_offsets_from_format (in_fmt, &y_off, &u_off, &v_off, &a_off)) {
    GST_ERROR_OBJECT (filter, "alphapack: unsupported YUV input format %d", in_fmt);
    return GST_FLOW_NOT_NEGOTIATED;
  }

#if defined(_MSC_VER) || defined(__SSSE3__)
  if (use_ssse3) {
    alpha_pack_yuv_ssse3_frame (src, y_plane, u_plane, v_plane,
        w, h, si, ys, us, vs, y_off, u_off, v_off, a_off);
    return GST_FLOW_OK;
  }
#endif

  for (y = 0; y < h; y++) {
    const guint8 *sr = src + y * si;
    guint8 *y_top = y_plane + y * ys;
    guint8 *u_top = u_plane + y * us;
    guint8 *v_top = v_plane + y * vs;
    guint8 *y_bot = y_plane + (y + h) * ys;
    guint8 *u_bot = u_plane + (y + h) * us;
    guint8 *v_bot = v_plane + (y + h) * vs;
    gint x;

    for (x = 0; x < w; x++) {
      y_top[x] = sr[x * 4 + y_off];
      u_top[x] = sr[x * 4 + u_off];
      v_top[x] = sr[x * 4 + v_off];
      y_bot[x] = sr[x * 4 + a_off];
    }

    memset (u_bot, 128, (gsize) w);
    memset (v_bot, 128, (gsize) w);
  }

  return GST_FLOW_OK;
}

static GstFlowReturn
gst_alpha_unpack_yuv_transform_frame (GstVideoFilter *filter,
    GstVideoFrame *in, GstVideoFrame *out)
{
  GstVideoFormat out_fmt = GST_VIDEO_FRAME_FORMAT (out);
  const gint w = GST_VIDEO_FRAME_WIDTH (in);
  const gint dh = GST_VIDEO_FRAME_HEIGHT (in);
  const gint h = dh / 2;
  const gint so = GST_VIDEO_FRAME_PLANE_STRIDE (out, 0);
  guint8 *dst = GST_VIDEO_FRAME_PLANE_DATA (out, 0);

  const guint8 *y_plane = GST_VIDEO_FRAME_COMP_DATA (in, 0);
  const guint8 *u_plane = GST_VIDEO_FRAME_COMP_DATA (in, 1);
  const guint8 *v_plane = GST_VIDEO_FRAME_COMP_DATA (in, 2);
  const gint ys = GST_VIDEO_FRAME_COMP_STRIDE (in, 0);
  const gint us = GST_VIDEO_FRAME_COMP_STRIDE (in, 1);
  const gint vs = GST_VIDEO_FRAME_COMP_STRIDE (in, 2);

  gint y_off = 0, u_off = 1, v_off = 2, a_off = 3;
  gint y;

  if (!alpha_yuva_offsets_from_format (out_fmt, &y_off, &u_off, &v_off, &a_off)) {
    GST_ERROR_OBJECT (filter, "alphaunpack: unsupported YUV output format %d", out_fmt);
    return GST_FLOW_NOT_NEGOTIATED;
  }

  for (y = 0; y < h; y++) {
    const guint8 *y_top = y_plane + y * ys;
    const guint8 *u_top = u_plane + y * us;
    const guint8 *v_top = v_plane + y * vs;
    const guint8 *y_bot = y_plane + (y + h) * ys;
    guint8 *dr = dst + y * so;
    gint x;

    for (x = 0; x < w; x++) {
      dr[x * 4 + y_off] = y_top[x];
      dr[x * 4 + u_off] = u_top[x];
      dr[x * 4 + v_off] = v_top[x];
      dr[x * 4 + a_off] = y_bot[x];
    }
  }

  return GST_FLOW_OK;
}

/* =========================================================================
 * Plugin entry point
 * ========================================================================= */

static gboolean
plugin_init (GstPlugin *plugin)
{
  GST_DEBUG_CATEGORY_INIT (alphapack_debug, "alphapack", 0,
      "Alpha pack/unpack elements");

  if (!gst_element_register (plugin, "alphapack",   GST_RANK_NONE, GST_TYPE_ALPHA_PACK))
    return FALSE;
  if (!gst_element_register (plugin, "alphaunpack", GST_RANK_NONE, GST_TYPE_ALPHA_UNPACK))
    return FALSE;
  return TRUE;
}

GST_PLUGIN_DEFINE (
    GST_VERSION_MAJOR,
    GST_VERSION_MINOR,
    alphapack,
    "Stacked alpha pack/unpack for transparent video over standard codecs/transports",
    plugin_init,
    "1.2.0",
    "LGPL",
    "gst-alphapack",
    "https://cloudflexbroadcast.com")
