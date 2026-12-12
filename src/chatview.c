#include "chatview.h"

#include <Fonts.h>
#include <Memory.h>
#include <stdio.h>
#include <string.h>

#define kFontGeneva     3
#define kFontSystem     0

#define kBubbleFontSize 10
#define kLabelFontSize  9
#define kLineHeight     14
#define kLineAscent     10
#define kPadX           10
#define kPadY           6
#define kMarginX        10
#define kBubbleGap      10
#define kLabelHeight    13
#define kMaxTextWidth   268
#define kPendingHeight  34
#define kScrollUnit     4
#define kSideHeaderH    24
#define kSideFooterH    24
#define kSideRowH       29
#define kTagInset       6   /* left accent inset for evidence-tagged lines */
#define kTagBarW        3

/* Classic Mac Color QuickDraw palette (16-bit RGB components) */
static RGBColor MakeRGB(uint8_t r, uint8_t g, uint8_t b)
{
    RGBColor c;
    c.red   = (uint16_t)((uint16_t)r * 257u);
    c.green = (uint16_t)((uint16_t)g * 257u);
    c.blue  = (uint16_t)((uint16_t)b * 257u);
    return c;
}

static void SetForeRGB(uint8_t r, uint8_t g, uint8_t b)
{
    RGBColor c = MakeRGB(r, g, b);
    RGBForeColor(&c);
}

static void SetBackRGB(uint8_t r, uint8_t g, uint8_t b)
{
    RGBColor c = MakeRGB(r, g, b);
    RGBBackColor(&c);
}

static void ResetColors(void)
{
    SetForeRGB(0, 0, 0);
    SetBackRGB(255, 255, 255);
}

/* Detect "[FACT]" / "[STEP]" / "[ASSUMPTION]" / "[CHECK]" at text[pos] after optional
 * leading spaces (case-insensitive). Returns CHAT_TAG_* and chars through "]" in *prefixLen. */
static uint8_t DetectEvidenceTag(const char *text, short pos, short end, short *prefixLen)
{
    static const char *const kNames[4] = { "[FACT]", "[STEP]", "[ASSUMPTION]", "[CHECK]" };
    short p = pos;
    short k;

    while (p < end && text[p] == ' ') p++;
    if (p >= end || text[p] != '[') return CHAT_TAG_NONE;

    for (k = 0; k < 4; k++) {
        const char *n = kNames[k];
        short j = 0;
        while (n[j] && (short)(p + j) < end) {
            char ch = text[p + j];
            if (ch >= 'a' && ch <= 'z') ch = (char)(ch - 'a' + 'A');
            if (ch != n[j]) break;
            j++;
        }
        if (n[j] == '\0') {
            if (prefixLen) *prefixLen = (short)(p - pos + j);
            return (uint8_t)(CHAT_TAG_FACT + k);
        }
    }
    return CHAT_TAG_NONE;
}

static void TagColors(uint8_t kind, Boolean inVerify,
                      uint8_t bar[3], uint8_t tint[3])
{
    switch (kind) {
    case CHAT_TAG_FACT:
        bar[0] = 36;  bar[1] = 98;  bar[2] = 170;
        tint[0] = 218; tint[1] = 231; tint[2] = 248;
        break;
    case CHAT_TAG_STEP:
        bar[0] = 74;  bar[1] = 84;  bar[2] = 128;
        tint[0] = 224; tint[1] = 228; tint[2] = 242;
        break;
    case CHAT_TAG_ASSUMPTION:
        bar[0] = 150; bar[1] = 84;  bar[2] = 6;   /* darker amber: >=4.5:1 on tint */
        if (inVerify) { tint[0] = 250; tint[1] = 232; tint[2] = 192; }
        else          { tint[0] = 253; tint[1] = 241; tint[2] = 212; }
        break;
    default: /* CHAT_TAG_CHECK */
        bar[0] = 16;  bar[1] = 112; bar[2] = 82;  /* >=4.5:1 on mint tint */
        tint[0] = 216; tint[1] = 243; tint[2] = 232;
        break;
    }
}

/* Measure wrapped lines for a bubble using Geneva 10pt in current GrafPort */
static void LayoutBubble(ChatBubble *b)
{
    short pos = 0;
    short maxLineW = 0;
    short maxW = (b->role == CHAT_ROLE_SYSTEM) ? 356 : kMaxTextWidth;
    Boolean allowTags = (b->role == CHAT_ROLE_ASSISTANT || b->role == CHAT_ROLE_VERIFY);
    Boolean paraStart = true;
    uint8_t paraTag = CHAT_TAG_NONE;

    TextFont(kFontGeneva);
    TextSize(kBubbleFontSize);
    TextFace(0);

    b->lineCount = 0;

    if (b->textLen == 0) {
        b->lines[0].offset = 0;
        b->lines[0].len = 0;
        b->lines[0].widthPx = 0;
        b->lines[0].tagKind = CHAT_TAG_NONE;
        b->lines[0].isTagStart = 0;
        b->lines[0].tagPrefixLen = 0;
        b->lineCount = 1;
        b->bubbleW = 48;
        b->bubbleH = kLineHeight + kPadY * 2;
        b->layoutDirty = false;
        return;
    }

    while (pos < b->textLen && b->lineCount < CHAT_MAX_LINES) {
        short lineStart = pos;
        short lastSpace = -1;
        short lastSpaceW = 0;
        short curLen = 0;
        short curW = 0;
        Boolean hitCR = false;
        short lineMaxW = maxW;
        uint8_t tagKind = CHAT_TAG_NONE;
        uint8_t isTagStart = 0;
        short tagPrefix = 0;

        if (allowTags) {
            if (paraStart) {
                paraTag = DetectEvidenceTag(b->text, pos, b->textLen, &tagPrefix);
                isTagStart = (paraTag != CHAT_TAG_NONE) ? 1 : 0;
            }
            tagKind = paraTag;
            if (tagKind != CHAT_TAG_NONE) lineMaxW = (short)(maxW - kTagInset);
        }

        while (pos < b->textLen) {
            char ch = b->text[pos];
            short cw;
            if (ch == '\r' || ch == '\n') {
                pos++;
                /* Treat a CR LF pair as one paragraph break (no phantom blank line) */
                if (ch == '\r' && pos < b->textLen && b->text[pos] == '\n') pos++;
                hitCR = true;
                break;
            }
            cw = TextWidth((Ptr)b->text, lineStart, (short)(curLen + 1));
            if (cw > lineMaxW && curLen > 0) {
                if (lastSpace > lineStart) {
                    curLen = (short)(lastSpace - lineStart);
                    curW = lastSpaceW;
                    pos = (short)(lastSpace + 1);
                }
                break;
            }
            if (ch == ' ') {
                lastSpace = pos;
                lastSpaceW = curW;
            }
            curLen++;
            curW = cw;
            pos++;
        }

        /* Trim trailing space on wrapped line */
        while (curLen > 0 && b->text[lineStart + curLen - 1] == ' ' && !hitCR) {
            curLen--;
            curW = TextWidth((Ptr)b->text, lineStart, curLen);
        }

        b->lines[b->lineCount].offset = lineStart;
        b->lines[b->lineCount].len = curLen;
        b->lines[b->lineCount].widthPx = curW;
        b->lines[b->lineCount].tagKind = tagKind;
        b->lines[b->lineCount].isTagStart = isTagStart;
        b->lines[b->lineCount].tagPrefixLen = (uint8_t)((tagPrefix > 255) ? 0 : tagPrefix);
        {
            short fullW = (tagKind != CHAT_TAG_NONE) ? (short)(curW + kTagInset) : curW;
            if (fullW > maxLineW) maxLineW = fullW;
        }
        b->lineCount++;
        paraStart = hitCR;

        /* If text ended right on a CR, add an empty trailing line only while streaming */
        if (hitCR && pos == b->textLen && b->lineCount < CHAT_MAX_LINES) {
            b->lines[b->lineCount].offset = pos;
            b->lines[b->lineCount].len = 0;
            b->lines[b->lineCount].widthPx = 0;
            b->lines[b->lineCount].tagKind = CHAT_TAG_NONE;
            b->lines[b->lineCount].isTagStart = 0;
            b->lines[b->lineCount].tagPrefixLen = 0;
            b->lineCount++;
        }
    }

    if (b->lineCount == 0) {
        b->lineCount = 1;
        b->lines[0].offset = 0;
        b->lines[0].len = 0;
        b->lines[0].widthPx = 0;
        b->lines[0].tagKind = CHAT_TAG_NONE;
        b->lines[0].isTagStart = 0;
        b->lines[0].tagPrefixLen = 0;
    }

    b->bubbleW = (short)(maxLineW + kPadX * 2);
    if (b->bubbleW < 48) b->bubbleW = 48;
    b->bubbleH = (short)(b->lineCount * kLineHeight + kPadY * 2);
    b->layoutDirty = false;
}

