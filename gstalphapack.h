#pragma once

#include <gst/gst.h>
#include <gst/video/video.h>
#include <gst/video/gstvideofilter.h>

G_BEGIN_DECLS

/* =========================================================================
 * alphapack  –  RGBA (W×H) → RGB/RGBA (W×2H)
 *              top half = colour, bottom half = alpha-as-grey
 *              Single-stream / double-tall encoding path
 * ========================================================================= */
#define GST_TYPE_ALPHA_PACK            (gst_alpha_pack_get_type())
#define GST_ALPHA_PACK(obj)            (G_TYPE_CHECK_INSTANCE_CAST((obj), GST_TYPE_ALPHA_PACK, GstAlphaPack))
#define GST_ALPHA_PACK_CLASS(klass)    (G_TYPE_CHECK_CLASS_CAST((klass),  GST_TYPE_ALPHA_PACK, GstAlphaPackClass))
#define GST_IS_ALPHA_PACK(obj)         (G_TYPE_CHECK_INSTANCE_TYPE((obj), GST_TYPE_ALPHA_PACK))
#define GST_IS_ALPHA_PACK_CLASS(klass) (G_TYPE_CHECK_CLASS_TYPE((klass),  GST_TYPE_ALPHA_PACK))

typedef struct _GstAlphaPack      GstAlphaPack;
typedef struct _GstAlphaPackClass GstAlphaPackClass;

struct _GstAlphaPack      { GstVideoFilter parent; };
struct _GstAlphaPackClass { GstVideoFilterClass parent_class; };

GType gst_alpha_pack_get_type (void);

/* =========================================================================
 * alphaunpack  –  RGB/RGBA (W×2H) → RGBA (W×H)
 *                Inverse of alphapack
 * ========================================================================= */
#define GST_TYPE_ALPHA_UNPACK            (gst_alpha_unpack_get_type())
#define GST_ALPHA_UNPACK(obj)            (G_TYPE_CHECK_INSTANCE_CAST((obj), GST_TYPE_ALPHA_UNPACK, GstAlphaUnpack))
#define GST_ALPHA_UNPACK_CLASS(klass)    (G_TYPE_CHECK_CLASS_CAST((klass),  GST_TYPE_ALPHA_UNPACK, GstAlphaUnpackClass))
#define GST_IS_ALPHA_UNPACK(obj)         (G_TYPE_CHECK_INSTANCE_TYPE((obj), GST_TYPE_ALPHA_UNPACK))
#define GST_IS_ALPHA_UNPACK_CLASS(klass) (G_TYPE_CHECK_CLASS_TYPE((klass),  GST_TYPE_ALPHA_UNPACK))

typedef struct _GstAlphaUnpack      GstAlphaUnpack;
typedef struct _GstAlphaUnpackClass GstAlphaUnpackClass;

struct _GstAlphaUnpack      { GstVideoFilter parent; };
struct _GstAlphaUnpackClass { GstVideoFilterClass parent_class; };

GType gst_alpha_unpack_get_type (void);

G_END_DECLS
