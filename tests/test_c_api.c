#include "htmlayout/htmlayout_c.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_checks = 0;

static void check(int cond, const char* msg) {
    if (!cond) {
        fprintf(stderr, "FAIL: %s\n", msg);
        exit(1);
    }
    ++g_checks;
}

static bool approx(float a, float b) {
    return fabsf(a - b) < 0.5f;
}

static float fixed_width(void* userdata, const char* text, size_t len,
                         const char* font_family, float font_size,
                         const char* font_weight) {
    (void)userdata;
    (void)text;
    (void)font_family;
    (void)font_weight;
    return (float)len * font_size * 0.5f;
}

static float fixed_line_height(void* userdata, const char* font_family,
                               float font_size, const char* font_weight) {
    (void)userdata;
    (void)font_family;
    (void)font_weight;
    return font_size * 1.25f;
}

int main(void) {
    check(hl_version_major() == HTMLAYOUT_VERSION_MAJOR, "version major matches header");
    check(strcmp(hl_version_string(), "0.1.0") == 0, "version string");

    hl_color c;
    check(hl_parse_color("oklch(0.6 0.15 250)", &c), "parse oklch color");
    check(c.a == 255, "oklch color alpha is 255");
    check(hl_parse_color("#336699", &c) && c.r == 0x33 && c.g == 0x66 && c.b == 0x99,
          "parse hex color");
    check(!hl_parse_color("not-a-color", &c), "reject invalid color");

    hl_document* doc = hl_document_create();
    check(doc != NULL, "create document");
    hl_document_add_ua_stylesheet(doc);
    hl_document_add_stylesheet(doc,
        ":root { --accent: #ff5500; }"
        ".container { display: flex; flex-direction: row; width: 400px; padding: 10px; gap: 20px; }"
        ".panel { flex: 1; padding: 8px; }"
        ".btn { width: 100px; height: 30px; background-color: var(--accent); }"
        ".btn:hover { height: 45px; }");

    hl_node* root = hl_node_create_element(doc, "div");
    hl_node_set_class(root, "container");
    hl_document_set_root(doc, root);

    hl_node* panel_a = hl_node_create_element(doc, "div");
    hl_node_set_class(panel_a, "panel");
    hl_node* text_a = hl_node_create_text(doc, "Hello world");
    check(hl_node_append_child(panel_a, text_a), "append text to panel_a");

    hl_node* btn = hl_node_create_element(doc, "button");
    hl_node_set_id(btn, "cta");
    hl_node_set_class(btn, "btn");
    hl_node_set_userdata(btn, (void*)(uintptr_t)0x1234);

    check(hl_node_append_child(root, panel_a), "append panel_a");
    check(hl_node_append_child(root, btn), "append btn");
    check(hl_node_child_count(root) == 2, "root has 2 children");
    check(hl_node_get_userdata(btn) == (void*)(uintptr_t)0x1234, "userdata round-trip");

    hl_text_metrics metrics = {
        .measure_width = fixed_width,
        .line_height = fixed_line_height,
        .ascent = NULL,
        .userdata = NULL
    };

    hl_document_layout(doc, 800.0f, 600.0f, &metrics);

    hl_box root_box, panel_box, btn_box;
    check(hl_node_get_box(root, &root_box), "get root box");
    check(hl_node_get_box(panel_a, &panel_box), "get panel box");
    check(hl_node_get_box(btn, &btn_box), "get btn box");

    check(approx(root_box.content_rect.width, 400.0f), "root content width is 400");
    check(approx(root_box.padding.left, 10.0f), "root padding left is 10");
    check(approx(btn_box.content_rect.width, 100.0f), "btn width is 100");
    check(approx(btn_box.content_rect.height, 30.0f), "btn height is 30");
    /* panel_a flex:1 gets remaining width (400 - 20 gap - 100 btn - 16 padding = 264) */
    check(panel_box.content_rect.width > 200.0f, "panel_a flexed width > 200");
    check(hl_node_text_run_count(text_a) >= 1, "text node has placed runs");

    const char* bg = hl_node_get_style(btn, "background-color");
    check(bg != NULL, "btn background-color resolved");
    const char* custom_var = hl_node_get_style(btn, "--accent");
    check(custom_var != NULL && strstr(custom_var, "#ff5500") != NULL,
          "inherited custom property resolved");

    hl_node* hit = hl_document_hit_test(
        doc,
        root_box.content_rect.x + btn_box.content_rect.x + 5.0f,
        root_box.content_rect.y + btn_box.content_rect.y + 5.0f);
    check(hit == btn, "hitTest finds btn");

    /* Toggle :hover state and run incremental layout */
    hl_node_set_state(btn, HL_STATE_HOVER);
    hl_document_layout_incremental(doc, 800.0f, 600.0f, NULL);
    check(hl_node_get_box(btn, &btn_box), "get updated btn box");
    check(approx(btn_box.content_rect.height, 45.0f), "hover rule updates height to 45");

    hl_document_apply_overflow_clipping(doc);
    hl_document_destroy(doc);

    printf("htmlayout C API test passed (%d checks)\n", g_checks);
    return 0;
}