static Boolean ShowPendingBubble(const ChatView *cv)
{
    if (cv->uiState != SCIM_UI_CONNECTING &&
        cv->uiState != SCIM_UI_WORKING &&
        cv->uiState != SCIM_UI_THINKING &&
        cv->uiState != SCIM_UI_TOOL &&
        cv->uiState != SCIM_UI_COMPACTING) {
        return false;
    }
    if (cv->uiState != SCIM_UI_COMPACTING &&
        cv->uiState != SCIM_UI_TOOL &&
        cv->activeAssistantIdx >= 0 &&
        cv->bubbles[cv->activeAssistantIdx].textLen > 0) {
        return false;
    }
    return true;
}

static void ReflowAll(ChatView *cv)
{
    GrafPtr savePort;
    int32_t y = 10;
    short i;

    GetPort(&savePort);
    SetPort(cv->window);

    for (i = 0; i < cv->bubbleCount; i++) {
        ChatBubble *b = &cv->bubbles[i];
        /* Hide empty active assistant placeholder while pending animation bubble shows */
        if (i == cv->activeAssistantIdx && b->textLen == 0 && ShowPendingBubble(cv)) {
            b->topY = (short)y;
            continue;
        }
        if (b->layoutDirty) {
            LayoutBubble(b);
        }
        if (b->role == CHAT_ROLE_USER || b->role == CHAT_ROLE_ASSISTANT ||
            b->role == CHAT_ROLE_TOOL || b->role == CHAT_ROLE_VERIFY) {
            y += kLabelHeight;
        }
        b->topY = (short)y;
        y += b->bubbleH + kBubbleGap;
    }

    if (ShowPendingBubble(cv)) {
        y += kLabelHeight + kPendingHeight + kBubbleGap;
    }

    cv->totalHeight = y + 6;
    SetPort(savePort);
}

static int32_t MaxScrollY(const ChatView *cv)
{
    int32_t viewH = (int32_t)(cv->viewRect.bottom - cv->viewRect.top);
    int32_t m = cv->totalHeight - viewH;
    return (m > 0) ? m : 0;
}

static void SyncScrollBar(ChatView *cv)
{
    int32_t maxY, maxSteps, curSteps;
    GrafPtr savePort;
    if (!cv->scrollBar) return;
    maxY = MaxScrollY(cv);
    if (cv->scrollY > maxY) cv->scrollY = maxY;
    if (cv->scrollY < 0) cv->scrollY = 0;

    maxSteps = (maxY + kScrollUnit - 1) / kScrollUnit;
    if (maxSteps > 32000) maxSteps = 32000;
    curSteps = (cv->scrollY + kScrollUnit - 1) / kScrollUnit;
    if (curSteps > maxSteps) curSteps = maxSteps;

    GetPort(&savePort);
    SetPort(cv->window);
    SetControlMinimum(cv->scrollBar, 0);
    SetControlMaximum(cv->scrollBar, (short)maxSteps);
    SetControlValue(cv->scrollBar, (short)curSteps);
    Draw1Control(cv->scrollBar);
    SetPort(savePort);
}

/* Draw classic rounded chat bubble with subtle corner tail */
static void DrawBubbleBox(const Rect *r, Boolean isRight,
                          uint8_t fr, uint8_t fg, uint8_t fb,
                          uint8_t br, uint8_t bg, uint8_t bb)
{
    Rect tail;

    /* Subtle 1px drop shadow */
    {
        Rect sh = *r;
        OffsetRect(&sh, 1, 1);
        SetForeRGB(218, 222, 230);
        PaintRoundRect(&sh, 14, 14);
    }

    /* Main bubble fill */
    SetForeRGB(fr, fg, fb);
    PaintRoundRect(r, 14, 14);

    /* Small corner tail notch at bottom-right (user) or bottom-left (assistant) */
    if (isRight) {
        SetRect(&tail, (short)(r->right - 7), (short)(r->bottom - 7), r->right, r->bottom);
    } else {
        SetRect(&tail, r->left, (short)(r->bottom - 7), (short)(r->left + 7), r->bottom);
    }
    PaintRect(&tail);

    /* Crisp border */
    SetForeRGB(br, bg, bb);
    PenSize(1, 1);
    FrameRoundRect(r, 14, 14);
    /* Square off the tail corner edge cleanly */
    if (isRight) {
        MoveTo((short)(r->right - 1), (short)(r->bottom - 7));
        LineTo((short)(r->right - 1), (short)(r->bottom - 1));
        LineTo((short)(r->right - 7), (short)(r->bottom - 1));
    } else {
        MoveTo(r->left, (short)(r->bottom - 7));
        LineTo(r->left, (short)(r->bottom - 1));
        LineTo((short)(r->left + 7), (short)(r->bottom - 1));
    }
}

/* Draw animated barber-pole pill (classic Mac indeterminate progress bar) */
static void DrawBarberPole(const Rect *r, uint16_t phase,
                           uint8_t bgR, uint8_t bgG, uint8_t bgB,
                           uint8_t stR, uint8_t stG, uint8_t stB)
{
    RgnHandle oldClip = NewRgn();
    Rect inner = *r;
    short x, h, offset;

    GetClip(oldClip);
    InsetRect(&inner, 1, 1);
    ClipRect(&inner);

    SetForeRGB(bgR, bgG, bgB);
    PaintRect(&inner);

    SetForeRGB(stR, stG, stB);
    h = (short)(inner.bottom - inner.top);
    offset = (short)((phase * 2) % 10);
    PenSize(3, 1);
    for (x = (short)(inner.left - h - 10 + offset); x < inner.right + h + 10; x += 10) {
        MoveTo(x, inner.bottom);
        LineTo((short)(x + h), inner.top);
    }
    PenNormal();

    SetClip(oldClip);
    DisposeRgn(oldClip);

    SetForeRGB(80, 100, 130);
    FrameRoundRect(r, 6, 6);
}

/* Draw animated 4-point thinking sparkle centered at (cx, cy) */
static void DrawSparkle(short cx, short cy, uint16_t frame)
{
    static const short kArm[8] = { 3, 4, 5, 6, 5, 4, 3, 4 };
    short arm = kArm[frame & 7];
    Rect dot;

    /* Warm golden glow center */
    SetForeRGB(245, 195, 66);
    SetRect(&dot, (short)(cx - 2), (short)(cy - 2), (short)(cx + 3), (short)(cy + 3));
    PaintOval(&dot);

    /* Crisp pulsing cross rays */
    SetForeRGB(204, 130, 0);
    MoveTo((short)(cx - arm), cy); LineTo((short)(cx + arm), cy);
    MoveTo(cx, (short)(cy - arm)); LineTo(cx, (short)(cy + arm));

    /* Diagonal mini-rays on peak frames */
    if ((frame & 7) >= 2 && (frame & 7) <= 4) {
        short d = (short)(arm - 2);
        MoveTo((short)(cx - d), (short)(cy - d)); LineTo((short)(cx + d), (short)(cy + d));
        MoveTo((short)(cx - d), (short)(cy + d)); LineTo((short)(cx + d), (short)(cy - d));
    }

    /* Orbiting satellite spark */
    {
        static const short ox[8] = {  6,  4,  0, -4, -6, -4,  0,  4 };
        static const short oy[8] = {  0,  4,  6,  4,  0, -4, -6, -4 };
        short sx = (short)(cx + ox[frame & 7]);
        short sy = (short)(cy + oy[frame & 7]);
        SetForeRGB(230, 150, 20);
        SetRect(&dot, (short)(sx - 1), (short)(sy - 1), (short)(sx + 2), (short)(sy + 2));
        PaintOval(&dot);
    }
}

/* Animated inward-compressing brackets + core dot for Compacting state */
static void DrawCompactIcon(short cx, short cy, uint16_t frame)
{
    static const short kSpread[8] = { 6, 5, 4, 3, 2, 3, 4, 5 };
    short sp = kSpread[frame & 7];
    Rect core;

    /* Left inward chevron > */
    SetForeRGB(96, 74, 186);
    MoveTo((short)(cx - sp - 3), (short)(cy - 4));
    LineTo((short)(cx - sp), cy);
    LineTo((short)(cx - sp - 3), (short)(cy + 4));

    /* Right inward chevron < */
    MoveTo((short)(cx + sp + 3), (short)(cy - 4));
    LineTo((short)(cx + sp), cy);
    LineTo((short)(cx + sp + 3), (short)(cy + 4));

    /* Pulsing center memory block */
    SetForeRGB(sp <= 3 ? 64 : 124, sp <= 3 ? 148 : 112, sp <= 3 ? 172 : 210);
    SetRect(&core, (short)(cx - 2), (short)(cy - 2), (short)(cx + 3), (short)(cy + 3));
    PaintRect(&core);
}

