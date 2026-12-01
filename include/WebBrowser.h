#ifndef WEB_BROWSER_H
#define WEB_BROWSER_H

#include <Arduino.h>

struct Window;
struct ParsedKey;

// ============================================================
// EyudiOS Next-Gen Web Browser (PSRAM Streaming + TinyCSS)
// ============================================================

enum BrowserNodeType : uint8_t {
    NODE_TEXT = 0,
    NODE_HEADING,
    NODE_LINK,
    NODE_LIST_ITEM,
    NODE_BOX,
    NODE_CODE,
    NODE_HR,
    NODE_IMAGE_ALT,
    NODE_JSON_ROW,
    NODE_BANNER
};

enum TinyStyleFlags : uint8_t {
    STYLE_NONE        = 0,
    STYLE_BOLD        = 1 << 0,
    STYLE_UNDERLINE   = 1 << 1,
    STYLE_LARGE       = 1 << 2,
    STYLE_HIDDEN      = 1 << 3,
    STYLE_QUOTE_BAR   = 1 << 4,
    STYLE_HAS_COLOR   = 1 << 5,
    STYLE_HAS_BG      = 1 << 6,
    STYLE_HAS_BORDER  = 1 << 7
};

struct TinyStyle {
    uint16_t textColor;
    uint16_t bgColor;
    uint16_t borderColor;
    uint8_t  padding;
    uint8_t  marginTop;
    uint8_t  marginBottom;
    uint8_t  textAlign; // 0=left, 1=center, 2=right
    uint8_t  flags;
};

struct StyleRule {
    char      selector[32];
    uint8_t   selectorType; // 0=tag, 1=class (.), 2=id (#), 3=universal (*)
    TinyStyle style;
};

struct RenderNode {
    BrowserNodeType type;
    uint8_t         level;         // heading level (1..4) or indent level
    uint8_t         flags;         // bit 0: startsNewLine
    uint8_t         reserved;
    uint32_t        textOffset;
    uint16_t        textLen;
    uint32_t        hrefOffset;
    uint16_t        hrefLen;
    TinyStyle       style;
};

struct LayoutLine {
    int16_t  x;
    int16_t  y;
    int16_t  w;
    int16_t  h;
    int16_t  boxX;
    int16_t  boxY;
    int16_t  boxW;
    int16_t  boxH;
    uint32_t textOffset;
    uint16_t textLen;
    uint16_t textColor;
    uint16_t bgColor;
    uint16_t borderColor;
    uint8_t  styleFlags;
    uint8_t  isHr;
    int16_t  linkIndex; // -1 if non-link, else index into LinkHitBox[]
};

struct LinkHitBox {
    int16_t  docX;
    int16_t  docY;
    int16_t  w;
    int16_t  h;
    uint32_t hrefOffset;
    uint16_t hrefLen;
    int16_t  nodeIndex;
};

// Public browser state for input/UI integration
extern bool   urlInputActive;
extern String urlInputBuffer;

// Lifecycle & Navigation
void openWebBrowser(const String &initialUrl = "");
void closeWebBrowser();
void webBrowserLoad(String url);
void webBrowserLoad(String url, bool pushHistory);
void webBrowserStop();
void webBrowserReload();
void webBrowserBack();
void webBrowserForward();
void webBrowserHome();

// Rendering & Input
void renderWebBrowser(Window &w);
bool handleWebBrowserClick(Window &w, int mx, int my);
bool handleWebBrowserMouseMove(Window &w, int mx, int my);
void handleWebBrowserWheel(int delta);
bool handleWebBrowserEscape();
void handleWebBrowserInputKey(ParsedKey pk);

#endif // WEB_BROWSER_H
