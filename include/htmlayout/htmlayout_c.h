#ifndef HTMLAYOUT_HTMLAYOUT_C_H
#define HTMLAYOUT_HTMLAYOUT_C_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#if defined(_WIN32)
#  if defined(HTMLAYOUT_BUILDING_SHARED)
#    define HTMLAYOUT_API __declspec(dllexport)
#  elif defined(HTMLAYOUT_SHARED)
#    define HTMLAYOUT_API __declspec(dllimport)
#  else
#    define HTMLAYOUT_API
#  endif
#elif defined(HTMLAYOUT_BUILDING_SHARED) || defined(HTMLAYOUT_SHARED)
#  define HTMLAYOUT_API __attribute__((visibility("default")))
#else
#  define HTMLAYOUT_API
#endif

#define HTMLAYOUT_VERSION_MAJOR 0
#define HTMLAYOUT_VERSION_MINOR 1
#define HTMLAYOUT_VERSION_PATCH 0

#ifdef __cplusplus
extern "C" {
#endif

HTMLAYOUT_API const char* hl_version_string(void);
HTMLAYOUT_API int hl_version_major(void);
HTMLAYOUT_API int hl_version_minor(void);
HTMLAYOUT_API int hl_version_patch(void);

typedef struct hl_document hl_document;
typedef struct hl_node hl_node;

typedef struct hl_rect {
    float x;
    float y;
    float width;
    float height;
} hl_rect;

typedef struct hl_edges {
    float top;
    float right;
    float bottom;
    float left;
} hl_edges;

typedef struct hl_box {
    hl_rect content_rect;
    hl_edges margin;
    hl_edges padding;
    hl_edges border;
    float natural_width;
    float natural_height;
    float baseline_offset;
    bool text_truncated;
    bool clamp_hidden;
} hl_box;

typedef struct hl_text_run {
    int src_start;
    int src_end;
    float x;
    float y;
    float width;
    float height;
    const char* text;
    size_t text_len;
} hl_text_run;

typedef struct hl_color {
    uint8_t r;
    uint8_t g;
    uint8_t b;
    uint8_t a;
} hl_color;

typedef struct hl_text_metrics {
    float (*measure_width)(void* userdata, const char* text, size_t len,
                           const char* font_family, float font_size,
                           const char* font_weight);
    float (*line_height)(void* userdata, const char* font_family,
                         float font_size, const char* font_weight);
    float (*ascent)(void* userdata, const char* font_family,
                    float font_size, const char* font_weight);
    void* userdata;
} hl_text_metrics;

typedef enum hl_state_flags {
    HL_STATE_NONE          = 0u,
    HL_STATE_HOVER         = 1u << 0,
    HL_STATE_FOCUS         = 1u << 1,
    HL_STATE_ACTIVE        = 1u << 2,
    HL_STATE_CHECKED       = 1u << 3,
    HL_STATE_DISABLED      = 1u << 4,
    HL_STATE_LINK          = 1u << 5,
    HL_STATE_VISITED       = 1u << 6,
    HL_STATE_FOCUS_WITHIN  = 1u << 7,
    HL_STATE_FOCUS_VISIBLE = 1u << 8
} hl_state_flags;

/* Document lifecycle */
HTMLAYOUT_API hl_document* hl_document_create(void);
HTMLAYOUT_API void hl_document_destroy(hl_document* doc);

/* Node creation (owned by the document) */
HTMLAYOUT_API hl_node* hl_node_create_element(hl_document* doc, const char* tag);
HTMLAYOUT_API hl_node* hl_node_create_text(hl_document* doc, const char* text);

/* Tree structure */
HTMLAYOUT_API bool hl_node_append_child(hl_node* parent, hl_node* child);
HTMLAYOUT_API bool hl_node_remove_child(hl_node* parent, hl_node* child);
HTMLAYOUT_API void hl_document_set_root(hl_document* doc, hl_node* root);
HTMLAYOUT_API hl_node* hl_document_get_root(const hl_document* doc);

HTMLAYOUT_API const char* hl_node_tag(const hl_node* node);
HTMLAYOUT_API bool hl_node_is_text(const hl_node* node);
HTMLAYOUT_API hl_node* hl_node_parent(const hl_node* node);
HTMLAYOUT_API size_t hl_node_child_count(const hl_node* node);
HTMLAYOUT_API hl_node* hl_node_child_at(const hl_node* node, size_t index);

/* Element & text properties */
HTMLAYOUT_API void hl_node_set_id(hl_node* node, const char* id);
HTMLAYOUT_API void hl_node_set_class(hl_node* node, const char* cls);
HTMLAYOUT_API void hl_node_set_attr(hl_node* node, const char* name, const char* value);
HTMLAYOUT_API void hl_node_remove_attr(hl_node* node, const char* name);
HTMLAYOUT_API void hl_node_set_inline_style(hl_node* node, const char* css_text);
HTMLAYOUT_API void hl_node_set_text(hl_node* node, const char* text);
HTMLAYOUT_API void hl_node_set_state(hl_node* node, uint32_t state_mask);
HTMLAYOUT_API void hl_node_set_intrinsic_size(hl_node* node, float width, float height);
HTMLAYOUT_API void hl_node_clear_intrinsic_size(hl_node* node);
HTMLAYOUT_API void hl_node_set_userdata(hl_node* node, void* userdata);
HTMLAYOUT_API void* hl_node_get_userdata(const hl_node* node);

/* Stylesheets, style resolution & layout */
HTMLAYOUT_API void hl_document_add_ua_stylesheet(hl_document* doc);
HTMLAYOUT_API void hl_document_add_stylesheet(hl_document* doc, const char* css_text);
HTMLAYOUT_API void hl_document_clear_stylesheets(hl_document* doc);
HTMLAYOUT_API void hl_document_resolve_styles(hl_document* doc);

HTMLAYOUT_API void hl_document_layout(hl_document* doc, float viewport_w, float viewport_h,
                                      const hl_text_metrics* metrics);
HTMLAYOUT_API void hl_document_layout_incremental(hl_document* doc, float viewport_w, float viewport_h,
                                                  const hl_text_metrics* metrics);
HTMLAYOUT_API void hl_document_apply_overflow_clipping(hl_document* doc);

HTMLAYOUT_API void hl_node_mark_dirty(hl_node* node);
HTMLAYOUT_API void hl_node_mark_subtree_dirty(hl_node* node);

/* Query results & utilities */
HTMLAYOUT_API bool hl_node_get_box(const hl_node* node, hl_box* out);
HTMLAYOUT_API size_t hl_node_text_run_count(const hl_node* node);
HTMLAYOUT_API bool hl_node_get_text_run(const hl_node* node, size_t index, hl_text_run* out);
HTMLAYOUT_API const char* hl_node_get_style(const hl_node* node, const char* prop_name);
HTMLAYOUT_API hl_node* hl_document_hit_test(hl_document* doc, float x, float y);
HTMLAYOUT_API bool hl_parse_color(const char* css_color, hl_color* out);

#ifdef __cplusplus
}
#endif

#endif /* HTMLAYOUT_HTMLAYOUT_C_H */