/* Draw animated spinning teal gear/diamond icon for tool execution */
static void DrawToolIcon(short cx, short cy, uint16_t frame)
{
    Rect r;
    short phase = (short)(frame & 3);
    SetRect(&r, (short)(cx - 4), (short)(cy - 4), (short)(cx + 5), (short)(cy + 5));
    SetForeRGB(24, 140, 120);
    FrameOval(&r);
    SetForeRGB(18, 118, 102);
    if (phase == 0 || phase == 2) {
        MoveTo((short)(cx - 6), cy); LineTo((short)(cx + 6), cy);
        MoveTo(cx, (short)(cy - 6)); LineTo(cx, (short)(cy + 6));
    } else {
        MoveTo((short)(cx - 4), (short)(cy - 4)); LineTo((short)(cx + 4), (short)(cy + 4));
        MoveTo((short)(cx - 4), (short)(cy + 4)); LineTo((short)(cx + 4), (short)(cy - 4));
    }
    SetRect(&r, (short)(cx - 2), (short)(cy - 2), (short)(cx + 3), (short)(cy + 3));
    SetForeRGB(220, 248, 240);
    PaintOval(&r);
}

static void FormatTokShort(uint32_t n, char *out, size_t cap)
{
    if (n < 1000u) {
        snprintf(out, cap, "%lu", (unsigned long)n);
    } else if (n < 10000u) {
        uint32_t tenths = (n + 50u) / 100u;
        if ((tenths % 10u) == 0) {
            snprintf(out, cap, "%luk", (unsigned long)(tenths / 10u));
        } else {
            snprintf(out, cap, "%lu.%luk", (unsigned long)(tenths / 10u),
                     (unsigned long)(tenths % 10u));
        }
    } else if (n < 1000000u) {
        uint32_t k = (n + 500u) / 1000u;
        snprintf(out, cap, "%luk", (unsigned long)k);
    } else {
        uint32_t tenths = (n + 50000u) / 100000u;
        if ((tenths % 10u) == 0) {
            snprintf(out, cap, "%luM", (unsigned long)(tenths / 10u));
        } else {
            snprintf(out, cap, "%lu.%luM", (unsigned long)(tenths / 10u),
                     (unsigned long)(tenths % 10u));
        }
    }
}

/* Draw in-chat left-side animated pending bubble (Connecting / Working / Thinking / Compacting) */
static void DrawPendingBubble(const ChatView *cv, short localTopY)
{
    Rect bRect;
    short labelY = (short)(localTopY - 3);
    char label[48];
    unsigned char pstr[64];
    short bx = kMarginX;
    short bw = 152;
    short bh = kPendingHeight;

    /* Sender caption */
    TextFont(kFontGeneva);
    TextSize(kLabelFontSize);
    TextFace(0);
    SetForeRGB(108, 118, 132);
    MoveTo((short)(bx + 4), labelY);
    if (cv->activeIsVerify &&
        (cv->uiState == SCIM_UI_CONNECTING || cv->uiState == SCIM_UI_WORKING ||
         cv->uiState == SCIM_UI_THINKING)) {
        SetForeRGB(150, 88, 10);
        if (cv->uiState == SCIM_UI_THINKING) {
            DrawString("\pVerification (thinking)");
            bw = 186;
        } else {
            DrawString("\pVerification");
        }
    } else if (cv->uiState == SCIM_UI_THINKING) {
        DrawString("\pAssistant (thinking)");
        bw = 186;
    } else if (cv->uiState == SCIM_UI_TOOL) {
        DrawString("\pMac Tool");
        bw = 186;
    } else if (cv->uiState == SCIM_UI_COMPACTING) {
        DrawString("\pScimitarHarness (compacting)");
        bw = 204;
    } else {
        DrawString("\pAssistant");
    }

    SetRect(&bRect, bx, localTopY, (short)(bx + bw), (short)(localTopY + bh));

    if (cv->uiState == SCIM_UI_TOOL) {
        DrawBubbleBox(&bRect, false, 230, 246, 240, 68, 152, 134);
        DrawToolIcon((short)(bRect.left + 20), (short)(bRect.top + bh / 2), cv->animFrame);

        snprintf(label, sizeof(label), "Running tool%.*s",
                 (int)((cv->animFrame / 2) % 4), "...");
        TextFont(kFontGeneva);
        TextSize(kBubbleFontSize);
        SetForeRGB(20, 92, 78);
        MoveTo((short)(bRect.left + 36), (short)(bRect.top + 21));
        {
            size_t n = strlen(label);
            if (n > 60) n = 60;
            pstr[0] = (unsigned char)n;
            memcpy(pstr + 1, label, n);
            DrawString(pstr);
        }
    } else if (cv->uiState == SCIM_UI_COMPACTING) {
        DrawBubbleBox(&bRect, false, 240, 236, 255, 118, 96, 192);
        DrawCompactIcon((short)(bRect.left + 20), (short)(bRect.top + bh / 2), cv->animFrame);

        snprintf(label, sizeof(label), "Compacting context%.*s",
                 (int)((cv->animFrame / 2) % 4), "...");
        TextFont(kFontGeneva);
        TextSize(kBubbleFontSize);
        SetForeRGB(76, 56, 152);
        MoveTo((short)(bRect.left + 38), (short)(bRect.top + 21));
        {
            size_t n = strlen(label);
            if (n > 60) n = 60;
            pstr[0] = (unsigned char)n;
            memcpy(pstr + 1, label, n);
            DrawString(pstr);
        }
    } else if (cv->uiState == SCIM_UI_THINKING) {
        DrawBubbleBox(&bRect, false, 255, 247, 224, 204, 146, 30);
        DrawSparkle((short)(bRect.left + 18), (short)(bRect.top + bh / 2), cv->animFrame);

        if (cv->uiMetric > 0) {
            snprintf(label, sizeof(label), "Thinking%.*s (%lu)",
                     (int)((cv->animFrame / 2) % 4), "...", (unsigned long)cv->uiMetric);
        } else {
            snprintf(label, sizeof(label), "Thinking%.*s",
                     (int)((cv->animFrame / 2) % 4), "...");
        }
        TextFont(kFontGeneva);
        TextSize(kBubbleFontSize);
        SetForeRGB(130, 82, 0);
        MoveTo((short)(bRect.left + 34), (short)(bRect.top + 21));
        {
            size_t n = strlen(label);
            if (n > 60) n = 60;
            pstr[0] = (unsigned char)n;
            memcpy(pstr + 1, label, n);
            DrawString(pstr);
        }
    } else if (cv->uiState == SCIM_UI_WORKING) {
        Rect pole;
        DrawBubbleBox(&bRect, false, 232, 236, 244, 148, 158, 176);

        SetRect(&pole, (short)(bRect.left + 12), (short)(bRect.top + 12),
                (short)(bRect.left + 58), (short)(bRect.top + 22));
        DrawBarberPole(&pole, cv->animFrame, 214, 228, 248, 43, 108, 176);

        snprintf(label, sizeof(label), "Working%.*s",
                 (int)((cv->animFrame / 2) % 4), "...");
        TextFont(kFontGeneva);
        TextSize(kBubbleFontSize);
        SetForeRGB(52, 64, 84);
        MoveTo((short)(bRect.left + 66), (short)(bRect.top + 21));
        {
            size_t n = strlen(label);
            pstr[0] = (unsigned char)n;
            memcpy(pstr + 1, label, n);
            DrawString(pstr);
        }
    } else {
        /* Connecting: 3 animated bouncing dots */
        static const short kBounce[12] = { 0, -2, -4, -5, -4, -2, 0, 0, 0, 0, 0, 0 };
        short d;
        DrawBubbleBox(&bRect, false, 232, 236, 244, 148, 158, 176);

        for (d = 0; d < 3; d++) {
            short idx = (short)((cv->animFrame + d * 3) % 12);
            short dy = kBounce[idx];
            short cx = (short)(bRect.left + 18 + d * 12);
            short cy = (short)(bRect.top + 18 + dy);
            Rect dot;
            if (dy < -2) {
                SetForeRGB(43, 108, 176);
            } else {
                SetForeRGB(120, 144, 178);
            }
            SetRect(&dot, (short)(cx - 3), (short)(cy - 3), (short)(cx + 4), (short)(cy + 4));
            PaintOval(&dot);
        }

        snprintf(label, sizeof(label), "Connecting%.*s",
                 (int)((cv->animFrame / 2) % 4), "...");
        TextFont(kFontGeneva);
        TextSize(kBubbleFontSize);
        SetForeRGB(52, 64, 84);
        MoveTo((short)(bRect.left + 54), (short)(bRect.top + 21));
        {
            size_t n = strlen(label);
            pstr[0] = (unsigned char)n;
            memcpy(pstr + 1, label, n);
            DrawString(pstr);
        }
    }
}

