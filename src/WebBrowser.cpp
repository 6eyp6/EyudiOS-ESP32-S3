#include "WebBrowser.h"
#include "Globals.h"
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include <esp_heap_caps.h>
#include <esp_task_wdt.h>
#include <esp_wifi.h>
#include <mbedtls/platform.h>
#include <new>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <freertos/semphr.h>
#include <ctype.h>
#include <string.h>
#include <stdlib.h>

extern "C" bool xPortcheckValidStackMem(const void *ptr);

// ============================================================
// === PSRAM ARENA CONSTANTS & LIMITS ===
// ============================================================
static constexpr int      WB_MAX_NODES         = 512;
static constexpr int      WB_MAX_STYLE_RULES   = 96;
static constexpr int      WB_MAX_LAYOUT_LINES  = 1024;
static constexpr int      WB_MAX_LINK_BOXES    = 256;
static constexpr uint32_t WB_TEXT_ARENA_SIZE   = 65536;  // 64 KB PSRAM
static constexpr uint32_t WB_CSS_ARENA_SIZE    = 16384;  // 16 KB PSRAM
static constexpr size_t   WB_STREAM_CHUNK_SIZE = 512;
static constexpr size_t   WB_MAX_DOWNLOAD_SIZE = 131072; // 128 KB max stream
static constexpr int      WB_MAX_HISTORY       = 16;
static constexpr uint32_t WB_NET_STACK_BYTES   = 12288;  // 12 KB static stack

// ============================================================
// === PUBLIC & INTERNAL BROWSER STATE ===
// ============================================================
bool   urlInputActive = false;
String urlInputBuffer = "";

static RenderNode *wbNodes       = nullptr;
static StyleRule  *wbStyleRules  = nullptr;
static LayoutLine *wbLayoutLines = nullptr;
static LinkHitBox *wbLinkBoxes   = nullptr;
static char       *wbTextArena   = nullptr;
static char       *wbCssArena    = nullptr;
static uint8_t    *wbChunkBuf    = nullptr;
static bool        wbArenasReady = false;

static int      wbNodeCount       = 0;
static int      wbStyleRuleCount  = 0;
static int      wbLayoutCount     = 0;
static int      wbLinkBoxCount    = 0;
static uint32_t wbTextUsed        = 0;
static uint32_t wbCssUsed         = 0;

static uint16_t wbPageBgColor     = 0;
static uint16_t wbPageTextColor   = 0;
static bool     wbPageHasCustomBg = false;
static char     wbPageTitle[64]   = "Web Browser";
static int      wbLastHttpCode    = 0;
static uint32_t wbLastBytesRead   = 0;

static bool wbLayoutDirty   = true;
static int  wbLayoutWidth   = 0;
static int  wbTotalDocH     = 0;
static int  wbHoveredLink   = -1;
static int  wbFocusedLink   = -1;
static int  wbHoveredBtn    = -1; // 0:Back, 1:Fwd, 2:Reload/Stop, 3:Home, 4:URL

// Navigation history
static String wbHistory[WB_MAX_HISTORY];
static int    wbHistoryCount = 0;
static int    wbHistoryIndex = -1;

// Concurrency & single persistent network task (wb_net_task)
static SemaphoreHandle_t wbMutex         = nullptr;
static TaskHandle_t      wbNetTaskHandle = nullptr;
static StaticTask_t      wbNetTaskTCB;
static StackType_t      *wbNetTaskStack  = nullptr;
static volatile bool     wbCancelRequest = false;
static volatile uint32_t wbRequestSeq    = 0;
static String            wbPendingUrl    = "";
static bool              wbPendingPush   = true;

// ============================================================
// === COLOR & MEMORY HELPERS ===
// ============================================================
static inline uint16_t rgb565(uint8_t r, uint8_t g, uint8_t b) {
    return videodisplay.RGB(r, g, b);
}

static uint8_t colorLuminance(uint16_t c) {
    uint8_t r = ((c >> 11) & 0x1F) * 255 / 31;
    uint8_t g = ((c >> 5)  & 0x3F) * 255 / 63;
    uint8_t b = (c         & 0x1F) * 255 / 31;
    return (uint8_t)((r * 77 + g * 150 + b * 29) >> 8);
}

static void *psramAllocOrDram(size_t bytes) {
    void *p = heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!p) p = heap_caps_malloc(bytes, MALLOC_CAP_8BIT);
    return p;
}

static void *wbMbedtlsCalloc(size_t n, size_t size) {
    void *p = heap_caps_calloc(n, size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!p) p = heap_caps_calloc(n, size, MALLOC_CAP_8BIT);
    return p;
}

static void wbMbedtlsFree(void *ptr) {
    if (ptr) heap_caps_free(ptr);
}

static void ensureMbedtlsUsesPsram() {
    static bool hooked = false;
    if (!hooked) {
        mbedtls_platform_set_calloc_free(wbMbedtlsCalloc, wbMbedtlsFree);
        hooked = true;
    }
}

static WiFiClientSecure *createPsramSecureClient() {
    void *mem = psramAllocOrDram(sizeof(WiFiClientSecure));
    if (!mem) return nullptr;
    WiFiClientSecure *c = new (mem) WiFiClientSecure();
    c->setInsecure();
    c->setTimeout(12);
    c->setHandshakeTimeout(12);
    return c;
}

static void destroyPsramSecureClient(WiFiClientSecure *c) {
    if (!c) return;
    c->stop();
    c->~WiFiClientSecure();
    heap_caps_free(c);
}

static WiFiClient *createPsramPlainClient() {
    void *mem = psramAllocOrDram(sizeof(WiFiClient));
    if (!mem) return nullptr;
    WiFiClient *c = new (mem) WiFiClient();
    c->setTimeout(12);
    return c;
}

static void destroyPsramPlainClient(WiFiClient *c) {
    if (!c) return;
    c->stop();
    c->~WiFiClient();
    heap_caps_free(c);
}

static bool ensureBrowserBuffers() {
    if (!wbMutex) {
        wbMutex = xSemaphoreCreateRecursiveMutex();
    }
    if (wbArenasReady) return true;

    wbNodes       = (RenderNode*)psramAllocOrDram(WB_MAX_NODES        * sizeof(RenderNode));
    wbStyleRules  = (StyleRule*) psramAllocOrDram(WB_MAX_STYLE_RULES  * sizeof(StyleRule));
    wbLayoutLines = (LayoutLine*)psramAllocOrDram(WB_MAX_LAYOUT_LINES * sizeof(LayoutLine));
    wbLinkBoxes   = (LinkHitBox*)psramAllocOrDram(WB_MAX_LINK_BOXES   * sizeof(LinkHitBox));
    wbTextArena   = (char*)      psramAllocOrDram(WB_TEXT_ARENA_SIZE);
    wbCssArena    = (char*)      psramAllocOrDram(WB_CSS_ARENA_SIZE);
    wbChunkBuf    = (uint8_t*)   psramAllocOrDram(WB_STREAM_CHUNK_SIZE);

    if (!wbNodes || !wbStyleRules || !wbLayoutLines || !wbLinkBoxes || !wbTextArena || !wbCssArena || !wbChunkBuf) {
        logCat(LOG_NET, "[BROWSER] PSRAM arena allocation failed!");
        return false;
    }

    wbPageBgColor   = rgb565(10, 15, 24);
    wbPageTextColor = rgb565(220, 232, 245);
    wbArenasReady   = true;
    return true;
}

static void resetDocumentUnlocked() {
    wbNodeCount       = 0;
    wbStyleRuleCount  = 0;
    wbLayoutCount     = 0;
    wbLinkBoxCount    = 0;
    wbTextUsed        = 0;
    wbCssUsed         = 0;
    wbPageHasCustomBg = false;
    wbPageBgColor     = rgb565(10, 15, 24);
    wbPageTextColor   = rgb565(220, 232, 245);
    strcpy(wbPageTitle, "Web Browser");
    wbLayoutDirty     = true;
    wbTotalDocH       = 0;
    wbHoveredLink     = -1;
    wbFocusedLink     = -1;
    webBrowserScrollY = 0;
}

static uint32_t arenaAllocString(const char *s, uint16_t len, uint16_t &outLen) {
    if (!wbTextArena || !s || len == 0) { outLen = 0; return 0; }
    if (wbTextUsed + len + 1 >= WB_TEXT_ARENA_SIZE) {
        if (wbTextUsed + 2 >= WB_TEXT_ARENA_SIZE) { outLen = 0; return 0; }
        len = (uint16_t)(WB_TEXT_ARENA_SIZE - wbTextUsed - 2);
    }
    uint32_t off = wbTextUsed;
    memcpy(wbTextArena + off, s, len);
    wbTextArena[off + len] = '\0';
    wbTextUsed += len + 1;
    outLen = len;
    return off;
}

static uint32_t arenaAllocCStr(const char *s, uint16_t &outLen) {
    if (!s) { outLen = 0; return 0; }
    size_t n = strlen(s);
    if (n > 2048) n = 2048;
    return arenaAllocString(s, (uint16_t)n, outLen);
}

static TinyStyle makeDefaultStyle() {
    TinyStyle st;
    memset(&st, 0, sizeof(st));
    return st;
}

static void mergeStyle(TinyStyle &dst, const TinyStyle &src) {
    if (src.flags & STYLE_HAS_COLOR)  { dst.textColor   = src.textColor;   dst.flags |= STYLE_HAS_COLOR; }
    if (src.flags & STYLE_HAS_BG)     { dst.bgColor     = src.bgColor;     dst.flags |= STYLE_HAS_BG; }
    if (src.flags & STYLE_HAS_BORDER) { dst.borderColor = src.borderColor; dst.flags |= STYLE_HAS_BORDER; }
    if (src.flags & STYLE_BOLD)       dst.flags |= STYLE_BOLD;
    if (src.flags & STYLE_UNDERLINE)  dst.flags |= STYLE_UNDERLINE;
    if (src.flags & STYLE_LARGE)      dst.flags |= STYLE_LARGE;
    if (src.flags & STYLE_HIDDEN)     dst.flags |= STYLE_HIDDEN;
    if (src.flags & STYLE_QUOTE_BAR)  dst.flags |= STYLE_QUOTE_BAR;
    if (src.padding > 0)              dst.padding = src.padding;
    if (src.marginTop > 0)            dst.marginTop = src.marginTop;
    if (src.marginBottom > 0)         dst.marginBottom = src.marginBottom;
    if (src.textAlign > 0)            dst.textAlign = src.textAlign;
}

static bool addRenderNode(BrowserNodeType type, const char *text, const char *href,
                          const TinyStyle &style, uint8_t level = 0, bool startsNewLine = true) {
    if (!wbNodes || wbNodeCount >= WB_MAX_NODES) return false;
    if (style.flags & STYLE_HIDDEN) return false;

    RenderNode &n = wbNodes[wbNodeCount];
    memset(&n, 0, sizeof(n));
    n.type  = type;
    n.level = level;
    n.flags = startsNewLine ? 1 : 0;
    n.style = style;

    if (text && text[0] != '\0') {
        n.textOffset = arenaAllocCStr(text, n.textLen);
    }
    if (href && href[0] != '\0') {
        n.hrefOffset = arenaAllocCStr(href, n.hrefLen);
    }
    wbNodeCount++;
    return true;
}

