#pragma once
#ifndef TYPES_ELEMENTS_H
#define TYPES_ELEMENTS_H

#include <stdbool.h>
#include <stddef.h>
#include "types/styles.h"
#include "types/buttons.h"
#include "types/inputs.h"
#include "types/texts.h"
#include "types/scene.h"
#include "types/webview.h"
#include "types/images.h"

typedef enum {
    ELEMENT_DIV,
    ELEMENT_MAIN,
    ELEMENT_ASIDE,
    ELEMENT_NAV,
    ELEMENT_SECTION,
    ELEMENT_FOOTER,
    ELEMENT_BUTTON,
    ELEMENT_INPUT,
    ELEMENT_TEXT,
    ELEMENT_VULKAN,
    ELEMENT_WEBVIEW,
    ELEMENT_IMAGE,
} ElementKind;

typedef struct Element {
    ElementKind     kind;
    Style           style;
    Style           hover;
    bool            has_hover;
    Style           mobile;       // style and hover while the window is narrow, if has_mobile
    Style           mobile_hover;
    bool            has_mobile;
    Button          button;
    Input           input;
    Text            text;
    Scene           scene;
    WebView         webview;
    Image          *image; // NULL = nothing to show yet
    struct Element *children;
    size_t          children_len;
} Element;

#endif