static void RenderChatContents(ChatView *cv, short viewW, short viewH)
{
    Rect bgRect;
    short i;
    int32_t nextY = 10;

    SetRect(&bgRect, 0, 0, viewW, viewH);
    SetForeRGB(246, 247, 250);
    PaintRect(&bgRect);

    for (i = 0; i < cv->bubbleCount; i++) {
        ChatBubble *b = &cv->bubbles[i];
        short localTop;
        Rect bRect;
        short li;

        if (i == cv->activeAssistantIdx && b->textLen == 0 && ShowPendingBubble(cv)) {
            continue;
        }

        localTop = (short)(b->topY - cv->scrollY);
        nextY = b->topY + b->bubbleH + kBubbleGap;

        /* Skip completely offscreen bubbles */
        if (localTop + b->bubbleH < -kLabelHeight || localTop > viewH + 20) {
            continue;
        }

        if (b->role == CHAT_ROLE_SYSTEM) {
            short bx = (short)((viewW - b->bubbleW) / 2);
            if (bx < 8) bx = 8;
            SetRect(&bRect, bx, localTop, (short)(bx + b->bubbleW), (short)(localTop + b->bubbleH));
            SetForeRGB(234, 237, 242);
            PaintRoundRect(&bRect, 12, 12);
            SetForeRGB(196, 202, 214);
            FrameRoundRect(&bRect, 12, 12);

            TextFont(kFontGeneva);
            TextSize(kBubbleFontSize);
            TextFace(0);
            SetForeRGB(88, 96, 112);
            for (li = 0; li < b->lineCount; li++) {
                short tx = (short)(bRect.left + (b->bubbleW - b->lines[li].widthPx) / 2);
                short ty = (short)(bRect.top + kPadY + li * kLineHeight + kLineAscent);
                MoveTo(tx, ty);
                if (b->lines[li].len > 0) {
                    DrawText((Ptr)b->text, b->lines[li].offset, b->lines[li].len);
                }
            }
        } else if (b->role == CHAT_ROLE_USER) {
            short bx = (short)(viewW - kMarginX - b->bubbleW);
            short youW;
            if (bx < kMarginX) bx = kMarginX;
            SetRect(&bRect, bx, localTop, (short)(bx + b->bubbleW), (short)(localTop + b->bubbleH));

            /* Right-aligned "You" caption */
            TextFont(kFontGeneva);
            TextSize(kLabelFontSize);
            TextFace(0);
            SetForeRGB(108, 118, 132);
            youW = StringWidth("\pYou");
            MoveTo((short)(bRect.right - youW - 4), (short)(localTop - 3));
            DrawString("\pYou");

            /* Classic Mac royal blue right-hand bubble with white text */
            DrawBubbleBox(&bRect, true, 38, 102, 184, 24, 70, 134);

            TextFont(kFontGeneva);
            TextSize(kBubbleFontSize);
            TextFace(0);
            SetForeRGB(255, 255, 255);
            for (li = 0; li < b->lineCount; li++) {
                short tx = (short)(bRect.left + kPadX);
                short ty = (short)(bRect.top + kPadY + li * kLineHeight + kLineAscent);
                MoveTo(tx, ty);
                if (b->lines[li].len > 0) {
                    DrawText((Ptr)b->text, b->lines[li].offset, b->lines[li].len);
                }
            }
        } else {
            /* Assistant, Verification, Tool, or Error bubble on the LEFT */
            Boolean isErr = (b->role == CHAT_ROLE_ERROR);
            Boolean isTool = (b->role == CHAT_ROLE_TOOL);
            Boolean isVerify = (b->role == CHAT_ROLE_VERIFY);
            uint8_t bodyR = 18, bodyG = 22, bodyB = 28;
            short bx = kMarginX;
            SetRect(&bRect, bx, localTop, (short)(bx + b->bubbleW), (short)(localTop + b->bubbleH));

            if (!isErr) {
                TextFont(kFontGeneva);
                TextSize(kLabelFontSize);
                TextFace(0);
                if (isTool) {
                    SetForeRGB(38, 126, 108);
                    MoveTo((short)(bRect.left + 4), (short)(localTop - 3));
                    DrawString("\pTool");
                } else if (isVerify) {
                    SetForeRGB(150, 88, 10);
                    MoveTo((short)(bRect.left + 4), (short)(localTop - 3));
                    DrawString("\pVerification");
                } else {
                    SetForeRGB(108, 118, 132);
                    MoveTo((short)(bRect.left + 4), (short)(localTop - 3));
                    DrawString("\pAssistant");
                }
            }

            if (isErr) {
                DrawBubbleBox(&bRect, false, 255, 236, 236, 196, 60, 60);
                SetForeRGB(150, 24, 24);
            } else if (isTool) {
                DrawBubbleBox(&bRect, false, 232, 246, 242, 76, 152, 134);
                SetForeRGB(20, 74, 62);
            } else if (isVerify) {
                DrawBubbleBox(&bRect, false, 255, 246, 222, 206, 146, 36);
                bodyR = 58; bodyG = 36; bodyB = 6;
                SetForeRGB(bodyR, bodyG, bodyB);
            } else {
                DrawBubbleBox(&bRect, false, 230, 234, 242, 148, 158, 176);
                SetForeRGB(bodyR, bodyG, bodyB);
            }

            TextFont(kFontGeneva);
            TextSize(kBubbleFontSize);
            TextFace(0);
            for (li = 0; li < b->lineCount; li++) {
                const ChatLine *ln = &b->lines[li];
                short tx = (short)(bRect.left + kPadX);
                short ty = (short)(bRect.top + kPadY + li * kLineHeight + kLineAscent);
                short rest = ln->len;
                short restOff = ln->offset;

                if (ln->tagKind != CHAT_TAG_NONE) {
                    uint8_t barRGB[3], tintRGB[3];
                    Rect row, bar;
                    TagColors(ln->tagKind, isVerify, barRGB, tintRGB);

                    /* Subtle tinted row backdrop + crisp 3px left accent bar */
                    SetRect(&row, (short)(bRect.left + kPadX - 2),
                            (short)(bRect.top + kPadY + li * kLineHeight),
                            (short)(bRect.right - kPadX + 3),
                            (short)(bRect.top + kPadY + (li + 1) * kLineHeight));
                    SetForeRGB(tintRGB[0], tintRGB[1], tintRGB[2]);
                    PaintRect(&row);
                    bar = row;
                    bar.right = (short)(bar.left + kTagBarW);
                    SetForeRGB(barRGB[0], barRGB[1], barRGB[2]);
                    PaintRect(&bar);

                    tx = (short)(tx + kTagInset);
                    MoveTo(tx, ty);
                    if (ln->isTagStart && ln->tagPrefixLen > 0 && ln->tagPrefixLen <= ln->len) {
                        /* High-contrast accent color on the [TAG] prefix */
                        SetForeRGB(barRGB[0], barRGB[1], barRGB[2]);
                        DrawText((Ptr)b->text, ln->offset, ln->tagPrefixLen);
                        rest = (short)(ln->len - ln->tagPrefixLen);
                        restOff = (short)(ln->offset + ln->tagPrefixLen);
                    }
                    SetForeRGB(bodyR, bodyG, bodyB);
                } else {
                    MoveTo(tx, ty);
                }
                if (rest > 0) {
                    DrawText((Ptr)b->text, restOff, rest);
                }
            }

            /* Blinking live streaming caret at the end of active assistant bubble */
            if (i == cv->activeAssistantIdx && cv->uiState == SCIM_UI_STREAMING &&
                ((cv->animFrame / 2) & 1) == 0 && b->lineCount > 0) {
                short last = (short)(b->lineCount - 1);
                short cx = (short)(bRect.left + kPadX + b->lines[last].widthPx + 2);
                short cy = (short)(bRect.top + kPadY + last * kLineHeight + 1);
                Rect caret;
                if (b->lines[last].tagKind != CHAT_TAG_NONE) cx = (short)(cx + kTagInset);
                if (cx + 3 < bRect.right - 2) {
                    SetForeRGB(38, 102, 184);
                    SetRect(&caret, cx, cy, (short)(cx + 3), (short)(cy + 11));
                    PaintRect(&caret);
                }
            }
        }
    }

    if (ShowPendingBubble(cv)) {
        short pendTop = (short)(nextY + kLabelHeight - cv->scrollY);
        if (pendTop + kPendingHeight >= -kLabelHeight && pendTop <= viewH + 20) {
            DrawPendingBubble(cv, pendTop);
        }
    }

    ResetColors();
}

