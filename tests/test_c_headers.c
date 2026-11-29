#include "htmlayout/htmlayout_c.h"

int htmlayout_c_header_smoke(void) {
    return hl_version_major() == HTMLAYOUT_VERSION_MAJOR ? 0 : 1;
}