// ============================================================
// === TINYCSS ENGINE (StyleRule + TinyStyle) ===
// ============================================================
static int hexVal(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static bool parseCssColor(const String &rawVal, uint16_t &outColor) {
    String v = rawVal;
    v.trim();
    v.toLowerCase();
    // Strip trailing !important
    int imp = v.indexOf("!important");
    if (imp != -1) { v = v.substring(0, imp); v.trim(); }
    if (v.length() == 0 || v == "transparent" || v == "none" || v == "inherit" || v == "initial") {
        return false;
    }

    // #RGB or #RRGGBB
    if (v[0] == '#') {
        if (v.length() == 4) {
            int r = hexVal(v[1]), g = hexVal(v[2]), b = hexVal(v[3]);
            if (r >= 0 && g >= 0 && b >= 0) {
                outColor = rgb565((uint8_t)(r * 17), (uint8_t)(g * 17), (uint8_t)(b * 17));
                return true;
            }
        } else if (v.length() >= 7) {
            int r1 = hexVal(v[1]), r2 = hexVal(v[2]);
            int g1 = hexVal(v[3]), g2 = hexVal(v[4]);
            int b1 = hexVal(v[5]), b2 = hexVal(v[6]);
            if (r1 >= 0 && r2 >= 0 && g1 >= 0 && g2 >= 0 && b1 >= 0 && b2 >= 0) {
                outColor = rgb565((uint8_t)((r1 << 4) | r2), (uint8_t)((g1 << 4) | g2), (uint8_t)((b1 << 4) | b2));
                return true;
            }
        }
        return false;
    }

    // rgb(r, g, b) / rgba(r, g, b, a)
    if (v.startsWith("rgb(") || v.startsWith("rgba(")) {
        int lp = v.indexOf('(');
        int rp = v.indexOf(')', lp + 1);
        if (lp != -1 && rp != -1) {
            int r = 0, g = 0, b = 0;
            if (sscanf(v.substring(lp + 1, rp).c_str(), "%d , %d , %d", &r, &g, &b) == 3) {
                outColor = rgb565((uint8_t)constrain(r, 0, 255), (uint8_t)constrain(g, 0, 255), (uint8_t)constrain(b, 0, 255));
                return true;
            }
        }
        return false;
    }

    struct NamedColor { const char *name; uint8_t r, g, b; };
    static const NamedColor palette[] = {
        {"black",       0,   0,   0},   {"white",       255, 255, 255},
        {"red",         235, 65,  65},  {"green",       40,  185, 85},
        {"blue",        65,  145, 255}, {"yellow",      250, 220, 60},
        {"cyan",        0,   220, 235}, {"aqua",        0,   230, 230},
        {"magenta",     230, 75,  220}, {"orange",      255, 155, 45},
        {"purple",      165, 90,  235}, {"pink",        255, 150, 190},
        {"gray",        140, 145, 155}, {"grey",        140, 145, 155},
        {"lightgray",   205, 210, 218}, {"lightgrey",   205, 210, 218},
        {"darkgray",    80,  86,  96},  {"darkgrey",    80,  86,  96},
        {"silver",      192, 196, 202}, {"navy",        20,  40,  110},
        {"teal",        0,   145, 145}, {"lime",        80,  245, 80},
        {"gold",        255, 205, 40},  {"coral",       255, 125, 85},
        {"tomato",      255, 99,  71},  {"crimson",     220, 40,  70},
        {"indigo",      85,  60,  195}, {"violet",      195, 125, 240},
        {"brown",       155, 75,  45},  {"maroon",      135, 30,  35},
        {"olive",       135, 140, 35},  {"skyblue",     115, 200, 245},
        {"dodgerblue",  45,  145, 255}, {"steelblue",   75,  130, 180},
        {"forestgreen", 40,  145, 55},  {"seagreen",    46,  155, 100},
        {"slategray",   112, 128, 144}, {"midnightblue",25,  30,  75},
        {"whitesmoke",  242, 244, 248}, {"aliceblue",   235, 245, 255}
    };
    for (size_t i = 0; i < sizeof(palette) / sizeof(palette[0]); i++) {
        if (v == palette[i].name) {
            outColor = rgb565(palette[i].r, palette[i].g, palette[i].b);
            return true;
        }
    }
    return false;
}

static uint8_t parseCssPx(const String &rawVal, uint8_t maxVal = 16) {
    int n = atoi(rawVal.c_str());
    if (n < 0) n = 0;
    if (n > maxVal) n = maxVal;
    return (uint8_t)n;
}

static void parseCssDeclarations(const char *decls, size_t len, TinyStyle &st) {
    size_t i = 0;
    while (i < len) {
        while (i < len && (decls[i] == ' ' || decls[i] == '\t' || decls[i] == '\r' || decls[i] == '\n' || decls[i] == ';')) i++;
        if (i >= len) break;

        size_t propStart = i;
        while (i < len && decls[i] != ':' && decls[i] != ';') i++;
        if (i >= len || decls[i] != ':') {
            while (i < len && decls[i] != ';') i++;
            continue;
        }
        String prop;
        prop.reserve(i - propStart);
        for (size_t k = propStart; k < i; k++) prop += decls[k];
        prop.trim();
        prop.toLowerCase();

        i++; // skip ':'
        size_t valStart = i;
        while (i < len && decls[i] != ';') i++;
        String val;
        val.reserve(i - valStart);
        for (size_t k = valStart; k < i; k++) val += decls[k];
        val.trim();

        if (prop == "color") {
            uint16_t c;
            if (parseCssColor(val, c)) { st.textColor = c; st.flags |= STYLE_HAS_COLOR; }
        } else if (prop == "background-color" || prop == "background") {
            // Handle shorthand like "background: #1a2b3c url(...) no-repeat"
            int sp = val.indexOf(' ');
            String tok = (sp != -1 && !val.startsWith("rgb")) ? val.substring(0, sp) : val;
            uint16_t c;
            if (parseCssColor(tok, c)) { st.bgColor = c; st.flags |= STYLE_HAS_BG; }
        } else if (prop == "border-color") {
            uint16_t c;
            if (parseCssColor(val, c)) { st.borderColor = c; st.flags |= STYLE_HAS_BORDER; }
        } else if (prop == "border" || prop == "border-left" || prop == "border-top" || prop == "border-bottom") {
            String low = val; low.toLowerCase();
            if (low != "none" && low != "0") {
                st.flags |= STYLE_HAS_BORDER;
                st.borderColor = rgb565(90, 140, 190);
                // Look for color token inside border shorthand (e.g. "1px solid #00aaff")
                int pos = 0;
                while (pos < (int)val.length()) {
                    while (pos < (int)val.length() && val[pos] == ' ') pos++;
                    int end = pos;
                    if (val.substring(pos).startsWith("rgb(") || val.substring(pos).startsWith("rgba(")) {
                        end = val.indexOf(')', pos);
                        end = (end == -1) ? val.length() : end + 1;
                    } else {
                        while (end < (int)val.length() && val[end] != ' ') end++;
                    }
                    String part = val.substring(pos, end);
                    uint16_t c;
                    if (parseCssColor(part, c)) { st.borderColor = c; break; }
                    pos = end + 1;
                }
            }
        } else if (prop == "padding" || prop == "padding-left" || prop == "padding-top") {
            st.padding = max(st.padding, parseCssPx(val, 10));
        } else if (prop == "margin") {
            uint8_t m = parseCssPx(val, 12);
            st.marginTop = max(st.marginTop, m);
            st.marginBottom = max(st.marginBottom, m);
        } else if (prop == "margin-top") {
            st.marginTop = parseCssPx(val, 14);
        } else if (prop == "margin-bottom") {
            st.marginBottom = parseCssPx(val, 14);
        } else if (prop == "text-align") {
            String low = val; low.toLowerCase();
            if (low == "center") st.textAlign = 1;
            else if (low == "right") st.textAlign = 2;
            else st.textAlign = 0;
        } else if (prop == "font-weight") {
            String low = val; low.toLowerCase();
            if (low == "bold" || atoi(low.c_str()) >= 600) st.flags |= STYLE_BOLD;
        } else if (prop == "font-size") {
            String low = val; low.toLowerCase();
            if (low == "large" || low == "x-large" || low == "xx-large" || atoi(low.c_str()) >= 18) {
                st.flags |= STYLE_LARGE;
            }
        } else if (prop == "text-decoration") {
            String low = val; low.toLowerCase();
            if (low.indexOf("underline") != -1) st.flags |= STYLE_UNDERLINE;
        } else if (prop == "display") {
            String low = val; low.toLowerCase();
            if (low == "none") st.flags |= STYLE_HIDDEN;
        }
    }
}

static void parseTinyCssBlock(const char *css, size_t len) {
    if (!wbStyleRules || !css || len == 0) return;
    size_t i = 0;
    while (i < len && wbStyleRuleCount < WB_MAX_STYLE_RULES) {
        // Skip whitespace & CSS comments
        while (i < len) {
            if (i + 1 < len && css[i] == '/' && css[i + 1] == '*') {
                i += 2;
                while (i + 1 < len && !(css[i] == '*' && css[i + 1] == '/')) i++;
                if (i + 1 < len) i += 2;
            } else if (isspace((unsigned char)css[i])) {
                i++;
            } else {
                break;
            }
        }
        if (i >= len) break;

        // Skip @rules (@media, @keyframes, @import, @font-face)
        if (css[i] == '@') {
            int depth = 0;
            while (i < len) {
                if (css[i] == '{') depth++;
                else if (css[i] == '}') { if (depth > 0) depth--; if (depth == 0) { i++; break; } }
                else if (css[i] == ';' && depth == 0) { i++; break; }
                i++;
            }
            continue;
        }

        size_t selStart = i;
        while (i < len && css[i] != '{' && css[i] != '}') i++;
        if (i >= len || css[i] != '{') { i++; continue; }
        size_t selEnd = i;
        i++; // skip '{'

        size_t bodyStart = i;
        int depth = 1;
        while (i < len && depth > 0) {
            if (css[i] == '{') depth++;
            else if (css[i] == '}') depth--;
            if (depth > 0) i++;
        }
        size_t bodyEnd = i;
        if (i < len && css[i] == '}') i++;

        TinyStyle parsed = makeDefaultStyle();
        parseCssDeclarations(css + bodyStart, bodyEnd - bodyStart, parsed);

        // Split comma-separated selectors: "h1, h2, .card"
        size_t sp = selStart;
        while (sp < selEnd && wbStyleRuleCount < WB_MAX_STYLE_RULES) {
            size_t comma = sp;
            while (comma < selEnd && css[comma] != ',') comma++;

            String sel;
            for (size_t k = sp; k < comma; k++) sel += css[k];
            sel.trim();
            sel.toLowerCase();

            // Strip pseudo-classes like :hover, :visited (keep base selector if not :hover)
            bool isPseudo = (sel.indexOf(':') != -1);
            if (!isPseudo && sel.length() > 0) {
                // Take last descendant part (e.g. "div .card" -> ".card")
                int lastSpace = sel.lastIndexOf(' ');
                if (lastSpace != -1) sel = sel.substring(lastSpace + 1);
                sel.trim();

                if (sel.length() > 0) {
                    StyleRule &r = wbStyleRules[wbStyleRuleCount];
                    memset(&r, 0, sizeof(r));
                    if (sel[0] == '.') {
                        r.selectorType = 1;
                        sel = sel.substring(1);
                    } else if (sel[0] == '#') {
                        r.selectorType = 2;
                        sel = sel.substring(1);
                    } else if (sel == "*") {
                        r.selectorType = 3;
                    } else {
                        r.selectorType = 0;
                    }
                    strncpy(r.selector, sel.c_str(), sizeof(r.selector) - 1);
                    r.style = parsed;
                    wbStyleRuleCount++;

                    // Apply body background/color immediately to page canvas
                    if (r.selectorType == 0 && (strcmp(r.selector, "body") == 0 || strcmp(r.selector, "html") == 0)) {
                        if (parsed.flags & STYLE_HAS_BG) {
                            wbPageBgColor = parsed.bgColor;
                            wbPageHasCustomBg = true;
                        }
                        if (parsed.flags & STYLE_HAS_COLOR) {
                            wbPageTextColor = parsed.textColor;
                        }
                    }
                }
            }
            sp = comma + 1;
        }
    }
}

static void applyMatchingRules(const char *tag, const String &classList, const String &idAttr, TinyStyle &outStyle) {
    if (!wbStyleRules || wbStyleRuleCount == 0) return;

    // Specificity order: universal (*) -> tag -> .class -> #id
    for (int pass = 0; pass < 4; pass++) {
        for (int i = 0; i < wbStyleRuleCount; i++) {
            const StyleRule &r = wbStyleRules[i];
            bool match = false;
            if (pass == 0 && r.selectorType == 3) {
                match = true;
            } else if (pass == 1 && r.selectorType == 0 && tag && strcmp(r.selector, tag) == 0) {
                match = true;
            } else if (pass == 2 && r.selectorType == 1 && classList.length() > 0) {
                // Token match inside space-separated class list
                int pos = 0;
                while (pos < (int)classList.length()) {
                    while (pos < (int)classList.length() && classList[pos] == ' ') pos++;
                    int end = pos;
                    while (end < (int)classList.length() && classList[end] != ' ') end++;
                    if (end > pos) {
                        if ((size_t)(end - pos) == strlen(r.selector) &&
                            strncasecmp(classList.c_str() + pos, r.selector, end - pos) == 0) {
                            match = true;
                            break;
                        }
                    }
                    pos = end + 1;
                }
            } else if (pass == 3 && r.selectorType == 2 && idAttr.length() > 0) {
                if (idAttr.equalsIgnoreCase(r.selector)) match = true;
            }
            if (match) mergeStyle(outStyle, r.style);
        }
    }
}

// ============================================================
// === URL NORMALIZER & RELATIVE RESOLVER ===
// ============================================================
static String normalizeInputUrl(String u) {
    u.trim();
    if (u.length() == 0) return "eyudio://home";
    if (u.startsWith("http://") || u.startsWith("https://") || u.startsWith("eyudio://")) {
        return u;
    }
    return "https://" + u;
}

static String resolveUrl(const String &baseUrl, const String &hrefRaw) {
    String href = hrefRaw;
    href.trim();
    if (href.length() == 0) return baseUrl;
    if (href.startsWith("javascript:") || href.startsWith("mailto:") || href.startsWith("tel:")) {
        return "";
    }
    if (href.startsWith("http://") || href.startsWith("https://") || href.startsWith("eyudio://")) {
        return href;
    }

    int schemeEnd = baseUrl.indexOf("://");
    if (schemeEnd == -1) return href;
    String scheme = baseUrl.substring(0, schemeEnd);
    int hostStart = schemeEnd + 3;
    int pathStart = baseUrl.indexOf('/', hostStart);
    String origin = (pathStart == -1) ? baseUrl : baseUrl.substring(0, pathStart);

    if (href.startsWith("//")) {
        return scheme + ":" + href;
    }
    if (href[0] == '#') {
        return baseUrl; // In-page anchor
    }
    if (href[0] == '/') {
        return origin + href;
    }
    if (href[0] == '?') {
        int q = baseUrl.indexOf('?');
        String noQuery = (q == -1) ? baseUrl : baseUrl.substring(0, q);
        return noQuery + href;
    }

    // Relative path against base directory
    String basePath = (pathStart == -1) ? "/" : baseUrl.substring(pathStart);
    int q = basePath.indexOf('?');
    if (q != -1) basePath = basePath.substring(0, q);
    int lastSlash = basePath.lastIndexOf('/');
    String dir = (lastSlash == -1) ? "/" : basePath.substring(0, lastSlash + 1);
    return origin + dir + href;
}

// ============================================================
// === UTF-8 / TURKISH & HTML ENTITY SANITIZER ===
// ============================================================
static void appendSanitizedChar(String &out, uint8_t b, uint8_t &utf8Lead, uint8_t &utf8Extra) {
    if (utf8Extra > 0) {
        utf8Extra--;
        return;
    }
    if (utf8Lead != 0) {
        uint8_t lead = utf8Lead;
        utf8Lead = 0;
        if (lead == 0xC3) {
            if      (b == 0xA7) out += 'c'; // ç
            else if (b == 0x87) out += 'C'; // Ç
            else if (b == 0xB6) out += 'o'; // ö
            else if (b == 0x96) out += 'O'; // Ö
            else if (b == 0xBC) out += 'u'; // ü
            else if (b == 0x9C) out += 'U'; // Ü
            else if (b == 0xA9 || b == 0xA8) out += 'e';
            else if (b == 0xA1 || b == 0xA0 || b == 0xA2) out += 'a';
            else if (b == 0xA4) out += 'a';
            else if (b == 0xB3 || b == 0xB2) out += 'o';
            else if (b == 0xAD || b == 0xAC) out += 'i';
            else if (b == 0x97) out += 'x';
            else out += ' ';
        } else if (lead == 0xC4) {
            if      (b == 0x9F) out += 'g'; // ğ
            else if (b == 0x9E) out += 'G'; // Ğ
            else if (b == 0xB1) out += 'i'; // ı
            else if (b == 0xB0) out += 'I'; // İ
            else out += ' ';
        } else if (lead == 0xC5) {
            if      (b == 0x9F) out += 's'; // ş
            else if (b == 0x9E) out += 'S'; // Ş
            else out += ' ';
        } else if (lead == 0xC2) {
            if      (b == 0xA0) out += ' '; // nbsp
            else if (b == 0xA9) out += "(c)";
            else if (b == 0xAE) out += "(R)";
            else if (b == 0xB7) out += '-';
            else if (b == 0xAB || b == 0xBB) out += '"';
        }
        return;
    }

    if (b < 0x80) {
        if (b >= 32 && b <= 126) out += (char)b;
        else if (b == '\n' || b == '\t' || b == '\r') out += (char)b;
    } else if (b == 0xC2 || b == 0xC3 || b == 0xC4 || b == 0xC5) {
        utf8Lead = b;
    } else if (b == 0xE2) {
        // Common punctuation (quotes, dashes, bullets) -> skip 2 continuation bytes, emit '-' or space
        utf8Extra = 2;
        out += '-';
    } else if ((b & 0xE0) == 0xC0) {
        utf8Extra = 1;
    } else if ((b & 0xF0) == 0xE0) {
        utf8Extra = 2;
    } else if ((b & 0xF8) == 0xF0) {
        utf8Extra = 3;
    }
}

static String decodeEntitiesAndClean(const String &raw, bool preserveNewlines = false) {
    String out;
    out.reserve(raw.length());
    uint8_t utf8Lead = 0, utf8Extra = 0;
    bool prevSpace = false;

    for (size_t i = 0; i < raw.length(); i++) {
        char c = raw[i];
        if (c == '&') {
            int semi = raw.indexOf(';', i + 1);
            if (semi != -1 && semi - (int)i <= 10) {
                String ent = raw.substring(i + 1, semi);
                String rep = "";
                if      (ent == "amp")   rep = "&";
                else if (ent == "lt")    rep = "<";
                else if (ent == "gt")    rep = ">";
                else if (ent == "quot")  rep = "\"";
                else if (ent == "apos" || ent == "#39") rep = "'";
                else if (ent == "nbsp")  rep = " ";
                else if (ent == "copy")  rep = "(c)";
                else if (ent == "reg")   rep = "(R)";
                else if (ent == "mdash" || ent == "ndash") rep = "-";
                else if (ent == "bull")  rep = "*";
                else if (ent == "rarr")  rep = "->";
                else if (ent == "larr")  rep = "<-";
                else if (ent == "hellip")rep = "...";
                else if (ent == "ccedil")rep = "c";
                else if (ent == "Ccedil")rep = "C";
                else if (ent == "uuml")  rep = "u";
                else if (ent == "Uuml")  rep = "U";
                else if (ent == "ouml")  rep = "o";
                else if (ent == "Ouml")  rep = "O";
                else if (ent.startsWith("#x") || ent.startsWith("#X")) {
                    long code = strtol(ent.c_str() + 2, NULL, 16);
                    if (code >= 32 && code <= 126) rep += (char)code;
                    else if (code == 0xE7) rep = "c"; else if (code == 0xC7) rep = "C";
                    else if (code == 0xF6) rep = "o"; else if (code == 0xD6) rep = "O";
                    else if (code == 0xFC) rep = "u"; else if (code == 0xDC) rep = "U";
                    else if (code == 0x11F) rep = "g"; else if (code == 0x11E) rep = "G";
                    else if (code == 0x131) rep = "i"; else if (code == 0x130) rep = "I";
                    else if (code == 0x15F) rep = "s"; else if (code == 0x15E) rep = "S";
                    else rep = " ";
                } else if (ent.startsWith("#")) {
                    long code = atol(ent.c_str() + 1);
                    if (code >= 32 && code <= 126) rep += (char)code;
                    else if (code == 231) rep = "c"; else if (code == 199) rep = "C";
                    else if (code == 246) rep = "o"; else if (code == 214) rep = "O";
                    else if (code == 252) rep = "u"; else if (code == 220) rep = "U";
                    else if (code == 287) rep = "g"; else if (code == 286) rep = "G";
                    else if (code == 305) rep = "i"; else if (code == 304) rep = "I";
                    else if (code == 351) rep = "s"; else if (code == 350) rep = "S";
                    else rep = " ";
                }
                if (rep.length() > 0) {
                    out += rep;
                    prevSpace = (rep == " ");
                    i = semi;
                    continue;
                }
            }
        }

        if (!preserveNewlines && (c == '\r' || c == '\n' || c == '\t' || c == ' ')) {
            if (!prevSpace && out.length() > 0) {
                out += ' ';
                prevSpace = true;
            }
            continue;
        }
        prevSpace = false;
        appendSanitizedChar(out, (uint8_t)c, utf8Lead, utf8Extra);
    }
    if (!preserveNewlines) out.trim();
    return out;
}

// ============================================================
// === INCREMENTAL STREAMING HTML + TINYCSS PARSER ===
// ============================================================
struct ElementFrame {
    char      tag[16];
    TinyStyle style;
    bool      isHidden;
    bool      isLink;
    bool      isCode;
    bool      isPre;
    bool      isBox;
    uint8_t   headingLevel;
};

struct HtmlStreamParser {
    enum State : uint8_t {
        ST_TEXT = 0,
        ST_TAG,
        ST_COMMENT,
        ST_SKIP_RAW,
        ST_STYLE,
        ST_TITLE
    };

    State        state = ST_TEXT;
    String       baseUrl;
    String       textBuf;
    String       tagBuf;
    String       titleBuf;
    char         skipTagName[16] = {0};
    ElementFrame stack[24];
    int          stackDepth = 0;
    String       activeHref;
    int          listDepth  = 0;
    bool         pendingBreak = true;

    void init(const String &url) {
        state        = ST_TEXT;
        baseUrl      = url;
        textBuf      = "";
        tagBuf       = "";
        titleBuf     = "";
        stackDepth   = 0;
        activeHref   = "";
        listDepth    = 0;
        pendingBreak = true;
        textBuf.reserve(512);
        tagBuf.reserve(256);
    }

    bool isCurrentlyHidden() const {
        for (int i = 0; i < stackDepth; i++) {
            if (stack[i].isHidden) return true;
        }
        return false;
    }

    bool isInPre() const {
        for (int i = 0; i < stackDepth; i++) {
            if (stack[i].isPre) return true;
        }
        return false;
    }

    bool isInCode() const {
        for (int i = 0; i < stackDepth; i++) {
            if (stack[i].isCode) return true;
        }
        return false;
    }

    uint8_t currentHeadingLevel() const {
        for (int i = stackDepth - 1; i >= 0; i--) {
            if (stack[i].headingLevel > 0) return stack[i].headingLevel;
        }
        return 0;
    }

    TinyStyle computeInheritedStyle() const {
        TinyStyle st = makeDefaultStyle();
        for (int i = 0; i < stackDepth; i++) {
            mergeStyle(st, stack[i].style);
        }
        return st;
    }

    void flushText() {
        if (textBuf.length() == 0) return;
        if (isCurrentlyHidden()) {
            textBuf = "";
            return;
        }

        bool pre = isInPre();
        String clean = decodeEntitiesAndClean(textBuf, pre);
        textBuf = "";
        if (clean.length() == 0) return;

        TinyStyle st = computeInheritedStyle();
        uint8_t hLvl = currentHeadingLevel();

        BrowserNodeType nType = NODE_TEXT;
        const char *hrefPtr = nullptr;

        if (activeHref.length() > 0) {
            nType = NODE_LINK;
            hrefPtr = activeHref.c_str();
            if (!(st.flags & STYLE_HAS_COLOR)) {
                st.textColor = wbPageHasCustomBg && colorLuminance(wbPageBgColor) > 140
                               ? rgb565(0, 75, 200)
                               : rgb565(75, 195, 255);
                st.flags |= STYLE_HAS_COLOR;
            }
            st.flags |= STYLE_UNDERLINE;
        } else if (hLvl > 0) {
            nType = NODE_HEADING;
            st.flags |= STYLE_BOLD;
            if (hLvl <= 2) st.flags |= STYLE_LARGE;
        } else if (pre || isInCode()) {
            nType = NODE_CODE;
            if (!(st.flags & STYLE_HAS_BG)) {
                st.bgColor = rgb565(18, 26, 38);
                st.flags |= STYLE_HAS_BG;
            }
            if (!(st.flags & STYLE_HAS_BORDER)) {
                st.borderColor = rgb565(45, 75, 110);
                st.flags |= STYLE_HAS_BORDER;
            }
            if (!(st.flags & STYLE_HAS_COLOR)) {
                st.textColor = rgb565(130, 235, 165);
                st.flags |= STYLE_HAS_COLOR;
            }
            if (st.padding == 0) st.padding = 4;
        } else if (st.flags & (STYLE_HAS_BG | STYLE_HAS_BORDER | STYLE_QUOTE_BAR)) {
            nType = NODE_BOX;
            if (st.padding == 0) st.padding = 4;
        }

        // Check if inside <li>
        if (nType == NODE_TEXT && stackDepth > 0 && strcmp(stack[stackDepth - 1].tag, "li") == 0 && pendingBreak) {
            nType = NODE_LIST_ITEM;
        }

        // Chunk very long text blocks into <= 420-char nodes so PSRAM lines stay balanced
        size_t pos = 0;
        while (pos < clean.length() && wbNodeCount < WB_MAX_NODES) {
            size_t take = min((size_t)420, clean.length() - pos);
            if (pos + take < clean.length()) {
                int sp = clean.lastIndexOf(' ', pos + take);
                if (sp > (int)pos + 120) take = (size_t)(sp - pos);
            }
            String part = clean.substring(pos, pos + take);
            if (!pre) part.trim();
            if (part.length() > 0) {
                addRenderNode(nType, part.c_str(), hrefPtr, st,
                              hLvl > 0 ? hLvl : (uint8_t)min(listDepth, 4),
                              pendingBreak);
                pendingBreak = (nType == NODE_HEADING || nType == NODE_CODE || nType == NODE_BOX || nType == NODE_LIST_ITEM);
            }
            pos += take;
            while (pos < clean.length() && clean[pos] == ' ') pos++;
        }
    }

    static String extractAttr(const String &attrs, const char *attrName) {
        String lowAttrs = attrs;
        lowAttrs.toLowerCase();
        String key = String(attrName) + "=";
        int idx = 0;
        while (idx < (int)lowAttrs.length()) {
            int pos = lowAttrs.indexOf(key, idx);
            if (pos == -1) return "";
            if (pos > 0 && isalnum((unsigned char)lowAttrs[pos - 1])) {
                idx = pos + 1;
                continue;
            }
            int vStart = pos + key.length();
            while (vStart < (int)attrs.length() && isspace((unsigned char)attrs[vStart])) vStart++;
            if (vStart >= (int)attrs.length()) return "";
            char q = attrs[vStart];
            if (q == '"' || q == '\'') {
                int vEnd = attrs.indexOf(q, vStart + 1);
                if (vEnd == -1) vEnd = attrs.length();
                return attrs.substring(vStart + 1, vEnd);
            } else {
                int vEnd = vStart;
                while (vEnd < (int)attrs.length() && !isspace((unsigned char)attrs[vEnd]) && attrs[vEnd] != '>') vEnd++;
                return attrs.substring(vStart, vEnd);
            }
        }
        return "";
    }

    static bool isBlockTag(const char *t) {
        return strcmp(t, "p") == 0 || strcmp(t, "div") == 0 || strcmp(t, "br") == 0 ||
               strcmp(t, "h1") == 0 || strcmp(t, "h2") == 0 || strcmp(t, "h3") == 0 ||
               strcmp(t, "h4") == 0 || strcmp(t, "h5") == 0 || strcmp(t, "h6") == 0 ||
               strcmp(t, "li") == 0 || strcmp(t, "ul") == 0 || strcmp(t, "ol") == 0 ||
               strcmp(t, "tr") == 0 || strcmp(t, "section") == 0 || strcmp(t, "article") == 0 ||
               strcmp(t, "header") == 0 || strcmp(t, "footer") == 0 || strcmp(t, "nav") == 0 ||
               strcmp(t, "main") == 0 || strcmp(t, "blockquote") == 0 || strcmp(t, "pre") == 0 ||
               strcmp(t, "hr") == 0 || strcmp(t, "table") == 0 || strcmp(t, "form") == 0 ||
               strcmp(t, "dt") == 0 || strcmp(t, "dd") == 0;
    }

    static bool isVoidTag(const char *t) {
        return strcmp(t, "br") == 0 || strcmp(t, "hr") == 0 || strcmp(t, "img") == 0 ||
               strcmp(t, "meta") == 0 || strcmp(t, "link") == 0 || strcmp(t, "input") == 0 ||
               strcmp(t, "area") == 0 || strcmp(t, "base") == 0 || strcmp(t, "col") == 0 ||
               strcmp(t, "embed") == 0 || strcmp(t, "source") == 0 || strcmp(t, "wbr") == 0;
    }

    void processTag(const String &rawTag) {
        String t = rawTag;
        t.trim();
        if (t.length() == 0 || t[0] == '!' || t[0] == '?') return;

        bool isClose = (t[0] == '/');
        if (isClose) t = t.substring(1);
        t.trim();
        bool selfClosing = (!isClose && t.endsWith("/"));
        if (selfClosing) { t = t.substring(0, t.length() - 1); t.trim(); }

        int sp = -1;
        for (int i = 0; i < (int)t.length(); i++) {
            if (isspace((unsigned char)t[i])) { sp = i; break; }
        }
        String name = (sp == -1) ? t : t.substring(0, sp);
        name.toLowerCase();
        String attrs = (sp == -1) ? "" : t.substring(sp + 1);
        const char *tag = name.c_str();

        if (isClose) {
            flushText();
            if (isBlockTag(tag)) pendingBreak = true;
            if (strcmp(tag, "a") == 0) activeHref = "";
            if ((strcmp(tag, "ul") == 0 || strcmp(tag, "ol") == 0) && listDepth > 0) listDepth--;

            for (int i = stackDepth - 1; i >= 0; i--) {
                if (strcmp(stack[i].tag, tag) == 0) {
                    stackDepth = i;
                    break;
                }
            }
            return;
        }

        // Opening tag
        if (isBlockTag(tag) || strcmp(tag, "a") == 0 || strcmp(tag, "img") == 0) {
            flushText();
        }
        if (isBlockTag(tag)) pendingBreak = true;

        // Raw-skip tags
        if (strcmp(tag, "script") == 0 || strcmp(tag, "noscript") == 0 ||
            strcmp(tag, "svg") == 0 || strcmp(tag, "iframe") == 0 || strcmp(tag, "template") == 0) {
            if (!selfClosing) {
                strncpy(skipTagName, tag, sizeof(skipTagName) - 1);
                skipTagName[sizeof(skipTagName) - 1] = '\0';
                state = ST_SKIP_RAW;
            }
            return;
        }
        if (strcmp(tag, "style") == 0) {
            if (!selfClosing) {
                wbCssUsed = 0;
                state = ST_STYLE;
            }
            return;
        }
        if (strcmp(tag, "title") == 0) {
            if (!selfClosing) {
                titleBuf = "";
                state = ST_TITLE;
            }
            return;
        }
        if (strcmp(tag, "hr") == 0) {
            TinyStyle st = computeInheritedStyle();
            addRenderNode(NODE_HR, "", nullptr, st, 0, true);
            pendingBreak = true;
            return;
        }
        if (strcmp(tag, "br") == 0) {
            pendingBreak = true;
            return;
        }
        if (strcmp(tag, "img") == 0) {
            if (!isCurrentlyHidden()) {
                String alt = decodeEntitiesAndClean(extractAttr(attrs, "alt"));
                if (alt.length() > 0) {
                    String pill = "[IMG: " + alt.substring(0, 40) + "]";
                    TinyStyle st = makeDefaultStyle();
                    st.textColor = rgb565(170, 200, 235);
                    st.bgColor   = rgb565(22, 34, 52);
                    st.borderColor = rgb565(55, 95, 140);
                    st.padding   = 2;
                    st.flags     = STYLE_HAS_COLOR | STYLE_HAS_BG | STYLE_HAS_BORDER;
                    addRenderNode(NODE_IMAGE_ALT, pill.c_str(), nullptr, st, 0, pendingBreak);
                    pendingBreak = false;
                }
            }
            return;
        }

        // Compute TinyStyle from TinyCSS rules + inline style + HTML attributes
        TinyStyle st = makeDefaultStyle();
        String classAttr = extractAttr(attrs, "class");
        String idAttr    = extractAttr(attrs, "id");
        applyMatchingRules(tag, classAttr, idAttr, st);

        // Legacy HTML bgcolor/color attributes
        String bgAttr = extractAttr(attrs, "bgcolor");
        if (bgAttr.length() > 0) {
            uint16_t c;
            if (parseCssColor(bgAttr, c)) { st.bgColor = c; st.flags |= STYLE_HAS_BG; }
        }
        String colorAttr = extractAttr(attrs, "color");
        if (colorAttr.length() > 0) {
            uint16_t c;
            if (parseCssColor(colorAttr, c)) { st.textColor = c; st.flags |= STYLE_HAS_COLOR; }
        }

        String inlineStyle = extractAttr(attrs, "style");
        if (inlineStyle.length() > 0) {
            parseCssDeclarations(inlineStyle.c_str(), inlineStyle.length(), st);
        }

        // Apply <body> inline styles directly to page canvas
        if (strcmp(tag, "body") == 0) {
            if (st.flags & STYLE_HAS_BG) { wbPageBgColor = st.bgColor; wbPageHasCustomBg = true; }
            if (st.flags & STYLE_HAS_COLOR) { wbPageTextColor = st.textColor; }
            st.flags &= ~(STYLE_HAS_BG | STYLE_HAS_BORDER);
        }

        // Semantic defaults
        uint8_t hLvl = 0;
        if (name.length() == 2 && name[0] == 'h' && name[1] >= '1' && name[1] <= '4') {
            hLvl = (uint8_t)(name[1] - '0');
            st.flags |= STYLE_BOLD;
            if (hLvl <= 2) st.flags |= STYLE_LARGE;
            st.marginTop = max<uint8_t>(st.marginTop, (hLvl == 1) ? 6 : 4);
            st.marginBottom = max<uint8_t>(st.marginBottom, 3);
        } else if (strcmp(tag, "b") == 0 || strcmp(tag, "strong") == 0) {
            st.flags |= STYLE_BOLD;
        } else if (strcmp(tag, "u") == 0) {
            st.flags |= STYLE_UNDERLINE;
        } else if (strcmp(tag, "blockquote") == 0) {
            st.flags |= STYLE_QUOTE_BAR;
            if (!(st.flags & STYLE_HAS_BG)) { st.bgColor = rgb565(18, 28, 42); st.flags |= STYLE_HAS_BG; }
            if (!(st.flags & STYLE_HAS_BORDER)) { st.borderColor = rgb565(0, 180, 230); st.flags |= STYLE_HAS_BORDER; }
            st.padding = max<uint8_t>(st.padding, 5);
        } else if (strcmp(tag, "button") == 0) {
            if (!(st.flags & STYLE_HAS_BG)) { st.bgColor = rgb565(25, 65, 110); st.flags |= STYLE_HAS_BG; }
            if (!(st.flags & STYLE_HAS_BORDER)) { st.borderColor = rgb565(70, 160, 230); st.flags |= STYLE_HAS_BORDER; }
            st.padding = max<uint8_t>(st.padding, 3);
        }

        if (strcmp(tag, "ul") == 0 || strcmp(tag, "ol") == 0) {
            listDepth++;
        }

        if (strcmp(tag, "a") == 0) {
            String href = extractAttr(attrs, "href");
            if (href.length() > 0) {
                activeHref = resolveUrl(baseUrl, decodeEntitiesAndClean(href));
            }
        }

        if (!selfClosing && !isVoidTag(tag) && stackDepth < 24) {
            ElementFrame &f = stack[stackDepth++];
            memset(&f, 0, sizeof(f));
            strncpy(f.tag, tag, sizeof(f.tag) - 1);
            f.style        = st;
            f.isHidden     = (st.flags & STYLE_HIDDEN) != 0;
            f.isLink       = (strcmp(tag, "a") == 0);
            f.isCode       = (strcmp(tag, "code") == 0 || strcmp(tag, "kbd") == 0 || strcmp(tag, "samp") == 0);
            f.isPre        = (strcmp(tag, "pre") == 0);
            f.isBox        = (st.flags & (STYLE_HAS_BG | STYLE_HAS_BORDER | STYLE_QUOTE_BAR)) != 0;
            f.headingLevel = hLvl;
        }
    }

    void feed(const uint8_t *data, size_t len) {
        for (size_t i = 0; i < len; i++) {
            char c = (char)data[i];
            switch (state) {
                case ST_TEXT:
                    if (c == '<') {
                        tagBuf = "";
                        state = ST_TAG;
                    } else {
                        if (textBuf.length() < 1024) textBuf += c;
                        else { flushText(); textBuf += c; }
                    }
                    break;

                case ST_TAG:
                    if (c == '>') {
                        processTag(tagBuf);
                        tagBuf = "";
                        if (state == ST_TAG) state = ST_TEXT;
                    } else {
                        if (tagBuf.length() < 512) tagBuf += c;
                        if (tagBuf == "!--") {
                            tagBuf = "";
                            state = ST_COMMENT;
                        }
                    }
                    break;

                case ST_COMMENT:
                    tagBuf += c;
                    if (tagBuf.length() > 3) tagBuf.remove(0, tagBuf.length() - 3);
                    if (tagBuf == "-->") {
                        tagBuf = "";
                        state = ST_TEXT;
                    }
                    break;

                case ST_SKIP_RAW:
                    if (c == '<') {
                        tagBuf = "<";
                    } else if (tagBuf.length() > 0) {
                        tagBuf += c;
                        if (c == '>') {
                            String low = tagBuf; low.toLowerCase();
                            String endTok = String("</") + skipTagName;
                            if (low.startsWith(endTok)) {
                                state = ST_TEXT;
                            }
                            tagBuf = "";
                        } else if (tagBuf.length() > 32) {
                            tagBuf = "";
                        }
                    }
                    break;

                case ST_STYLE:
                    if (c == '<') {
                        tagBuf = "<";
                    } else if (tagBuf.length() > 0) {
                        tagBuf += c;
                        if (c == '>') {
                            String low = tagBuf; low.toLowerCase();
                            if (low.startsWith("</style")) {
                                if (wbCssArena && wbCssUsed > 0) {
                                    wbCssArena[wbCssUsed] = '\0';
                                    parseTinyCssBlock(wbCssArena, wbCssUsed);
                                }
                                wbCssUsed = 0;
                                state = ST_TEXT;
                            } else if (wbCssArena && wbCssUsed + tagBuf.length() < WB_CSS_ARENA_SIZE - 1) {
                                memcpy(wbCssArena + wbCssUsed, tagBuf.c_str(), tagBuf.length());
                                wbCssUsed += tagBuf.length();
                            }
                            tagBuf = "";
                        } else if (tagBuf.length() > 16) {
                            if (wbCssArena && wbCssUsed + tagBuf.length() < WB_CSS_ARENA_SIZE - 1) {
                                memcpy(wbCssArena + wbCssUsed, tagBuf.c_str(), tagBuf.length());
                                wbCssUsed += tagBuf.length();
                            }
                            tagBuf = "";
                        }
                    } else {
                        if (wbCssArena && wbCssUsed < WB_CSS_ARENA_SIZE - 1) {
                            wbCssArena[wbCssUsed++] = c;
                        }
                    }
                    break;

                case ST_TITLE:
                    if (c == '<') {
                        tagBuf = "<";
                    } else if (tagBuf.length() > 0) {
                        tagBuf += c;
                        if (c == '>') {
                            String low = tagBuf; low.toLowerCase();
                            if (low.startsWith("</title")) {
                                String cleanTitle = decodeEntitiesAndClean(titleBuf);
                                if (cleanTitle.length() > 0) {
                                    strncpy(wbPageTitle, cleanTitle.c_str(), sizeof(wbPageTitle) - 1);
                                    wbPageTitle[sizeof(wbPageTitle) - 1] = '\0';
                                }
                                state = ST_TEXT;
                            }
                            tagBuf = "";
                        } else if (tagBuf.length() > 16) {
                            tagBuf = "";
                        }
                    } else {
                        if (titleBuf.length() < 96) titleBuf += c;
                    }
                    break;
            }
        }
    }

    void finish() {
        flushText();
    }
};

// ============================================================
// === STREAMING JSON PRETTY-PRINTER -> PSRAM NODES ===
// ============================================================
struct JsonStreamParser {
    int    depth     = 0;
    bool   inStr     = false;
    bool   escaped   = false;
    bool   inKey     = false;
    bool   inVal     = false;
    bool   colonSeen = false;
    bool   inBareVal = false;
    String key;
    String val;

    void init() {
        depth = 0; inStr = false; escaped = false;
        inKey = false; inVal = false; colonSeen = false; inBareVal = false;
        key = ""; val = "";
        TinyStyle hdr = makeDefaultStyle();
        hdr.textColor   = rgb565(0, 240, 160);
        hdr.bgColor     = rgb565(12, 32, 28);
        hdr.borderColor = rgb565(0, 150, 110);
        hdr.padding     = 4;
        hdr.flags       = STYLE_BOLD | STYLE_HAS_COLOR | STYLE_HAS_BG | STYLE_HAS_BORDER;
        addRenderNode(NODE_BANNER, "[JSON] Yapilandirilmis Veri Yaniti", nullptr, hdr, 0, true);
    }

    void emitPair() {
        if (wbNodeCount >= WB_MAX_NODES) return;
        String line;
        int ind = min(depth, 5);
        for (int d = 0; d < ind; d++) line += "  ";
        if (key.length() > 0) line += key + ": " + val;
        else line += val;

        TinyStyle st = makeDefaultStyle();
        st.textColor = (key.length() > 0) ? rgb565(180, 225, 255) : rgb565(150, 240, 180);
        st.flags     = STYLE_HAS_COLOR;
        addRenderNode(NODE_JSON_ROW, line.c_str(), nullptr, st, (uint8_t)ind, true);
        key = ""; val = "";
    }

    void feed(const uint8_t *data, size_t len) {
        for (size_t i = 0; i < len && wbNodeCount < WB_MAX_NODES; i++) {
            char c = (char)data[i];
            if (inBareVal) {
                if (c == ',' || c == '}' || c == ']' || c == '\n' || c == '\r') {
                    val.trim();
                    emitPair();
                    inBareVal = false;
                    colonSeen = false;
                } else {
                    if (val.length() < 160) val += c;
                    continue;
                }
            }
            if (escaped) {
                escaped = false;
                if (inStr) {
                    if (inKey && key.length() < 64) key += c;
                    else if (inVal && val.length() < 240) val += c;
                }
                continue;
            }
            if (c == '\\' && inStr) { escaped = true; continue; }
            if (c == '"') {
                if (!inStr) {
                    inStr = true;
                    if (!colonSeen) { inKey = true; inVal = false; key = ""; }
                    else            { inVal = true; inKey = false; val = ""; }
                } else {
                    inStr = false;
                    if (inKey) { inKey = false; }
                    else if (inVal) {
                        inVal = false; colonSeen = false;
                        emitPair();
                    }
                }
                continue;
            }
            if (inStr) {
                if (inKey && key.length() < 64) key += c;
                else if (inVal && val.length() < 240) val += c;
                continue;
            }
            if (c == ':') { colonSeen = true; continue; }
            if (c == '{' || c == '[') {
                if (key.length() > 0) {
                    val = (c == '{') ? "{" : "[";
                    emitPair();
                }
                depth++; colonSeen = false; key = ""; val = "";
                continue;
            }
            if (c == '}' || c == ']') { if (depth > 0) depth--; colonSeen = false; key = ""; continue; }
            if (c == ',') { colonSeen = false; continue; }
            if (colonSeen && !isspace((unsigned char)c)) {
                inBareVal = true;
                val = "";
                val += c;
            }
        }
    }
};

// ============================================================
// === BUILT-IN START / HELP PAGES (eyudio://home, eyudio://help)
// ============================================================
static void loadBuiltinPageUnlocked(const String &url) {
    resetDocumentUnlocked();
    wbLastHttpCode  = 200;
    wbLastBytesRead = 0;

    if (url == "eyudio://help") {
        strcpy(wbPageTitle, "EyudiOS Browser Yardim");
        TinyStyle titleSt = makeDefaultStyle();
        titleSt.textColor = rgb565(0, 230, 255);
        titleSt.bgColor = rgb565(12, 30, 48);
        titleSt.borderColor = rgb565(0, 150, 220);
        titleSt.padding = 5;
        titleSt.flags = STYLE_BOLD | STYLE_LARGE | STYLE_HAS_COLOR | STYLE_HAS_BG | STYLE_HAS_BORDER;
        addRenderNode(NODE_BANNER, WEBBROWSER_FULL_NAME " - Kullanim Kilavuzu", nullptr, titleSt, 1, true);

        TinyStyle h2 = makeDefaultStyle();
        h2.textColor = rgb565(255, 200, 70); h2.flags = STYLE_BOLD | STYLE_HAS_COLOR; h2.marginTop = 6;
        addRenderNode(NODE_HEADING, "Klavye Kisayollari (Faresiz Tam Kontrol)", nullptr, h2, 2, true);

        TinyStyle row = makeDefaultStyle();
        addRenderNode(NODE_LIST_ITEM, "L veya Ctrl+L : Adres cubuguna odaklan ve URL yaz", nullptr, row, 1, true);
        addRenderNode(NODE_LIST_ITEM, "Enter         : URL'ye git veya secili linki ac", nullptr, row, 1, true);
        addRenderNode(NODE_LIST_ITEM, "Tab           : Sayfadaki linkler arasinda gezin", nullptr, row, 1, true);
        addRenderNode(NODE_LIST_ITEM, "Yukari/Asagi  : Yumusak kaydirma (PgUp/PgDn hizli)", nullptr, row, 1, true);
        addRenderNode(NODE_LIST_ITEM, "B / Backspace : Onceki sayfaya don (Geri)", nullptr, row, 1, true);
        addRenderNode(NODE_LIST_ITEM, "F             : Sonraki sayfaya git (Ileri)", nullptr, row, 1, true);
        addRenderNode(NODE_LIST_ITEM, "R / F5        : Sayfayi yenile / Yuklemeyi durdur", nullptr, row, 1, true);
        addRenderNode(NODE_LIST_ITEM, "H             : Baslangic sayfasina don", nullptr, row, 1, true);
        addRenderNode(NODE_LIST_ITEM, "Esc           : URL girisini iptal et veya kapat", nullptr, row, 1, true);

        TinyStyle linkSt = makeDefaultStyle();
        linkSt.textColor = rgb565(75, 220, 255);
        linkSt.flags = STYLE_HAS_COLOR | STYLE_UNDERLINE;
        linkSt.marginTop = 8;
        addRenderNode(NODE_LINK, "<- Baslangic Sayfasina Don (eyudio://home)", "eyudio://home", linkSt, 0, true);
        return;
    }

    // Default: eyudio://home
    strcpy(wbPageTitle, "EyudiOS Browser");
    TinyStyle hero = makeDefaultStyle();
    hero.textColor   = rgb565(0, 240, 200);
    hero.bgColor     = rgb565(12, 32, 46);
    hero.borderColor = rgb565(0, 175, 190);
    hero.padding     = 6;
    hero.marginBottom = 4;
    hero.flags       = STYLE_BOLD | STYLE_LARGE | STYLE_HAS_COLOR | STYLE_HAS_BG | STYLE_HAS_BORDER;
    addRenderNode(NODE_BANNER, WEBBROWSER_FULL_NAME "  [PSRAM + TinyCSS]", nullptr, hero, 1, true);

    TinyStyle sub = makeDefaultStyle();
    sub.textColor = rgb565(165, 195, 220); sub.flags = STYLE_HAS_COLOR; sub.marginBottom = 4;
    addRenderNode(NODE_TEXT, "512B akis motoru, TinyCSS kutu/renk destegi, tiklanabilir linkler ve klavye navigasyonu hazir.", nullptr, sub, 0, true);

    TinyStyle h2 = makeDefaultStyle();
    h2.textColor = rgb565(255, 205, 70); h2.flags = STYLE_BOLD | STYLE_HAS_COLOR; h2.marginTop = 4;
    addRenderNode(NODE_HEADING, "Hizli Yer Imleri (Tiklayin veya Tab + Enter)", nullptr, h2, 2, true);

    TinyStyle card = makeDefaultStyle();
    card.textColor   = rgb565(85, 210, 255);
    card.bgColor     = rgb565(15, 26, 40);
    card.borderColor = rgb565(40, 85, 130);
    card.padding     = 4;
    card.marginTop   = 3;
    card.flags       = STYLE_HAS_COLOR | STYLE_HAS_BG | STYLE_HAS_BORDER | STYLE_UNDERLINE;

    addRenderNode(NODE_LINK, "Example.com        (Klasik CSS + HTML Testi)",        "http://example.com",                             card, 0, true);
    addRenderNode(NODE_LINK, "CERN First Website (Tarihi Ilk Web Sayfasi)",        "http://info.cern.ch",                            card, 0, true);
    addRenderNode(NODE_LINK, "HTTPBin JSON       (JSON Renkli Goruntuleyici)",     "https://httpbin.org/json",                       card, 0, true);
    addRenderNode(NODE_LINK, "JSONPlaceholder    (Hafif REST API Testi)",          "https://jsonplaceholder.typicode.com/todos/1",   card, 0, true);
    addRenderNode(NODE_LINK, "Wttr.in Hava       (Anlik Hava Durumu)",             "https://wttr.in/?format=3",                      card, 0, true);
    addRenderNode(NODE_LINK, "DuckDuckGo Lite    (Hafif Arama Motoru)",            "https://lite.duckduckgo.com/lite/",              card, 0, true);
    addRenderNode(NODE_LINK, "Yardim & Kisayollar (eyudio://help)",                "eyudio://help",                                  card, 0, true);

    TinyStyle tip = makeDefaultStyle();
    tip.textColor   = rgb565(130, 225, 155);
    tip.bgColor     = rgb565(12, 34, 22);
    tip.borderColor = rgb565(35, 135, 75);
    tip.padding     = 4;
    tip.marginTop   = 6;
    tip.flags       = STYLE_HAS_COLOR | STYLE_HAS_BG | STYLE_HAS_BORDER;
    addRenderNode(NODE_BOX, "Ipucu: Adres yazmak icin ustteki URL cubuguna tiklayin veya 'L' tusuna basin.", nullptr, tip, 0, true);
}

// ============================================================
// === HTTP ERROR TEXT ===
// ============================================================
static String wbHttpErrorDesc(int code) {
    switch (code) {
        case 400: return "Gecersiz Istek (400)";
        case 401: return "Yetkisiz - Giris Gerekiyor (401)";
        case 403: return "Erisim Engellendi (403)";
        case 404: return "Sayfa Bulunamadi (404)";
        case 408: return "Istek Zaman Asimi (408)";
        case 429: return "Cok Fazla Istek (429)";
        case 500: return "Sunucu Ic Hatasi (500)";
        case 502: return "Kotu Ag Gecidi (502)";
        case 503: return "Servis Kullanilamiyor (503)";
        case 504: return "Ag Gecidi Zaman Asimi (504)";
        case -1:  return "Baglanti Kurulamadi (-1)";
        case -4:  return "DNS Cozumlenemedi (-4)";
        case -11: return "Baglanti Zaman Asimi (-11)";
        default:  return code > 0 ? ("HTTP Hatasi " + String(code)) : ("Ag Hatasi " + String(code));
    }
}

static void showErrorBannerUnlocked(const String &title, const String &detail, const String &url) {
    resetDocumentUnlocked();
    strcpy(wbPageTitle, "Baglanti Hatasi");

    TinyStyle err = makeDefaultStyle();
    err.textColor   = rgb565(255, 110, 110);
    err.bgColor     = rgb565(45, 14, 18);
    err.borderColor = rgb565(220, 60, 60);
    err.padding     = 6;
    err.flags       = STYLE_BOLD | STYLE_HAS_COLOR | STYLE_HAS_BG | STYLE_HAS_BORDER;
    addRenderNode(NODE_BANNER, title.c_str(), nullptr, err, 1, true);

    TinyStyle body = makeDefaultStyle();
    body.textColor = rgb565(220, 220, 230); body.flags = STYLE_HAS_COLOR; body.marginTop = 5;
    addRenderNode(NODE_TEXT, detail.c_str(), nullptr, body, 0, true);
    if (url.length() > 0) {
        String u = "URL: " + url;
        addRenderNode(NODE_CODE, u.c_str(), nullptr, body, 0, true);
    }

    TinyStyle lk = makeDefaultStyle();
    lk.textColor = rgb565(80, 210, 255); lk.flags = STYLE_HAS_COLOR | STYLE_UNDERLINE; lk.marginTop = 8;
    addRenderNode(NODE_LINK, "<- Baslangic Sayfasina Don", "eyudio://home", lk, 0, true);
}

// ============================================================
// === SINGLE PERSISTENT NETWORK WORKER TASK (wb_net_task) ===
// ============================================================
static void executeBrowserFetch(const String &targetUrl, uint32_t mySeq) {
    String currentUrl = normalizeInputUrl(targetUrl);

    if (xSemaphoreTakeRecursive(wbMutex, pdMS_TO_TICKS(200)) == pdTRUE) {
        webBrowserURL     = currentUrl;
        urlInputBuffer    = currentUrl;
        webBrowserLoading = true;
        webBrowserStatus  = "Baglaniliyor...";
        resetDocumentUnlocked();
        xSemaphoreGiveRecursive(wbMutex);
    }
    desktopNeedsRedraw = true;

    // Built-in offline pages
    if (currentUrl.startsWith("eyudio://")) {
        if (xSemaphoreTakeRecursive(wbMutex, pdMS_TO_TICKS(200)) == pdTRUE) {
            loadBuiltinPageUnlocked(currentUrl);
            webBrowserLoading = false;
            webBrowserStatus  = "";
            xSemaphoreGiveRecursive(wbMutex);
        }
        desktopNeedsRedraw = true;
        return;
    }

    if (WiFi.status() != WL_CONNECTED) {
        wifiConnected = false;
        if (xSemaphoreTakeRecursive(wbMutex, pdMS_TO_TICKS(200)) == pdTRUE) {
            showErrorBannerUnlocked("WiFi Baglantisi Yok", "Once WiFi agina baglanin (EsDOS: wifi <ssid> <sifre> veya Ayarlar).", currentUrl);
            webBrowserLoading = false;
            webBrowserStatus  = "";
            xSemaphoreGiveRecursive(wbMutex);
        }
        desktopNeedsRedraw = true;
        return;
    }
    wifiConnected = true;
    ensureMbedtlsUsesPsram();
    esp_wifi_set_ps(WIFI_PS_NONE); // Disable Wi-Fi modem sleep during active TCP/TLS fetch
    setStatusLED(EYU_LED_YELLOW);

    int httpCode = -1;
    String contentType = "";
    size_t totalRead = 0;
    int retriesLeft = 1;

    // Up to 4 redirects (including relative Location headers)
    for (int redirectHop = 0; redirectHop < 4; redirectHop++) {
        if (wbCancelRequest || wbRequestSeq != mySeq) break;

        bool isHttps = currentUrl.startsWith("https://");
        WiFiClient       *plainClient  = isHttps ? nullptr : createPsramPlainClient();
        WiFiClientSecure *secureClient = isHttps ? createPsramSecureClient() : nullptr;

        String redirectLoc = "";
        bool shouldContinueRedirect = false;
        bool shouldBreakLoop        = false;

        // Inner scope guarantees ~HTTPClient() finishes BEFORE client is destroyed!
        {
            HTTPClient http;
            http.setReuse(false);
            http.setConnectTimeout(10000);
            http.setTimeout(10000);
            http.setFollowRedirects(HTTPC_DISABLE_FOLLOW_REDIRECTS);

            bool began = false;
            if (isHttps && secureClient) {
                began = http.begin(*secureClient, currentUrl);
            } else if (!isHttps && plainClient) {
                began = http.begin(*plainClient, currentUrl);
            }

            if (!began) {
                http.end();
                httpCode = -1;
                shouldBreakLoop = true;
            } else {
                const char *hdrKeys[] = {"Location", "Content-Type", "Content-Encoding"};
                http.collectHeaders(hdrKeys, 3);
                http.addHeader("User-Agent", EYUDIOS_BROWSER_UA);
                http.addHeader("Accept", "text/html,application/json,text/plain,*/*");
                http.addHeader("Accept-Encoding", "identity");
                http.addHeader("Connection", "close");

                webBrowserStatus = (redirectHop == 0) ? "Baglaniliyor..." : ("Yonlendiriliyor (" + String(redirectHop) + ")...");
                desktopNeedsRedraw = true;

                httpCode = http.GET();

                if (wbCancelRequest || wbRequestSeq != mySeq) {
                    http.end();
                    shouldBreakLoop = true;
                } else if (httpCode == 301 || httpCode == 302 || httpCode == 303 || httpCode == 307 || httpCode == 308) {
                    redirectLoc = http.header("Location");
                    http.end();
                    if (redirectLoc.length() > 0) {
                        shouldContinueRedirect = true;
                    } else {
                        shouldBreakLoop = true;
                    }
                } else if (httpCode >= 200 && httpCode < 300) {
                    contentType = http.header("Content-Type");
                    contentType.toLowerCase();
                    WiFiClient *stream = http.getStreamPtr();
                    int contentLen = http.getSize(); // -1 for chunked/unknown

                    bool isJson  = (contentType.indexOf("json") != -1);
                    bool isPlain = (contentType.indexOf("text/plain") != -1);
                    bool modeDecided = isJson || isPlain;

                    HtmlStreamParser *htmlParser = new HtmlStreamParser();
                    JsonStreamParser *jsonParser = new JsonStreamParser();
                    htmlParser->init(currentUrl);
                    if (isJson) jsonParser->init();

                    uint32_t lastDataMs = millis();
                    uint32_t lastUiMs   = millis();
                    int remaining = contentLen;
                    String plainLineBuf;

                    while (http.connected() && (remaining > 0 || remaining == -1) && totalRead < WB_MAX_DOWNLOAD_SIZE) {
                        if (wbCancelRequest || wbRequestSeq != mySeq) break;

                        size_t avail = stream->available();
                        if (avail > 0) {
                            size_t toRead = min(avail, WB_STREAM_CHUNK_SIZE);
                            if (remaining > 0 && toRead > (size_t)remaining) toRead = (size_t)remaining;
                            if (totalRead + toRead > WB_MAX_DOWNLOAD_SIZE) toRead = WB_MAX_DOWNLOAD_SIZE - totalRead;

                            int n = stream->readBytes(wbChunkBuf, toRead);
                            if (n > 0) {
                                lastDataMs = millis();
                                totalRead += (size_t)n;
                                if (remaining > 0) remaining -= n;

                                if (!modeDecided) {
                                    modeDecided = true;
                                    int p = 0;
                                    while (p < n && isspace(wbChunkBuf[p])) p++;
                                    if (p < n && (wbChunkBuf[p] == '{' || wbChunkBuf[p] == '[')) {
                                        isJson = true;
                                        jsonParser->init();
                                    } else if (p < n && wbChunkBuf[p] != '<') {
                                        bool hasTag = false;
                                        for (int k = p; k < n; k++) {
                                            if (wbChunkBuf[k] == '<') { hasTag = true; break; }
                                        }
                                        if (!hasTag) isPlain = true;
                                    }
                                }

                                if (isJson) {
                                    jsonParser->feed(wbChunkBuf, (size_t)n);
                                } else if (isPlain) {
                                    for (int k = 0; k < n && wbNodeCount < WB_MAX_NODES; k++) {
                                        char c = (char)wbChunkBuf[k];
                                        if (c == '\n') {
                                            String cl = decodeEntitiesAndClean(plainLineBuf, true);
                                            TinyStyle st = makeDefaultStyle();
                                            addRenderNode(NODE_TEXT, cl.c_str(), nullptr, st, 0, true);
                                            plainLineBuf = "";
                                        } else if (c != '\r' && plainLineBuf.length() < 320) {
                                            plainLineBuf += c;
                                        }
                                    }
                                } else {
                                    htmlParser->feed(wbChunkBuf, (size_t)n);
                                }

                                if (millis() - lastUiMs > 200) {
                                    lastUiMs = millis();
                                    webBrowserStatus = "Akis: " + String((unsigned int)(totalRead / 1024)) + " KB (" + String(wbNodeCount) + " blok)";
                                    desktopNeedsRedraw = true;
                                }
                            }
                        } else {
                            if (millis() - lastDataMs > 4000) break;
                            vTaskDelay(pdMS_TO_TICKS(10));
                        }
                        esp_task_wdt_reset();
                    }

                    if (isPlain && plainLineBuf.length() > 0 && wbNodeCount < WB_MAX_NODES) {
                        String cl = decodeEntitiesAndClean(plainLineBuf, true);
                        TinyStyle st = makeDefaultStyle();
                        addRenderNode(NODE_TEXT, cl.c_str(), nullptr, st, 0, true);
                    } else if (!isJson && !isPlain) {
                        htmlParser->finish();
                    }

                    delete htmlParser;
                    delete jsonParser;
                    http.end();

                    if (wbNodeCount == 0 && !wbCancelRequest) {
                        TinyStyle st = makeDefaultStyle();
                        st.textColor = rgb565(170, 190, 210); st.flags = STYLE_HAS_COLOR;
                        addRenderNode(NODE_TEXT, "(Sayfa icerigi bos veya sadece JavaScript iceriyor.)", nullptr, st, 0, true);
                    }
                    shouldBreakLoop = true;
                } else {
                    http.end();
                }
            }
        } // ~HTTPClient() safely runs here while secureClient/plainClient are still valid!

        destroyPsramSecureClient(secureClient);
        destroyPsramPlainClient(plainClient);

        if (shouldContinueRedirect) {
            currentUrl = resolveUrl(currentUrl, redirectLoc);
            if (xSemaphoreTakeRecursive(wbMutex, pdMS_TO_TICKS(100)) == pdTRUE) {
                webBrowserURL  = currentUrl;
                urlInputBuffer = currentUrl;
                xSemaphoreGiveRecursive(wbMutex);
            }
            continue;
        }
        if (shouldBreakLoop) {
            break;
        }

        // Transient TCP/TLS connect timeout: retry once cleanly after releasing socket
        if (httpCode == -1 && retriesLeft > 0 && !wbCancelRequest && wbRequestSeq == mySeq) {
            retriesLeft--;
            logCatf(LOG_NET, "[BROWSER] Connect timeout (-1), retrying... RSSI=%d DRAM=%u PSRAM=%u",
                    WiFi.RSSI(),
                    (unsigned int)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                    (unsigned int)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
            webBrowserStatus = "Yeniden deneniyor...";
            desktopNeedsRedraw = true;
            vTaskDelay(pdMS_TO_TICKS(300));
            redirectHop--; // retry same hop
            continue;
        }
        break;
    }

    esp_wifi_set_ps(WIFI_PS_MIN_MODEM);
    turnOffStatusLED();

    if (xSemaphoreTakeRecursive(wbMutex, pdMS_TO_TICKS(300)) == pdTRUE) {
        if (wbRequestSeq == mySeq) {
            wbLastHttpCode  = httpCode;
            wbLastBytesRead = (uint32_t)totalRead;

            if (wbCancelRequest) {
                webBrowserStatus = "Durduruldu";
            } else if (httpCode < 200 || httpCode >= 300) {
                showErrorBannerUnlocked(wbHttpErrorDesc(httpCode),
                                        "Sunucuya erisilemedi veya gecersiz yanit alindi. URL'yi ve WiFi baglantisini kontrol edin.",
                                        currentUrl);
                webBrowserStatus = "";
            } else {
                webBrowserStatus = "";
            }

            // Update Browser window title with real HTML <title>
            for (int i = 0; i < windowCount; i++) {
                if (strcmp(windows[i].appName, "Browser") == 0) {
                    strncpy(windows[i].title, wbPageTitle, sizeof(windows[i].title) - 1);
                    windows[i].title[sizeof(windows[i].title) - 1] = '\0';
                    break;
                }
            }

            wbLayoutDirty     = true;
            webBrowserLoading = false;
        }
        xSemaphoreGiveRecursive(wbMutex);
    }
    desktopNeedsRedraw = true;
}

static void wbNetTaskFunc(void *pvParameters) {
    (void)pvParameters;
    for (;;) {
        // Sleep with 0% CPU until webBrowserLoad() wakes us
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);

        String urlToFetch;
        uint32_t seqToFetch = 0;
        if (xSemaphoreTakeRecursive(wbMutex, pdMS_TO_TICKS(200)) == pdTRUE) {
            urlToFetch      = wbPendingUrl;
            seqToFetch      = wbRequestSeq;
            wbCancelRequest = false;
            xSemaphoreGiveRecursive(wbMutex);
        }
        if (urlToFetch.length() > 0) {
            executeBrowserFetch(urlToFetch, seqToFetch);
        }
    }
}

static bool ensureNetTaskRunning() {
    if (wbNetTaskHandle != nullptr) return true;
    if (!ensureBrowserBuffers()) return false;

    const uint32_t stackWords = WB_NET_STACK_BYTES / sizeof(StackType_t);

    // Prefer PSRAM static stack when FreeRTOS port permits external stack memory;
    // safely fall back to internal DRAM static stack on stock Arduino ESP32 SDK.
    if (!wbNetTaskStack) {
        StackType_t *psramCandidate = (StackType_t*)heap_caps_malloc(WB_NET_STACK_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (psramCandidate && xPortcheckValidStackMem(psramCandidate)) {
            wbNetTaskStack = psramCandidate;
            logCat(LOG_NET, "[BROWSER] wb_net_task 12KB static stack allocated in PSRAM.");
        } else {
            if (psramCandidate) heap_caps_free(psramCandidate);
            wbNetTaskStack = (StackType_t*)heap_caps_malloc(WB_NET_STACK_BYTES, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
            logCat(LOG_NET, "[BROWSER] wb_net_task 12KB static stack allocated in Internal DRAM.");
        }
    }

    if (wbNetTaskStack) {
        wbNetTaskHandle = xTaskCreateStaticPinnedToCore(
            wbNetTaskFunc,
            "wb_net_task",
            stackWords,
            nullptr,
            1,
            wbNetTaskStack,
            &wbNetTaskTCB,
            0 // Core 0 (Network core)
        );
    }

    if (!wbNetTaskHandle) {
        xTaskCreatePinnedToCore(wbNetTaskFunc, "wb_net_task", stackWords, nullptr, 1, &wbNetTaskHandle, 0);
    }
    return (wbNetTaskHandle != nullptr);
}

// ============================================================
// === LAYOUT ENGINE (Word-Wrap + CSS Boxes + Link HitBoxes) ===
// ============================================================
static uint16_t ensureReadableTextColor(uint16_t fg, uint16_t bg) {
    int diff = abs((int)colorLuminance(fg) - (int)colorLuminance(bg));
    if (diff < 45) {
        return (colorLuminance(bg) < 128) ? rgb565(225, 235, 248) : rgb565(20, 24, 34);
    }
    return fg;
}

static void rebuildLayoutUnlocked(int viewW) {
    wbLayoutCount  = 0;
    wbLinkBoxCount = 0;
    wbLayoutWidth  = viewW;
    wbTotalDocH    = 0;

    if (!wbNodes || !wbLayoutLines || !wbLinkBoxes || !wbTextArena) return;

    const int padX      = 5;
    const int availW    = max(60, viewW - padX * 2);
    int curY            = 4;

    for (int ni = 0; ni < wbNodeCount && wbLayoutCount < WB_MAX_LAYOUT_LINES; ni++) {
        const RenderNode &node = wbNodes[ni];
        const TinyStyle  &st   = node.style;

        if (st.flags & STYLE_HIDDEN) continue;

        curY += st.marginTop;

        // Horizontal rule
        if (node.type == NODE_HR) {
            LayoutLine &ln = wbLayoutLines[wbLayoutCount++];
            memset(&ln, 0, sizeof(ln));
            ln.x          = padX;
            ln.y          = curY + 3;
            ln.w          = availW;
            ln.h          = 7;
            ln.textColor  = (st.flags & STYLE_HAS_BORDER) ? st.borderColor : rgb565(55, 80, 110);
            ln.isHr       = 1;
            ln.linkIndex  = -1;
            curY += 8 + st.marginBottom;
            continue;
        }

        if (node.textLen == 0) continue;

        const char *txt = wbTextArena + node.textOffset;
        int len = (int)node.textLen;

        bool hasBox = (st.flags & (STYLE_HAS_BG | STYLE_HAS_BORDER | STYLE_QUOTE_BAR)) != 0 ||
                      node.type == NODE_CODE || node.type == NODE_BANNER || node.type == NODE_BOX;
        int boxPad  = hasBox ? max<int>(3, st.padding) : 0;
        int indent  = (node.type == NODE_LIST_ITEM) ? (6 + node.level * 6) : 0;
        if (st.flags & STYLE_QUOTE_BAR) indent += 5;

        int charW   = 6;
        int lineH   = (node.type == NODE_HEADING && node.level == 1) ? 13 : 11;
        int textMaxW = max(30, availW - indent - boxPad * 2);
        int maxCols  = max(8, textMaxW / charW);

        // Determine effective colors with contrast protection
        uint16_t effBg = (st.flags & STYLE_HAS_BG) ? st.bgColor : wbPageBgColor;
        uint16_t effFg = (st.flags & STYLE_HAS_COLOR) ? st.textColor : wbPageTextColor;
        if (node.type == NODE_HEADING && !(st.flags & STYLE_HAS_COLOR)) {
            effFg = (colorLuminance(effBg) < 128)
                    ? ((node.level == 1) ? rgb565(0, 235, 255) : rgb565(255, 210, 85))
                    : rgb565(15, 55, 130);
        }
        effFg = ensureReadableTextColor(effFg, effBg);

        uint16_t effBorder = (st.flags & STYLE_HAS_BORDER) ? st.borderColor : rgb565(55, 90, 130);

        int firstLineIdx = wbLayoutCount;
        int blockStartY  = curY;
        if (hasBox) curY += boxPad;

        // Word-wrap loop over node text (respecting explicit '\n')
        int pos = 0;
        bool isFirstLineOfNode = true;
        while (pos < len && wbLayoutCount < WB_MAX_LAYOUT_LINES) {
            // Find next newline or wrap point
            int lineStart = pos;
            int lineEnd   = pos;
            int lastSpace = -1;
            int colLimit  = maxCols - ((node.type == NODE_LIST_ITEM && isFirstLineOfNode) ? 2 : 0);
            if (colLimit < 6) colLimit = 6;

            int scanned = 0;
            while (lineEnd < len && scanned < colLimit) {
                char c = txt[lineEnd];
                if (c == '\n') break;
                if (c == ' ') lastSpace = lineEnd;
                lineEnd++;
                scanned++;
            }

            int nextPos = lineEnd;
            if (lineEnd < len && txt[lineEnd] == '\n') {
                nextPos = lineEnd + 1;
            } else if (lineEnd < len && txt[lineEnd] != ' ' && lastSpace > lineStart) {
                lineEnd = lastSpace;
                nextPos = lastSpace + 1;
            } else {
                while (nextPos < len && txt[nextPos] == ' ') nextPos++;
            }

            // Trim trailing spaces on wrapped line
            while (lineEnd > lineStart && txt[lineEnd - 1] == ' ') lineEnd--;

            int segLen = lineEnd - lineStart;
            int segW   = segLen * charW;
            int drawX  = padX + indent + boxPad;
            if (st.textAlign == 1) { // center
                drawX = padX + indent + boxPad + max(0, (textMaxW - segW) / 2);
            } else if (st.textAlign == 2) { // right
                drawX = padX + indent + boxPad + max(0, textMaxW - segW);
            }

            int linkIdx = -1;
            if (node.type == NODE_LINK && node.hrefLen > 0 && wbLinkBoxCount < WB_MAX_LINK_BOXES && segLen > 0) {
                linkIdx = wbLinkBoxCount++;
                LinkHitBox &hb = wbLinkBoxes[linkIdx];
                hb.docX       = (int16_t)(hasBox ? (padX + indent) : (drawX - 1));
                hb.docY       = (int16_t)(curY - 1);
                hb.w          = (int16_t)(hasBox ? (availW - indent) : (segW + 2));
                hb.h          = (int16_t)(lineH + 1);
                hb.hrefOffset = node.hrefOffset;
                hb.hrefLen    = node.hrefLen;
                hb.nodeIndex  = (int16_t)ni;
            }

            LayoutLine &ln = wbLayoutLines[wbLayoutCount++];
            memset(&ln, 0, sizeof(ln));
            ln.x           = (int16_t)drawX;
            ln.y           = (int16_t)curY;
            ln.w           = (int16_t)segW;
            ln.h           = (int16_t)lineH;
            ln.textOffset  = node.textOffset + (uint32_t)lineStart;
            ln.textLen     = (uint16_t)segLen;
            ln.textColor   = effFg;
            ln.bgColor     = effBg;
            ln.borderColor = effBorder;
            ln.styleFlags  = st.flags;
            ln.isHr        = (node.type == NODE_LIST_ITEM && isFirstLineOfNode) ? 2 : 0; // 2 = draw bullet
            ln.linkIndex   = (int16_t)linkIdx;

            curY += lineH;
            pos = nextPos;
            isFirstLineOfNode = false;
        }

        if (hasBox && wbLayoutCount > firstLineIdx) {
            curY += boxPad;
            int totalBoxH = curY - blockStartY;
            LayoutLine &firstLn = wbLayoutLines[firstLineIdx];
            firstLn.boxX = (int16_t)(padX + (indent > 5 ? indent - 5 : 0));
            firstLn.boxY = (int16_t)blockStartY;
            firstLn.boxW = (int16_t)(availW - (indent > 5 ? indent - 5 : 0));
            firstLn.boxH = (int16_t)totalBoxH;
            firstLn.styleFlags |= (st.flags & (STYLE_HAS_BG | STYLE_HAS_BORDER | STYLE_QUOTE_BAR));
            if (node.type == NODE_CODE || node.type == NODE_BANNER || node.type == NODE_BOX) {
                firstLn.styleFlags |= STYLE_HAS_BG;
            }
        }

        // Heading underline for H1
        if (node.type == NODE_HEADING && node.level == 1 && wbLayoutCount < WB_MAX_LAYOUT_LINES) {
            LayoutLine &ul = wbLayoutLines[wbLayoutCount++];
            memset(&ul, 0, sizeof(ul));
            ul.x = padX; ul.y = curY; ul.w = availW; ul.h = 3;
            ul.textColor = rgb565(0, 120, 165);
            ul.isHr = 1; ul.linkIndex = -1;
            curY += 4;
        }

        curY += max<int>(2, st.marginBottom);
    }

    wbTotalDocH   = curY + 8;
    wbLayoutDirty = false;
}

// ============================================================
// === GEOMETRY HELPERS (Toolbar, Viewport, Status Bar) ===
// ============================================================
struct BrowserGeom {
    int ox, oy, innerW, innerH;
    int tbY, tbH;
    int btnBackX, btnFwdX, btnRelX, btnHomeX, btnW;
    int urlX, urlW;
    int viewY, viewH, viewW;
    int sbX, sbW;
    int statusY, statusH;
};

static BrowserGeom computeBrowserGeom(const Window &w) {
    BrowserGeom g;
    g.ox       = w.x + 2;
    g.oy       = w.y + 17;
    g.innerW   = w.w - 4;
    g.innerH   = w.h - 19;
    g.tbY      = g.oy;
    g.tbH      = 18;
    g.btnW     = 16;
    g.btnBackX = g.ox + 2;
    g.btnFwdX  = g.btnBackX + g.btnW + 2;
    g.btnRelX  = g.btnFwdX  + g.btnW + 2;
    g.btnHomeX = g.btnRelX  + g.btnW + 2;
    g.urlX     = g.btnHomeX + g.btnW + 3;
    g.urlW     = max(40, (g.ox + g.innerW - 2) - g.urlX);
    g.statusH  = 11;
    g.statusY  = g.oy + g.innerH - g.statusH;
    g.viewY    = g.tbY + g.tbH + 1;
    g.viewH    = max(20, g.statusY - g.viewY);
    g.sbW      = 6;
    g.sbX      = g.ox + g.innerW - g.sbW;
    g.viewW    = max(40, g.innerW - g.sbW);
    return g;
}

static void clampScroll(int viewH) {
    int maxScroll = max(0, wbTotalDocH - viewH);
    if (webBrowserScrollY < 0) webBrowserScrollY = 0;
    if (webBrowserScrollY > maxScroll) webBrowserScrollY = maxScroll;
}

// ============================================================
// === RENDERER ===
// ============================================================
static void drawToolbarButton(int x, int y, int w, int h, const char *label, bool enabled, bool hovered, uint16_t activeColor) {
    uint16_t bg  = hovered && enabled ? rgb565(25, 65, 95) : rgb565(16, 28, 42);
    uint16_t bdr = hovered && enabled ? rgb565(0, 210, 255) : (enabled ? rgb565(45, 75, 105) : rgb565(25, 35, 48));
    uint16_t fg  = enabled ? (hovered ? rgb565(255, 255, 255) : activeColor) : rgb565(70, 82, 95);
    videodisplay.fillRoundRect(x, y, w, h, 3, bg);
    videodisplay.drawRoundRect(x, y, w, h, 3, bdr);
    videodisplay.setTextColor(fg);
    videodisplay.setCursor(x + (w - (int)strlen(label) * 6) / 2, y + (h - 8) / 2);
    videodisplay.print(label);
}

void renderWebBrowser(Window &w) {
    if (!ensureBrowserBuffers()) return;
    if (xSemaphoreTakeRecursive(wbMutex, pdMS_TO_TICKS(25)) != pdTRUE) return;

    BrowserGeom g = computeBrowserGeom(w);
    videodisplay.setFont(NULL);
    videodisplay.setTextSize(1);

    // 1. Top Toolbar Background
    videodisplay.fillRect(g.ox, g.tbY, g.innerW, g.tbH, rgb565(10, 18, 30));
    videodisplay.drawFastHLine(g.ox, g.tbY + g.tbH, g.innerW, rgb565(35, 75, 110));

    bool canBack = (wbHistoryIndex > 0);
    bool canFwd  = (wbHistoryIndex >= 0 && wbHistoryIndex < wbHistoryCount - 1);
    drawToolbarButton(g.btnBackX, g.tbY + 2, g.btnW, g.tbH - 4, "<", canBack, wbHoveredBtn == 0, rgb565(140, 220, 255));
    drawToolbarButton(g.btnFwdX,  g.tbY + 2, g.btnW, g.tbH - 4, ">", canFwd,  wbHoveredBtn == 1, rgb565(140, 220, 255));
    drawToolbarButton(g.btnRelX,  g.tbY + 2, g.btnW, g.tbH - 4,
                      webBrowserLoading ? "X" : "R", true, wbHoveredBtn == 2,
                      webBrowserLoading ? rgb565(255, 100, 100) : rgb565(100, 240, 160));
    drawToolbarButton(g.btnHomeX, g.tbY + 2, g.btnW, g.tbH - 4, "H", true, wbHoveredBtn == 3, rgb565(255, 200, 80));

    // Clickable Address Bar
    uint16_t urlBg  = urlInputActive ? rgb565(8, 22, 38) : rgb565(14, 24, 36);
    uint16_t urlBdr = urlInputActive ? rgb565(0, 230, 255) : (wbHoveredBtn == 4 ? rgb565(65, 145, 200) : rgb565(40, 65, 92));
    videodisplay.fillRoundRect(g.urlX, g.tbY + 2, g.urlW, g.tbH - 4, 3, urlBg);
    videodisplay.drawRoundRect(g.urlX, g.tbY + 2, g.urlW, g.tbH - 4, 3, urlBdr);

    String urlText = urlInputActive ? urlInputBuffer : webBrowserURL;
    int maxUrlChars = max(6, (g.urlW - 10) / 6);
    if (urlInputActive) {
        if ((int)urlText.length() > maxUrlChars - 1) {
            urlText = urlText.substring(urlText.length() - (maxUrlChars - 1));
        }
        if ((millis() / 450) % 2 == 0) urlText += "_";
        videodisplay.setTextColor(rgb565(255, 255, 255));
    } else {
        if ((int)urlText.length() > maxUrlChars) {
            urlText = urlText.substring(0, maxUrlChars - 2) + "..";
        }
        videodisplay.setTextColor(rgb565(180, 220, 245));
    }
    videodisplay.setCursor(g.urlX + 4, g.tbY + 5);
    videodisplay.print(urlText.c_str());

    // 2. Viewport Canvas
    videodisplay.fillRect(g.ox, g.viewY, g.innerW, g.viewH, wbPageBgColor);

    if (webBrowserLoading) {
        static uint8_t spinIdx = 0;
        static uint32_t spinLast = 0;
        if (millis() - spinLast > 160) { spinIdx = (spinIdx + 1) % 4; spinLast = millis(); }
        const char spin[] = {'|', '/', '-', '\\'};

        int cw = min(260, g.viewW - 20);
        int ch = 54;
        int cx = g.ox + (g.viewW - cw) / 2;
        int cy = g.viewY + max(8, (g.viewH - ch) / 2);

        videodisplay.fillRoundRect(cx, cy, cw, ch, 5, rgb565(12, 24, 40));
        videodisplay.drawRoundRect(cx, cy, cw, ch, 5, rgb565(0, 175, 235));
        videodisplay.setTextColor(rgb565(0, 230, 255));
        videodisplay.setCursor(cx + 10, cy + 10);
        videodisplay.print("Yukleniyor ");
        videodisplay.print(spin[spinIdx]);

        videodisplay.setTextColor(rgb565(150, 200, 230));
        videodisplay.setCursor(cx + 10, cy + 24);
        String stText = webBrowserStatus.length() > 0 ? webBrowserStatus : "Baglaniliyor...";
        int maxSt = (cw - 20) / 6;
        if ((int)stText.length() > maxSt) stText = stText.substring(0, maxSt);
        videodisplay.print(stText.c_str());

        // Indeterminate animated progress bar
        int pbW = cw - 20;
        int pbX = cx + 10, pbY = cy + 39;
        videodisplay.fillRect(pbX, pbY, pbW, 6, rgb565(6, 14, 24));
        videodisplay.drawRect(pbX, pbY, pbW, 6, rgb565(35, 85, 130));
        int segW = max(20, pbW / 4);
        int segX = pbX + 1 + ((millis() / 15) % max(1, pbW - segW - 2));
        videodisplay.fillRect(segX, pbY + 1, segW, 4, rgb565(0, 210, 245));
    } else {
        if (wbLayoutDirty || wbLayoutWidth != g.viewW) {
            rebuildLayoutUnlocked(g.viewW);
        }
        clampScroll(g.viewH);

        int viewTop    = webBrowserScrollY;
        int viewBottom = webBrowserScrollY + g.viewH;

        // Pass 1: Draw CSS Boxes (fillRect + drawRect + quote bar)
        for (int i = 0; i < wbLayoutCount; i++) {
            const LayoutLine &ln = wbLayoutLines[i];
            if (ln.boxW <= 0 || ln.boxH <= 0) continue;
            if (ln.boxY + ln.boxH < viewTop || ln.boxY > viewBottom) continue;

            int sy = g.viewY + (ln.boxY - viewTop);
            int bh = ln.boxH;
            // Clip box vertically to viewport
            int clipTop = max(g.viewY, sy);
            int clipBot = min(g.viewY + g.viewH, sy + bh);
            int clipH   = clipBot - clipTop;
            if (clipH <= 0) continue;

            int sx = g.ox + ln.boxX;
            if (ln.styleFlags & STYLE_HAS_BG) {
                videodisplay.fillRect(sx, clipTop, ln.boxW, clipH, ln.bgColor);
            }
            if (ln.styleFlags & STYLE_HAS_BORDER) {
                videodisplay.drawRect(sx, clipTop, ln.boxW, clipH, ln.borderColor);
            }
            if (ln.styleFlags & STYLE_QUOTE_BAR) {
                videodisplay.fillRect(sx, clipTop, 3, clipH, rgb565(0, 195, 240));
            }
        }

        // Pass 2: Draw Lines, HR dividers, Bullets, and Link Highlights
        char lineBuf[128];
        for (int i = 0; i < wbLayoutCount; i++) {
            const LayoutLine &ln = wbLayoutLines[i];
            if (ln.y + ln.h < viewTop || ln.y >= viewBottom) continue;

            int sy = g.viewY + (ln.y - viewTop);
            if (sy < g.viewY || sy + 8 > g.viewY + g.viewH) continue;

            if (ln.isHr == 1) {
                videodisplay.drawFastHLine(g.ox + ln.x, sy + 2, ln.w, ln.textColor);
                continue;
            }

            // Link hover / keyboard focus highlight
            bool isLinkActive = (ln.linkIndex >= 0) &&
                                (ln.linkIndex == wbHoveredLink || ln.linkIndex == wbFocusedLink);
            if (isLinkActive && ln.linkIndex < wbLinkBoxCount) {
                const LinkHitBox &hb = wbLinkBoxes[ln.linkIndex];
                int hx = g.ox + hb.docX;
                int hy = max(g.viewY, g.viewY + (hb.docY - viewTop));
                int hh = min(g.viewY + g.viewH - hy, (int)hb.h);
                if (hh > 2) {
                    uint16_t hlBg  = (ln.linkIndex == wbFocusedLink) ? rgb565(0, 75, 115) : rgb565(18, 52, 82);
                    uint16_t hlBdr = (ln.linkIndex == wbFocusedLink) ? rgb565(0, 245, 255) : rgb565(75, 185, 245);
                    videodisplay.fillRect(hx, hy, hb.w, hh, hlBg);
                    videodisplay.drawRect(hx, hy, hb.w, hh, hlBdr);
                }
            }

            if (ln.isHr == 2) { // List bullet
                videodisplay.setTextColor(rgb565(0, 210, 140));
                videodisplay.setCursor(g.ox + ln.x - 8, sy);
                videodisplay.print("*");
            }

            if (ln.textLen > 0 && wbTextArena) {
                int copyLen = min<int>(ln.textLen, (int)sizeof(lineBuf) - 1);
                int maxFit  = max(1, (g.viewW - ln.x - 2) / 6);
                if (copyLen > maxFit) copyLen = maxFit;
                memcpy(lineBuf, wbTextArena + ln.textOffset, copyLen);
                lineBuf[copyLen] = '\0';

                videodisplay.setTextColor(isLinkActive ? rgb565(255, 255, 255) : ln.textColor);
                videodisplay.setCursor(g.ox + ln.x, sy);
                videodisplay.print(lineBuf);

                // Underline for links / CSS text-decoration: underline
                if ((ln.styleFlags & STYLE_UNDERLINE) && copyLen > 0 && sy + 9 < g.viewY + g.viewH) {
                    videodisplay.drawFastHLine(g.ox + ln.x, sy + 9, copyLen * 6,
                                               isLinkActive ? rgb565(0, 245, 255) : ln.textColor);
                }
            }
        }

        // Right-side Scrollbar
        videodisplay.fillRect(g.sbX, g.viewY, g.sbW, g.viewH, rgb565(12, 20, 30));
        if (wbTotalDocH > g.viewH) {
            int thumbH = max(14, (g.viewH * g.viewH) / wbTotalDocH);
            int maxScr = max(1, wbTotalDocH - g.viewH);
            int thumbY = g.viewY + ((g.viewH - thumbH) * webBrowserScrollY) / maxScr;
            videodisplay.fillRect(g.sbX + 1, thumbY, g.sbW - 2, thumbH, rgb565(0, 165, 215));
        }
    }

    // 3. Bottom Status Bar
    videodisplay.fillRect(g.ox, g.statusY, g.innerW, g.statusH, rgb565(8, 16, 26));
    videodisplay.drawFastHLine(g.ox, g.statusY, g.innerW, rgb565(30, 60, 90));

    String statusStr;
    int previewLink = (wbHoveredLink >= 0) ? wbHoveredLink : wbFocusedLink;
    if (urlInputActive) {
        statusStr = "URL GIRISI: Enter=Git | Esc=Iptal | Backspace=Sil";
        videodisplay.setTextColor(rgb565(0, 235, 255));
    } else if (previewLink >= 0 && previewLink < wbLinkBoxCount && wbTextArena) {
        const LinkHitBox &hb = wbLinkBoxes[previewLink];
        char hrefBuf[96];
        int n = min<int>(hb.hrefLen, (int)sizeof(hrefBuf) - 1);
        memcpy(hrefBuf, wbTextArena + hb.hrefOffset, n);
        hrefBuf[n] = '\0';
        statusStr = String("-> ") + hrefBuf;
        videodisplay.setTextColor(rgb565(90, 225, 255));
    } else {
        char infoBuf[96];
        snprintf(infoBuf, sizeof(infoBuf), "L:URL Tab:Link B:Geri R:Yenile | %dKB %dN %dL",
                 (int)(wbLastBytesRead / 1024), wbNodeCount, wbLinkBoxCount);
        statusStr = String(infoBuf);
        videodisplay.setTextColor(rgb565(100, 145, 175));
    }
    int maxStatChars = max(10, (g.innerW - 6) / 6);
    if ((int)statusStr.length() > maxStatChars) statusStr = statusStr.substring(0, maxStatChars - 2) + "..";
    videodisplay.setCursor(g.ox + 3, g.statusY + 2);
    videodisplay.print(statusStr.c_str());

    xSemaphoreGiveRecursive(wbMutex);
}

// ============================================================
// === NAVIGATION API ===
// ============================================================
void webBrowserLoad(String url, bool pushHistory) {
    if (!ensureBrowserBuffers()) return;
    if (!ensureNetTaskRunning()) return;

    url = normalizeInputUrl(url);
    urlInputActive = false;

    if (xSemaphoreTakeRecursive(wbMutex, pdMS_TO_TICKS(200)) == pdTRUE) {
        if (pushHistory) {
            if (wbHistoryIndex < 0 || wbHistory[wbHistoryIndex] != url) {
                // Drop forward stack if navigating from middle of history
                if (wbHistoryIndex + 1 < wbHistoryCount) {
                    wbHistoryCount = wbHistoryIndex + 1;
                }
                if (wbHistoryCount >= WB_MAX_HISTORY) {
                    for (int i = 1; i < WB_MAX_HISTORY; i++) wbHistory[i - 1] = wbHistory[i];
                    wbHistoryCount = WB_MAX_HISTORY - 1;
                }
                wbHistory[wbHistoryCount] = url;
                wbHistoryIndex = wbHistoryCount;
                wbHistoryCount++;
            }
        }
        wbCancelRequest = true;
        wbRequestSeq++;
        wbPendingUrl    = url;
        wbPendingPush   = pushHistory;
        webBrowserURL   = url;
        urlInputBuffer  = url;
        webBrowserLoading = true;
        webBrowserStatus  = "Baglaniliyor...";
        xSemaphoreGiveRecursive(wbMutex);
    }

    desktopNeedsRedraw = true;
    xTaskNotifyGive(wbNetTaskHandle);
}

void webBrowserLoad(String url) {
    webBrowserLoad(url, true);
}

void webBrowserStop() {
    wbCancelRequest = true;
    desktopNeedsRedraw = true;
}

void webBrowserReload() {
    if (webBrowserLoading) {
        webBrowserStop();
    } else if (webBrowserURL.length() > 0) {
        webBrowserLoad(webBrowserURL, false);
    }
}

void webBrowserBack() {
    if (wbHistoryIndex > 0) {
        wbHistoryIndex--;
        webBrowserLoad(wbHistory[wbHistoryIndex], false);
    }
}

void webBrowserForward() {
    if (wbHistoryIndex >= 0 && wbHistoryIndex < wbHistoryCount - 1) {
        wbHistoryIndex++;
        webBrowserLoad(wbHistory[wbHistoryIndex], false);
    }
}

void webBrowserHome() {
    webBrowserLoad("eyudio://home", true);
}

void openWebBrowser(const String &initialUrl) {
    ensureBrowserBuffers();
    int ww = min(620, SCREEN_WIDTH - 12);
    int wh = min(440, SCREEN_HEIGHT - STATUS_BAR_HEIGHT - 8);
    createWindow("Browser", "Web Browser",
                 (SCREEN_WIDTH - ww) / 2,
                 STATUS_BAR_HEIGHT + max(2, (SCREEN_HEIGHT - STATUS_BAR_HEIGHT - wh) / 2),
                 ww, wh);

    urlInputActive = false;
    if (initialUrl.length() > 0) {
        webBrowserLoad(initialUrl, true);
    } else if (webBrowserURL.length() == 0 || wbNodeCount == 0) {
        webBrowserHome();
    }
    desktopNeedsRedraw = true;
}

void closeWebBrowser() {
    wbCancelRequest = true;
    urlInputActive  = false;
    wbHoveredLink   = -1;
    wbFocusedLink   = -1;
}

// ============================================================
// === MOUSE & KEYBOARD INPUT HANDLERS ===
// ============================================================
static int hitTestLinkUnlocked(const BrowserGeom &g, int mx, int my) {
    if (webBrowserLoading) return -1;
    if (mx < g.ox || mx >= g.ox + g.viewW || my < g.viewY || my >= g.viewY + g.viewH) return -1;

    int docX = mx - g.ox;
    int docY = (my - g.viewY) + webBrowserScrollY;

    for (int i = 0; i < wbLinkBoxCount; i++) {
        const LinkHitBox &hb = wbLinkBoxes[i];
        if (docX >= hb.docX && docX <= hb.docX + hb.w &&
            docY >= hb.docY && docY <= hb.docY + hb.h) {
            return i;
        }
    }
    return -1;
}

static int hitTestToolbar(const BrowserGeom &g, int mx, int my) {
    if (my < g.tbY + 1 || my > g.tbY + g.tbH - 1) return -1;
    if (mx >= g.btnBackX && mx <= g.btnBackX + g.btnW) return 0;
    if (mx >= g.btnFwdX  && mx <= g.btnFwdX  + g.btnW) return 1;
    if (mx >= g.btnRelX  && mx <= g.btnRelX  + g.btnW) return 2;
    if (mx >= g.btnHomeX && mx <= g.btnHomeX + g.btnW) return 3;
    if (mx >= g.urlX     && mx <= g.urlX     + g.urlW) return 4;
    return -1;
}

bool handleWebBrowserMouseMove(Window &w, int mx, int my) {
    if (!wbArenasReady || !wbMutex) return false;
    if (xSemaphoreTakeRecursive(wbMutex, pdMS_TO_TICKS(5)) != pdTRUE) return false;

    BrowserGeom g = computeBrowserGeom(w);
    int newBtn  = hitTestToolbar(g, mx, my);
    int newLink = hitTestLinkUnlocked(g, mx, my);

    bool changed = (newBtn != wbHoveredBtn) || (newLink != wbHoveredLink);
    wbHoveredBtn  = newBtn;
    wbHoveredLink = newLink;
    xSemaphoreGiveRecursive(wbMutex);
    return changed;
}

bool handleWebBrowserClick(Window &w, int mx, int my) {
    if (!ensureBrowserBuffers()) return false;
    if (xSemaphoreTakeRecursive(wbMutex, pdMS_TO_TICKS(50)) != pdTRUE) return false;

    BrowserGeom g = computeBrowserGeom(w);
    int tb = hitTestToolbar(g, mx, my);

    if (tb == 0) { // Back
        urlInputActive = false;
        xSemaphoreGiveRecursive(wbMutex);
        webBrowserBack();
        return true;
    }
    if (tb == 1) { // Forward
        urlInputActive = false;
        xSemaphoreGiveRecursive(wbMutex);
        webBrowserForward();
        return true;
    }
    if (tb == 2) { // Reload / Stop
        urlInputActive = false;
        xSemaphoreGiveRecursive(wbMutex);
        webBrowserReload();
        return true;
    }
    if (tb == 3) { // Home
        urlInputActive = false;
        xSemaphoreGiveRecursive(wbMutex);
        webBrowserHome();
        return true;
    }
    if (tb == 4) { // Address Bar click
        urlInputActive = true;
        urlInputBuffer = webBrowserURL;
        desktopNeedsRedraw = true;
        xSemaphoreGiveRecursive(wbMutex);
        return true;
    }

    // Clicked outside URL bar -> unfocus URL input
    if (urlInputActive) {
        urlInputActive = false;
        desktopNeedsRedraw = true;
    }

    // Scrollbar click-to-jump
    if (mx >= g.sbX && mx <= g.sbX + g.sbW && my >= g.viewY && my <= g.viewY + g.viewH && wbTotalDocH > g.viewH) {
        float ratio = (float)(my - g.viewY) / (float)max(1, g.viewH);
        webBrowserScrollY = (int)(ratio * (wbTotalDocH - g.viewH));
        clampScroll(g.viewH);
        desktopNeedsRedraw = true;
        xSemaphoreGiveRecursive(wbMutex);
        return true;
    }

    // Link click
    int linkIdx = hitTestLinkUnlocked(g, mx, my);
    if (linkIdx >= 0 && linkIdx < wbLinkBoxCount && wbTextArena) {
        const LinkHitBox &hb = wbLinkBoxes[linkIdx];
        String href;
        href.reserve(hb.hrefLen);
        for (uint16_t k = 0; k < hb.hrefLen; k++) href += wbTextArena[hb.hrefOffset + k];
        wbFocusedLink = linkIdx;
        xSemaphoreGiveRecursive(wbMutex);
        if (href.length() > 0) webBrowserLoad(href, true);
        return true;
    }

    xSemaphoreGiveRecursive(wbMutex);
    return true;
}

void handleWebBrowserWheel(int delta) {
    if (!wbArenasReady) return;
    webBrowserScrollY -= delta * 36;
    if (focusedWindowIndex != -1 && strcmp(windows[focusedWindowIndex].appName, "Browser") == 0) {
        BrowserGeom g = computeBrowserGeom(windows[focusedWindowIndex]);
        clampScroll(g.viewH);
    } else if (webBrowserScrollY < 0) {
        webBrowserScrollY = 0;
    }
    desktopNeedsRedraw = true;
}

bool handleWebBrowserEscape() {
    if (urlInputActive) {
        urlInputActive = false;
        urlInputBuffer = webBrowserURL;
        desktopNeedsRedraw = true;
        return true; // Consumed: keep browser window open
    }
    if (webBrowserLoading) {
        webBrowserStop();
        return true; // Consumed: stop loading first
    }
    return false; // Let Window Manager close Browser window
}

static void scrollFocusedLinkIntoView() {
    if (wbFocusedLink < 0 || wbFocusedLink >= wbLinkBoxCount) return;
    int viewH = 200;
    if (focusedWindowIndex != -1 && strcmp(windows[focusedWindowIndex].appName, "Browser") == 0) {
        viewH = computeBrowserGeom(windows[focusedWindowIndex]).viewH;
    }
    const LinkHitBox &hb = wbLinkBoxes[wbFocusedLink];
    if (hb.docY < webBrowserScrollY + 12) {
        webBrowserScrollY = max(0, hb.docY - 24);
    } else if (hb.docY + hb.h > webBrowserScrollY + viewH - 12) {
        webBrowserScrollY = hb.docY + hb.h - viewH + 24;
    }
    clampScroll(viewH);
}

void handleWebBrowserInputKey(ParsedKey pk) {
    if (!ensureBrowserBuffers()) return;

    // 1. Address Bar Typing Mode (urlInputActive)
    if (urlInputActive) {
        if (pk.isEnter) {
            urlInputActive = false;
            String target = urlInputBuffer;
            target.trim();
            if (target.length() > 0) {
                webBrowserLoad(target, true);
            }
            desktopNeedsRedraw = true;
            return;
        }
        if (pk.isBackspace) {
            if (urlInputBuffer.length() > 0) {
                urlInputBuffer.remove(urlInputBuffer.length() - 1);
                desktopNeedsRedraw = true;
            }
            return;
        }
        if (pk.isCtrl && (pk.printableChar == 'u' || pk.printableChar == 'U' || pk.printableChar == 'a' || pk.printableChar == 'A')) {
            urlInputBuffer = "";
            desktopNeedsRedraw = true;
            return;
        }
        if (pk.printableChar >= 32 && pk.printableChar <= 126 && urlInputBuffer.length() < 240) {
            urlInputBuffer += pk.printableChar;
            desktopNeedsRedraw = true;
        }
        return;
    }

    // 2. Full Keyboard-Only Browsing Mode
    int viewH = 200;
    if (focusedWindowIndex != -1 && strcmp(windows[focusedWindowIndex].appName, "Browser") == 0) {
        viewH = computeBrowserGeom(windows[focusedWindowIndex]).viewH;
    }

    // Focus address bar: L, Ctrl+L, F6
    if (pk.normalizedKey == "F6" || pk.printableChar == 'l' || pk.printableChar == 'L') {
        urlInputActive = true;
        urlInputBuffer = webBrowserURL;
        desktopNeedsRedraw = true;
        return;
    }

    // Reload / Stop: R, F5
    if (pk.normalizedKey == "F5" || pk.printableChar == 'r' || pk.printableChar == 'R') {
        webBrowserReload();
        return;
    }

    // Home: H
    if (pk.printableChar == 'h' || pk.printableChar == 'H') {
        webBrowserHome();
        return;
    }

    // Back: Backspace, B, Alt+Left
    if (pk.isBackspace || pk.printableChar == 'b' || pk.printableChar == 'B' ||
        (pk.isAlt && pk.normalizedKey == "LEFT")) {
        webBrowserBack();
        return;
    }

    // Forward: F, Alt+Right
    if (pk.printableChar == 'f' || pk.printableChar == 'F' ||
        (pk.isAlt && pk.normalizedKey == "RIGHT")) {
        webBrowserForward();
        return;
    }

    // Cycle links: Tab / Shift+Tab / n / p
    if (pk.normalizedKey == "\t" || pk.normalizedKey == "TAB" || pk.printableChar == 'n' || pk.printableChar == 'p') {
        if (wbLinkBoxCount > 0) {
            bool backwards = pk.isShift || (pk.printableChar == 'p');
            if (backwards) {
                wbFocusedLink = (wbFocusedLink <= 0) ? (wbLinkBoxCount - 1) : (wbFocusedLink - 1);
            } else {
                wbFocusedLink = (wbFocusedLink + 1) % wbLinkBoxCount;
            }
            scrollFocusedLinkIntoView();
            desktopNeedsRedraw = true;
        }
        return;
    }

    // Open focused link: Enter
    if (pk.isEnter) {
        if (wbFocusedLink >= 0 && wbFocusedLink < wbLinkBoxCount && wbTextArena) {
            const LinkHitBox &hb = wbLinkBoxes[wbFocusedLink];
            String href;
            href.reserve(hb.hrefLen);
            for (uint16_t k = 0; k < hb.hrefLen; k++) href += wbTextArena[hb.hrefOffset + k];
            if (href.length() > 0) webBrowserLoad(href, true);
        }
        return;
    }

    // Smooth & Page Scrolling
    if (pk.normalizedKey == "UP" || (pk.isArrow && pk.arrowDirection == 0)) {
        webBrowserScrollY -= 24;
        clampScroll(viewH);
        desktopNeedsRedraw = true;
    } else if (pk.normalizedKey == "DOWN" || (pk.isArrow && pk.arrowDirection == 1)) {
        webBrowserScrollY += 24;
        clampScroll(viewH);
        desktopNeedsRedraw = true;
    } else if (pk.normalizedKey == "PGUP" || pk.normalizedKey == "LEFT" || (pk.isArrow && pk.arrowDirection == 2)) {
        webBrowserScrollY -= max(60, viewH - 30);
        clampScroll(viewH);
        desktopNeedsRedraw = true;
    } else if (pk.normalizedKey == "PGDN" || pk.normalizedKey == "RIGHT" || (pk.isArrow && pk.arrowDirection == 3) || pk.printableChar == ' ') {
        webBrowserScrollY += max(60, viewH - 30);
        clampScroll(viewH);
        desktopNeedsRedraw = true;
    } else if (pk.normalizedKey == "HOME") {
        webBrowserScrollY = 0;
        desktopNeedsRedraw = true;
    } else if (pk.normalizedKey == "END") {
        webBrowserScrollY = max(0, wbTotalDocH - viewH);
        desktopNeedsRedraw = true;
    }
}