static void RenderStatusContents(const ChatView *cv, short w, short h)
{
    Rect bg;
    unsigned char pstr[164];
    short cy = (short)(h / 2);

    SetRect(&bg, 0, 0, w, h);
    SetForeRGB(255, 255, 255);
    PaintRect(&bg);

    switch (cv->uiState) {
    case SCIM_UI_READY: {
        /* Gentle breathing green status dot */
        Boolean bright = ((cv->animFrame / 5) & 1) != 0;
        Rect halo, dot;
        SetRect(&halo, 3, (short)(cy - 5), 13, (short)(cy + 5));
        SetForeRGB(bright ? 196 : 224, bright ? 242 : 246, bright ? 210 : 230);
        PaintOval(&halo);

        SetRect(&dot, 5, (short)(cy - 3), 11, (short)(cy + 3));
        SetForeRGB(bright ? 42 : 56, bright ? 168 : 138, bright ? 92 : 84);
        PaintOval(&dot);
        break;
    }

    case SCIM_UI_CONNECTING: {
        /* 8-dot circular radar spinner */
        static const short dx[8] = {  5,  4,  0, -4, -5, -4,  0,  4 };
        static const short dy[8] = {  0,  4,  5,  4,  0, -4, -5, -4 };
        short k;
        short head = (short)(cv->animFrame & 7);
        for (k = 0; k < 8; k++) {
            short dist = (short)((head - k + 8) & 7);
            short px = (short)(10 + dx[k]);
            short py = (short)(cy + dy[k]);
            Rect d;
            if (dist == 0)      SetForeRGB(32, 96, 184);
            else if (dist == 1) SetForeRGB(76, 136, 206);
            else if (dist == 2) SetForeRGB(134, 174, 224);
            else                SetForeRGB(206, 214, 226);
            SetRect(&d, (short)(px - 1), (short)(py - 1), (short)(px + 2), (short)(py + 2));
            PaintOval(&d);
        }
        break;
    }

    case SCIM_UI_WORKING: {
        /* Classic Mac barber-pole progress capsule */
        Rect pole;
        SetRect(&pole, 2, (short)(cy - 5), 38, (short)(cy + 5));
        DrawBarberPole(&pole, cv->animFrame, 214, 228, 248, 38, 102, 184);
        break;
    }

    case SCIM_UI_THINKING: {
        /* Animated golden thought-sparkle */
        DrawSparkle(12, cy, cv->animFrame);
        break;
    }

    case SCIM_UI_STREAMING: {
        /* Live 4-bar token-wave equalizer */
        static const short kWave[8] = { 3, 6, 10, 12, 9, 5, 7, 11 };
        short b;
        for (b = 0; b < 4; b++) {
            short bh = kWave[(cv->animFrame + b * 2) & 7];
            short bx = (short)(3 + b * 7);
            Rect bar;
            SetRect(&bar, bx, (short)(cy + 6 - bh), (short)(bx + 4), (short)(cy + 6));
            if (b & 1) SetForeRGB(24, 146, 160);
            else       SetForeRGB(38, 102, 184);
            PaintRect(&bar);
        }
        break;
    }

    case SCIM_UI_TOOL: {
        DrawToolIcon(12, cy, cv->animFrame);
        break;
    }

    case SCIM_UI_COMPACTING: {
        DrawCompactIcon(12, cy, cv->animFrame);
        break;
    }

    case SCIM_UI_NAMING: {
        DrawSparkle(12, cy, cv->animFrame);
        break;
    }

    case SCIM_UI_ERROR: {
        Rect dot;
        SetRect(&dot, 3, (short)(cy - 5), 13, (short)(cy + 5));
        SetForeRGB(204, 48, 48);
        PaintOval(&dot);
        SetForeRGB(255, 255, 255);
        MoveTo(8, (short)(cy - 3)); LineTo(8, (short)(cy + 1));
        MoveTo(8, (short)(cy + 3)); LineTo(8, (short)(cy + 3));
        break;
    }
    }

    /* Left status label (clipped so it never collides with right context meter) */
    TextFont(kFontGeneva);
    TextSize(kLabelFontSize);
    TextFace(0);
    if (cv->uiState == SCIM_UI_ERROR) {
        SetForeRGB(168, 28, 28);
    } else if (cv->uiState == SCIM_UI_THINKING || cv->uiState == SCIM_UI_NAMING) {
        SetForeRGB(140, 88, 0);
    } else if (cv->uiState == SCIM_UI_TOOL) {
        SetForeRGB(20, 108, 92);
    } else if (cv->uiState == SCIM_UI_COMPACTING) {
        SetForeRGB(82, 60, 162);
    } else if (cv->uiState == SCIM_UI_STREAMING) {
        SetForeRGB(22, 94, 134);
    } else {
        SetForeRGB(52, 60, 74);
    }

    {
        short meterStart = (short)(w - 252);
        short textX = (cv->uiState == SCIM_UI_WORKING) ? 44 :
                      (cv->uiState == SCIM_UI_STREAMING) ? 34 : 24;
        Rect clipR;
        size_t n = strlen(cv->statusText);
        if (n > 158) n = 158;
        pstr[0] = (unsigned char)n;
        memcpy(pstr + 1, cv->statusText, n);

        SetRect(&clipR, 0, 0, (short)(meterStart - 6), h);
        ClipRect(&clipR);
        MoveTo(textX, (short)(h - 4));
        DrawString(pstr);
        SetRect(&clipR, 0, 0, w, h);
        ClipRect(&clipR);

        /* Right-side Context Meter: bar + threshold tick + used/total (free) */
        if (cv->ctxTotal > 0 && meterStart > 120) {
            Rect barOuter, barFill;
            short barX = (short)(meterStart + 6);
            short barW = 54;
            short barTop = (short)(cy - 4);
            short barBot = (short)(cy + 5);
            uint32_t used = cv->ctxUsed;
            uint32_t total = cv->ctxTotal;
            uint32_t freeTok = (total > used) ? (total - used) : 0;
            uint32_t pct = (used >= total) ? 100u : ((used * 100u) / total);
            short fillW;
            char uBuf[16], tBuf[16], fBuf[16], ctxLabel[64];
            unsigned char cpstr[72];

            /* Divider */
            SetForeRGB(204, 210, 220);
            MoveTo(meterStart, 2);
            LineTo(meterStart, (short)(h - 2));

            /* Bar background */
            SetRect(&barOuter, barX, barTop, (short)(barX + barW), barBot);
            SetForeRGB(236, 239, 244);
            PaintRect(&barOuter);

            /* Filled usage bar */
            fillW = (short)(((uint32_t)(barW - 2) * (used > total ? total : used)) / total);
            if (used > 0 && fillW < 2) fillW = 2;
            if (fillW > 0) {
                uint8_t thr = cv->ctxCompactPct ? cv->ctxCompactPct : 85;
                SetRect(&barFill, (short)(barX + 1), (short)(barTop + 1),
                        (short)(barX + 1 + fillW), (short)(barBot - 1));
                if (pct >= thr) {
                    SetForeRGB(204, 58, 56);
                } else if (pct * 10u >= (uint32_t)thr * 7u) {
                    SetForeRGB(216, 144, 18);
                } else {
                    SetForeRGB(44, 160, 112);
                }
                PaintRect(&barFill);
            }

            /* Bar border */
            SetForeRGB(142, 150, 166);
            FrameRect(&barOuter);

            /* Auto-compact threshold tick mark on bar */
            if (cv->ctxCompactPct >= 10 && cv->ctxCompactPct <= 95) {
                short tx = (short)(barX + 1 + ((barW - 2) * cv->ctxCompactPct) / 100);
                SetForeRGB(88, 94, 110);
                MoveTo(tx, (short)(barTop - 1));
                LineTo(tx, barBot);
            }

            /* Text: "Ctx 420/1k (580 free)" */
            FormatTokShort(used, uBuf, sizeof(uBuf));
            FormatTokShort(total, tBuf, sizeof(tBuf));
            FormatTokShort(freeTok, fBuf, sizeof(fBuf));
            snprintf(ctxLabel, sizeof(ctxLabel), "Ctx %s/%s (%s free)", uBuf, tBuf, fBuf);

            TextFont(kFontGeneva);
            TextSize(kLabelFontSize);
            TextFace(0);
            if (cv->ctxCompactPct > 0 && pct >= cv->ctxCompactPct) {
                SetForeRGB(172, 36, 36);
            } else {
                SetForeRGB(64, 72, 86);
            }
            {
                size_t cn = strlen(ctxLabel);
                if (cn > 68) cn = 68;
                cpstr[0] = (unsigned char)cn;
                memcpy(cpstr + 1, ctxLabel, cn);
                MoveTo((short)(barX + barW + 6), (short)(h - 4));
                DrawString(cpstr);
            }
        }
    }

    ResetColors();
}

