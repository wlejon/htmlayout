#include "htmlayout/htmlayout_c.h"

#include <stdio.h>
#include <stdlib.h>

int main(void) {
    hl_document* doc = hl_document_create();
    hl_document_add_ua_stylesheet(doc);
    hl_document_add_stylesheet(doc,
        ".row { display: flex; width: 320px; padding: 12px; gap: 10px; }"
        ".sidebar { width: 80px; height: 100px; }"
        ".main { flex: 1; padding: 8px; }");

    hl_node* row = hl_node_create_element(doc, "div");
    hl_node_set_class(row, "row");
    hl_document_set_root(doc, row);

    hl_node* sidebar = hl_node_create_element(doc, "aside");
    hl_node_set_class(sidebar, "sidebar");

    hl_node* main_box = hl_node_create_element(doc, "main");
    hl_node_set_class(main_box, "main");
    hl_node* label = hl_node_create_text(doc, "Rendered via C11 API");
    hl_node_append_child(main_box, label);

    hl_node_append_child(row, sidebar);
    hl_node_append_child(row, main_box);

    hl_document_layout(doc, 800.0f, 600.0f, NULL);

    hl_box side_box = {0};
    hl_box body_box = {0};
    if (!hl_node_get_box(sidebar, &side_box) || !hl_node_get_box(main_box, &body_box)) {
        fprintf(stderr, "Failed to read layout boxes\n");
        hl_document_destroy(doc);
        return 1;
    }

    printf("htmlayout %s\n", hl_version_string());
    printf("sidebar: (%.1f, %.1f) %.1fx%.1f\n",
           side_box.content_rect.x, side_box.content_rect.y,
           side_box.content_rect.width, side_box.content_rect.height);
    printf("main:    (%.1f, %.1f) %.1fx%.1f\n",
           body_box.content_rect.x, body_box.content_rect.y,
           body_box.content_rect.width, body_box.content_rect.height);

    hl_document_destroy(doc);
    return 0;
}