/* Draw 1-to-2 wrapped lines of Geneva 9pt text inside a sidebar row */
static void DrawSidebarTitle(const char *title, short x, short yTop, short maxW)
{
    short len = (short)strlen(title);
    short pos = 0;
    short line = 0;

    TextFont(kFontGeneva);
    TextSize(kLabelFontSize);
    TextFace(0);

    while (pos < len && line < 2) {
        short lineStart = pos;
        short lastSpace = -1;
        short curLen = 0;

        while (pos < len) {
            char ch = title[pos];
            short cw = TextWidth((Ptr)title, lineStart, (short)(curLen + 1));
            if (cw > maxW && curLen > 0) {
                if (line == 0 && lastSpace > lineStart) {
                    curLen = (short)(lastSpace - lineStart);
                    pos = (short)(lastSpace + 1);
                }
                break;
            }
            if (ch == ' ') lastSpace = pos;
            curLen++;
            pos++;
        }

        /* On 2nd line, add ".." if truncated */
        if (line == 1 && pos < len && curLen > 2) {
            char tmp[64];
            short n = (curLen > 58) ? 58 : curLen;
            while (n > 1 && TextWidth((Ptr)title, lineStart, n) + 10 > maxW) {
                n--;
            }
            memcpy(tmp, title + lineStart, (size_t)n);
            tmp[n] = '.';
            tmp[n + 1] = '.';
            MoveTo(x, (short)(yTop + 9 + line * 11));
            DrawText((Ptr)tmp, 0, (short)(n + 2));
        } else {
            MoveTo(x, (short)(yTop + 9 + line * 11));
            DrawText((Ptr)title, lineStart, curLen);
        }
        while (pos < len && title[pos] == ' ') pos++;
        line++;
    }
}

static void RenderSidebarContents(const ChatView *cv, short w, short h)
{
    Rect r, hdr, newBtn;
    short i;

    /* Clean light Platinum sidebar background */
    SetRect(&r, 0, 0, w, h);
    SetForeRGB(246, 247, 251);
    PaintRect(&r);

    /* Header strip */
    SetRect(&hdr, 0, 0, w, kSideHeaderH);
    SetForeRGB(228, 232, 240);
    PaintRect(&hdr);
    SetForeRGB(182, 188, 200);
    MoveTo(0, (short)(kSideHeaderH - 1));
    LineTo(w, (short)(kSideHeaderH - 1));

    /* "Chats" heading */
    TextFont(kFontGeneva);
    TextSize(kLabelFontSize);
    TextFace(bold);
    SetForeRGB(44, 52, 68);
    MoveTo(7, 16);
    DrawString("\pChats");

    /* "+ New" rounded cobalt pill button */
    SetRect(&newBtn, (short)(w - 50), 4, (short)(w - 6), 20);
    SetForeRGB(44, 112, 206);
    PaintRoundRect(&newBtn, 8, 8);
    SetForeRGB(26, 78, 158);
    FrameRoundRect(&newBtn, 8, 8);
    TextFace(bold);
    SetForeRGB(255, 255, 255);
    MoveTo((short)(newBtn.left + 8), (short)(newBtn.top + 11));
    DrawString("\p+ New");
    TextFace(0);

    /* Chat rows */
    {
        short listBottom = (short)(h - kSideFooterH);
        for (i = 0; i < cv->sidebarCount; i++) {
            short ry = (short)(kSideHeaderH + 1 + i * kSideRowH);
            Rect rowR;
            Boolean sel = (i == cv->sidebarActive);
            short textX = 8;
            short textMaxW = (short)(w - 14);

            if (ry + kSideRowH - 2 > listBottom) break;
            SetRect(&rowR, 3, ry, (short)(w - 3), (short)(ry + kSideRowH - 2));

            if (sel) {
                SetForeRGB(44, 112, 206);
                PaintRoundRect(&rowR, 7, 7);
                SetForeRGB(28, 82, 162);
                FrameRoundRect(&rowR, 7, 7);
            } else {
                /* Subtle row divider */
                SetForeRGB(224, 228, 236);
                MoveTo(6, (short)(ry + kSideRowH - 2));
                LineTo((short)(w - 6), (short)(ry + kSideRowH - 2));
            }

            if (cv->sidebarItems[i].isNaming) {
                Rect dot;
                Boolean pulse = ((cv->animFrame / 2) & 1) != 0;
                SetRect(&dot, 7, (short)(ry + 7), 12, (short)(ry + 12));
                if (sel) {
                    SetForeRGB(255, pulse ? 234 : 204, pulse ? 120 : 80);
                } else {
                    SetForeRGB(218, pulse ? 148 : 112, 16);
                }
                PaintOval(&dot);
                textX = 16;
                textMaxW = (short)(w - 22);
            }

            if (sel) {
                SetForeRGB(255, 255, 255);
            } else {
                SetForeRGB(38, 44, 58);
            }
            DrawSidebarTitle(cv->sidebarItems[i].title, textX, (short)(ry + 3), textMaxW);
        }
    }

    /* Footer strip: [Archive] [Archived (N)] */
    {
        Rect ftr, archBtn, browseBtn;
        char labelBuf[28];
        unsigned char pstr[32];
        size_t ln;
        short tw, tx;
        short fTop = (short)(h - kSideFooterH);

        SetRect(&ftr, 0, fTop, w, h);
        SetForeRGB(232, 236, 244);
        PaintRect(&ftr);
        SetForeRGB(182, 188, 200);
        MoveTo(0, fTop);
        LineTo(w, fTop);

        TextFont(kFontGeneva);
        TextSize(kLabelFontSize);

        /* Left pill: "Archive" */
        SetRect(&archBtn, 4, (short)(fTop + 4), 54, (short)(h - 4));
        SetForeRGB(248, 249, 252);
        PaintRoundRect(&archBtn, 6, 6);
        SetForeRGB(136, 144, 160);
        FrameRoundRect(&archBtn, 6, 6);
        TextFace(0);
        SetForeRGB(44, 52, 68);
        tw = StringWidth("\pArchive");
        tx = (short)(archBtn.left + ((archBtn.right - archBtn.left) - tw) / 2);
        MoveTo(tx, (short)(archBtn.top + 11));
        DrawString("\pArchive");

        /* Right pill: "Archived (N)" */
        SetRect(&browseBtn, 58, (short)(fTop + 4), (short)(w - 4), (short)(h - 4));
        if (cv->sidebarArchiveCount > 0) {
            SetForeRGB(224, 235, 250);
            PaintRoundRect(&browseBtn, 6, 6);
            SetForeRGB(96, 126, 174);
            FrameRoundRect(&browseBtn, 6, 6);
            TextFace(bold);
            SetForeRGB(28, 62, 118);
        } else {
            SetForeRGB(240, 242, 247);
            PaintRoundRect(&browseBtn, 6, 6);
            SetForeRGB(174, 180, 192);
            FrameRoundRect(&browseBtn, 6, 6);
            TextFace(0);
            SetForeRGB(116, 122, 136);
        }
        snprintf(labelBuf, sizeof(labelBuf), "Archived (%d)", (int)cv->sidebarArchiveCount);
        ln = strlen(labelBuf);
        if (ln > 30) ln = 30;
        pstr[0] = (unsigned char)ln;
        memcpy(pstr + 1, labelBuf, ln);
        tw = StringWidth(pstr);
        tx = (short)(browseBtn.left + ((browseBtn.right - browseBtn.left) - tw) / 2);
        MoveTo(tx, (short)(browseBtn.top + 11));
        DrawString(pstr);
        TextFace(0);
    }

    ResetColors();
}

void ChatView_Init(ChatView *cv, WindowPtr win, const Rect *frameRect,
                   const Rect *sidebarRect, const Rect *statusRect,
                   ControlHandle scrollBar)
{
    Rect gwRect;

    memset(cv, 0, sizeof(*cv));
    cv->window = win;
    cv->frameRect = *frameRect;
    cv->viewRect = *frameRect;
    InsetRect(&cv->viewRect, 1, 1);
    cv->sidebarFrameRect = *sidebarRect;
    cv->sidebarViewRect = *sidebarRect;
    InsetRect(&cv->sidebarViewRect, 1, 1);
    cv->statusRect = *statusRect;
    cv->scrollBar = scrollBar;
    cv->activeAssistantIdx = -1;
    cv->uiState = SCIM_UI_READY;
    cv->lastAnimTick = TickCount();

    SetRect(&gwRect, 0, 0,
            (short)(cv->viewRect.right - cv->viewRect.left),
            (short)(cv->viewRect.bottom - cv->viewRect.top));
    if (NewGWorld(&cv->offscreen, 0, &gwRect, NULL, NULL, useTempMem) != noErr &&
        NewGWorld(&cv->offscreen, 0, &gwRect, NULL, NULL, 0) != noErr) {
        cv->offscreen = NULL;
    }

    SetRect(&gwRect, 0, 0,
            (short)(cv->sidebarViewRect.right - cv->sidebarViewRect.left),
            (short)(cv->sidebarViewRect.bottom - cv->sidebarViewRect.top));
    if (NewGWorld(&cv->sidebarOffscreen, 0, &gwRect, NULL, NULL, useTempMem) != noErr &&
        NewGWorld(&cv->sidebarOffscreen, 0, &gwRect, NULL, NULL, 0) != noErr) {
        cv->sidebarOffscreen = NULL;
    }

    SetRect(&gwRect, 0, 0,
            (short)(cv->statusRect.right - cv->statusRect.left),
            (short)(cv->statusRect.bottom - cv->statusRect.top));
    if (NewGWorld(&cv->statusOffscreen, 0, &gwRect, NULL, NULL, useTempMem) != noErr &&
        NewGWorld(&cv->statusOffscreen, 0, &gwRect, NULL, NULL, 0) != noErr) {
        cv->statusOffscreen = NULL;
    }
}

void ChatView_Dispose(ChatView *cv)
{
    if (cv->offscreen) {
        DisposeGWorld(cv->offscreen);
        cv->offscreen = NULL;
    }
    if (cv->sidebarOffscreen) {
        DisposeGWorld(cv->sidebarOffscreen);
        cv->sidebarOffscreen = NULL;
    }
    if (cv->statusOffscreen) {
        DisposeGWorld(cv->statusOffscreen);
        cv->statusOffscreen = NULL;
    }
}

void ChatView_ClearNoDraw(ChatView *cv)
{
    cv->bubbleCount = 0;
    cv->activeAssistantIdx = -1;
    cv->activeIsVerify = false;
    cv->totalHeight = 0;
    cv->scrollY = 0;
}

short ChatView_AddBubbleNoDraw(ChatView *cv, ChatRole role, const char *text)
{
    ChatBubble *b;
    size_t len;

    if (cv->bubbleCount >= CHAT_MAX_BUBBLES) {
        memmove(&cv->bubbles[0], &cv->bubbles[1],
                sizeof(ChatBubble) * (CHAT_MAX_BUBBLES - 1));
        cv->bubbleCount = CHAT_MAX_BUBBLES - 1;
        if (cv->activeAssistantIdx > 0) cv->activeAssistantIdx--;
        else if (cv->activeAssistantIdx == 0) cv->activeAssistantIdx = -1;
    }

    b = &cv->bubbles[cv->bubbleCount++];
    memset(b, 0, sizeof(*b));
    b->role = role;
    len = text ? strlen(text) : 0;
    if (len >= CHAT_MAX_TEXT) len = CHAT_MAX_TEXT - 1;
    if (len > 0) memcpy(b->text, text, len);
    b->text[len] = '\0';
    b->textLen = (short)len;
    b->layoutDirty = true;
    return (short)(cv->bubbleCount - 1);
}

void ChatView_FinishBatch(ChatView *cv)
{
    ReflowAll(cv);
    ChatView_ScrollToBottom(cv);
}

void ChatView_Clear(ChatView *cv)
{
    ChatView_ClearNoDraw(cv);
    SyncScrollBar(cv);
    ChatView_Draw(cv);
}

short ChatView_AddBubble(ChatView *cv, ChatRole role, const char *text)
{
    ChatBubble *b;
    size_t len;

    if (cv->bubbleCount >= CHAT_MAX_BUBBLES) {
        memmove(&cv->bubbles[0], &cv->bubbles[1],
                sizeof(ChatBubble) * (CHAT_MAX_BUBBLES - 1));
        cv->bubbleCount = CHAT_MAX_BUBBLES - 1;
        if (cv->activeAssistantIdx > 0) cv->activeAssistantIdx--;
        else if (cv->activeAssistantIdx == 0) cv->activeAssistantIdx = -1;
    }

    b = &cv->bubbles[cv->bubbleCount++];
    memset(b, 0, sizeof(*b));
    b->role = role;
    len = text ? strlen(text) : 0;
    if (len >= CHAT_MAX_TEXT) len = CHAT_MAX_TEXT - 1;
    if (len > 0) memcpy(b->text, text, len);
    b->text[len] = '\0';
    b->textLen = (short)len;
    b->layoutDirty = true;

    ReflowAll(cv);
    ChatView_ScrollToBottom(cv);
    return (short)(cv->bubbleCount - 1);
}

void ChatView_BeginAssistant(ChatView *cv)
{
    cv->activeIsVerify = false;
    cv->activeAssistantIdx = ChatView_AddBubble(cv, CHAT_ROLE_ASSISTANT, "");
}

void ChatView_BeginVerify(ChatView *cv)
{
    short idx = ChatView_AddBubble(cv, CHAT_ROLE_VERIFY, "");
    cv->activeAssistantIdx = idx;
    cv->activeIsVerify = true;
}

void ChatView_AppendAssistant(ChatView *cv, const char *text, short len)
{
    ChatBubble *b;
    short room;

    if (cv->activeAssistantIdx < 0 || cv->activeAssistantIdx >= cv->bubbleCount) {
        ChatView_BeginAssistant(cv);
    }
    b = &cv->bubbles[cv->activeAssistantIdx];
    room = (short)(CHAT_MAX_TEXT - 1 - b->textLen);
    if (len > room) len = room;
    if (len <= 0) return;

    memcpy(b->text + b->textLen, text, (size_t)len);
    b->textLen = (short)(b->textLen + len);
    b->text[b->textLen] = '\0';
    b->layoutDirty = true;

    ReflowAll(cv);
    ChatView_ScrollToBottom(cv);
}

void ChatView_EndAssistant(ChatView *cv, Boolean ok, const char *errMsg)
{
    if (cv->activeAssistantIdx >= 0 && cv->activeAssistantIdx < cv->bubbleCount) {
        ChatBubble *b = &cv->bubbles[cv->activeAssistantIdx];
        if (b->textLen == 0) {
            /* Drop empty assistant placeholder */
            cv->bubbleCount--;
        }
    }
    cv->activeAssistantIdx = -1;
    cv->activeIsVerify = false;

    if (!ok && errMsg && errMsg[0]) {
        ChatView_AddBubble(cv, CHAT_ROLE_ERROR, errMsg);
    } else {
        ReflowAll(cv);
        ChatView_ScrollToBottom(cv);
    }
}

void ChatView_SetState(ChatView *cv, ScimitarUIState st, uint32_t metric, const char *statusMsg)
{
    ScimitarUIState prevState = cv->uiState;
    Boolean wasPending = ShowPendingBubble(cv);

    cv->uiState = st;
    cv->uiMetric = metric;
    if (statusMsg) {
        strncpy(cv->statusText, statusMsg, sizeof(cv->statusText) - 1);
        cv->statusText[sizeof(cv->statusText) - 1] = '\0';
    }
    if (wasPending != ShowPendingBubble(cv) || prevState != st) {
        ReflowAll(cv);
        ChatView_ScrollToBottom(cv);
    }
    ChatView_DrawStatus(cv);
}

void ChatView_SetContext(ChatView *cv, uint32_t used, uint32_t total, uint8_t compactPct)
{
    cv->ctxUsed = used;
    cv->ctxTotal = total;
    cv->ctxCompactPct = compactPct;
    ChatView_DrawStatus(cv);
}

void ChatView_SetSidebar(ChatView *cv, const ChatSidebarItem *items, short count,
                         short activeIdx, short archiveCount)
{
    short i;
    if (count < 0) count = 0;
    if (count > CHAT_SIDEBAR_MAX) count = CHAT_SIDEBAR_MAX;
    cv->sidebarCount = count;
    cv->sidebarActive = activeIdx;
    cv->sidebarArchiveCount = (archiveCount > 0) ? archiveCount : 0;
    for (i = 0; i < count; i++) {
        cv->sidebarItems[i] = items[i];
    }
    ChatView_DrawSidebar(cv);
}

void ChatView_TickAnim(ChatView *cv)
{
    uint32_t now = TickCount();
    uint32_t interval = (cv->uiState == SCIM_UI_READY || cv->uiState == SCIM_UI_ERROR) ? 18 : 6;

    if (now - cv->lastAnimTick < interval) return;
    cv->lastAnimTick = now;
    cv->animFrame++;

    ChatView_DrawStatus(cv);

    /* Redraw chat pane when an in-chat animation (pending bubble or live stream caret) is visible */
    if (ShowPendingBubble(cv) || cv->uiState == SCIM_UI_STREAMING) {
        ChatView_Draw(cv);
    }
    if (cv->uiState == SCIM_UI_NAMING) {
        ChatView_DrawSidebar(cv);
    }
}

void ChatView_DrawSidebar(ChatView *cv)
{
    short w = (short)(cv->sidebarViewRect.right - cv->sidebarViewRect.left);
    short h = (short)(cv->sidebarViewRect.bottom - cv->sidebarViewRect.top);
    CGrafPtr savePort;
    GDHandle saveDev;

    if (!cv->window) return;
    GetGWorld(&savePort, &saveDev);

    if (cv->sidebarOffscreen) {
        PixMapHandle pm = GetGWorldPixMap(cv->sidebarOffscreen);
        Rect srcRect;
        SetRect(&srcRect, 0, 0, w, h);

        if (LockPixels(pm)) {
            SetGWorld(cv->sidebarOffscreen, NULL);
            RenderSidebarContents(cv, w, h);

            SetGWorld((CGrafPtr)cv->window, saveDev);
            ResetColors();
            CopyBits((BitMap *)*pm,
                     &cv->window->portBits,
                     &srcRect, &cv->sidebarViewRect, srcCopy, NULL);
            UnlockPixels(pm);
        }
    } else {
        SetGWorld((CGrafPtr)cv->window, saveDev);
        RenderSidebarContents(cv, w, h);
    }

    SetGWorld((CGrafPtr)cv->window, saveDev);
    ResetColors();
    FrameRect(&cv->sidebarFrameRect);

    SetGWorld(savePort, saveDev);
}

ChatSidebarHit ChatView_SidebarHitTest(const ChatView *cv, Point localPt, short *chatIdxOut)
{
    short relX, relY, w, h, fTop, idx;
    if (chatIdxOut) *chatIdxOut = -1;
    if (!PtInRect(localPt, &cv->sidebarViewRect)) return CHAT_SIDEBAR_HIT_NONE;

    w = (short)(cv->sidebarViewRect.right - cv->sidebarViewRect.left);
    h = (short)(cv->sidebarViewRect.bottom - cv->sidebarViewRect.top);
    relX = (short)(localPt.h - cv->sidebarViewRect.left);
    relY = (short)(localPt.v - cv->sidebarViewRect.top);
    fTop = (short)(h - kSideFooterH);

    /* "+ New" pill button in header */
    if (relY >= 2 && relY <= 22 && relX >= w - 54 && relX <= w - 2) {
        return CHAT_SIDEBAR_HIT_NEW;
    }

    /* Footer buttons: [Archive] and [Archived (N)] */
    if (relY >= fTop) {
        if (relX >= 2 && relX <= 56) {
            return CHAT_SIDEBAR_HIT_ARCHIVE;
        }
        if (relX >= 57 && relX <= w - 2) {
            return CHAT_SIDEBAR_HIT_BROWSE_ARCHIVE;
        }
        return CHAT_SIDEBAR_HIT_NONE;
    }

    if (relY < kSideHeaderH + 1) return CHAT_SIDEBAR_HIT_NONE;
    idx = (short)((relY - (kSideHeaderH + 1)) / kSideRowH);
    if (idx >= 0 && idx < cv->sidebarCount) {
        if (chatIdxOut) *chatIdxOut = idx;
        return CHAT_SIDEBAR_HIT_CHAT;
    }
    return CHAT_SIDEBAR_HIT_NONE;
}

void ChatView_Draw(ChatView *cv)
{
    short w = (short)(cv->viewRect.right - cv->viewRect.left);
    short h = (short)(cv->viewRect.bottom - cv->viewRect.top);
    CGrafPtr savePort;
    GDHandle saveDev;

    if (!cv->window) return;
    GetGWorld(&savePort, &saveDev);

    if (cv->offscreen) {
        PixMapHandle pm = GetGWorldPixMap(cv->offscreen);
        Rect srcRect;
        SetRect(&srcRect, 0, 0, w, h);

        if (LockPixels(pm)) {
            SetGWorld(cv->offscreen, NULL);
            RenderChatContents(cv, w, h);

            SetGWorld((CGrafPtr)cv->window, saveDev);
            ResetColors();
            CopyBits((BitMap *)*pm,
                     &cv->window->portBits,
                     &srcRect, &cv->viewRect, srcCopy, NULL);
            UnlockPixels(pm);
        }
    } else {
        /* Fallback direct draw */
        SetGWorld((CGrafPtr)cv->window, saveDev);
        RenderChatContents(cv, w, h);
    }

    /* Crisp frame around chat viewport */
    SetGWorld((CGrafPtr)cv->window, saveDev);
    ResetColors();
    FrameRect(&cv->frameRect);

    SetGWorld(savePort, saveDev);
}

void ChatView_DrawStatus(ChatView *cv)
{
    short w = (short)(cv->statusRect.right - cv->statusRect.left);
    short h = (short)(cv->statusRect.bottom - cv->statusRect.top);
    CGrafPtr savePort;
    GDHandle saveDev;

    if (!cv->window) return;
    GetGWorld(&savePort, &saveDev);

    if (cv->statusOffscreen) {
        PixMapHandle pm = GetGWorldPixMap(cv->statusOffscreen);
        Rect srcRect;
        SetRect(&srcRect, 0, 0, w, h);

        if (LockPixels(pm)) {
            SetGWorld(cv->statusOffscreen, NULL);
            RenderStatusContents(cv, w, h);

            SetGWorld((CGrafPtr)cv->window, saveDev);
            ResetColors();
            CopyBits((BitMap *)*pm,
                     &cv->window->portBits,
                     &srcRect, &cv->statusRect, srcCopy, NULL);
            UnlockPixels(pm);
        }
    } else {
        SetGWorld((CGrafPtr)cv->window, saveDev);
        RenderStatusContents(cv, w, h);
    }

    SetGWorld(savePort, saveDev);
}

void ChatView_ScrollTo(ChatView *cv, int32_t newY)
{
    int32_t maxY = MaxScrollY(cv);
    if (newY < 0) newY = 0;
    if (newY > maxY) newY = maxY;
    cv->scrollY = newY;
    SyncScrollBar(cv);
    ChatView_Draw(cv);
}

void ChatView_ScrollBy(ChatView *cv, int32_t deltaY)
{
    ChatView_ScrollTo(cv, cv->scrollY + deltaY);
}

void ChatView_ScrollToBottom(ChatView *cv)
{
    ChatView_ScrollTo(cv, MaxScrollY(cv));
}

void ChatView_HandleScrollThumb(ChatView *cv)
{
    if (!cv->scrollBar) return;
    ChatView_ScrollTo(cv, (int32_t)GetControlValue(cv->scrollBar) * kScrollUnit);
}

void ChatView_HandleScrollPart(ChatView *cv, short part)
{
    int32_t page = (int32_t)(cv->viewRect.bottom - cv->viewRect.top) - 24;
    if (page < 28) page = 28;
    switch (part) {
    case inUpButton:   ChatView_ScrollBy(cv, -kLineHeight * 2); break;
    case inDownButton: ChatView_ScrollBy(cv,  kLineHeight * 2); break;
    case inPageUp:     ChatView_ScrollBy(cv, -page);            break;
    case inPageDown:   ChatView_ScrollBy(cv,  page);            break;
    default: break;
    }
}

Boolean ChatView_CopyLastReply(const ChatView *cv)
{
    short i;
    for (i = (short)(cv->bubbleCount - 1); i >= 0; i--) {
        if ((cv->bubbles[i].role == CHAT_ROLE_ASSISTANT ||
             cv->bubbles[i].role == CHAT_ROLE_VERIFY) && cv->bubbles[i].textLen > 0) {
            ZeroScrap();
            PutScrap(cv->bubbles[i].textLen, 'TEXT', (Ptr)cv->bubbles[i].text);
            return true;
        }
    }
    return false;
}
