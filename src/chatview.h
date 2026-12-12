#ifndef SCIMITAR_CHATVIEW_H
#define SCIMITAR_CHATVIEW_H

#include <Types.h>
#include <Quickdraw.h>
#include <Windows.h>
#include <stdint.h>

#include "mactcp.h"

typedef enum {
    CHAT_ROLE_SYSTEM = 0,
    CHAT_ROLE_USER,
    CHAT_ROLE_ASSISTANT,
    CHAT_ROLE_TOOL,
    CHAT_ROLE_ERROR,
    CHAT_ROLE_VERIFY   /* appended last: keeps serialized 0..4 bubbleRole values stable */
} ChatRole;

/* Evidence tag kinds detected at the start of a paragraph in assistant/verify bubbles */
enum {
    CHAT_TAG_NONE = 0,
    CHAT_TAG_FACT,
    CHAT_TAG_STEP,
    CHAT_TAG_ASSUMPTION,
    CHAT_TAG_CHECK
};

#define CHAT_MAX_BUBBLES     28
#define CHAT_MAX_TEXT        2048
#define CHAT_MAX_LINES       64
#define CHAT_SIDEBAR_MAX     8
#define CHAT_TITLE_MAX       72

typedef enum {
    CHAT_SIDEBAR_HIT_NONE = 0,
    CHAT_SIDEBAR_HIT_CHAT,
    CHAT_SIDEBAR_HIT_NEW,
    CHAT_SIDEBAR_HIT_ARCHIVE,
    CHAT_SIDEBAR_HIT_BROWSE_ARCHIVE
} ChatSidebarHit;

typedef struct {
    char    title[CHAT_TITLE_MAX];
    Boolean isNaming;
} ChatSidebarItem;

typedef struct {
    short offset;
    short len;
    short widthPx;        /* text width only (excludes the tag accent inset) */
    uint8_t tagPrefixLen; /* chars from offset through "]" when isTagStart */
    uint8_t tagKind;      /* CHAT_TAG_* for the paragraph this line belongs to */
    uint8_t isTagStart;   /* 1 when the line begins with the [TAG] prefix */
} ChatLine;

typedef struct {
    ChatRole role;
    char     text[CHAT_MAX_TEXT];
    short    textLen;
    ChatLine lines[CHAT_MAX_LINES];
    short    lineCount;
    short    bubbleW;
    short    bubbleH;
    short    topY;      /* Y offset in virtual document */
    Boolean  layoutDirty;
} ChatBubble;

typedef struct {
    WindowPtr       window;
    Rect            frameRect;
    Rect            viewRect;
    Rect            sidebarFrameRect;
    Rect            sidebarViewRect;
    Rect            statusRect;
    ControlHandle   scrollBar;

    GWorldPtr       offscreen;
    GWorldPtr       sidebarOffscreen;
    GWorldPtr       statusOffscreen;

    short           bubbleCount;
    short           activeAssistantIdx; /* -1 when none streaming */
    Boolean         activeIsVerify;     /* active streaming bubble is a /check verification */
    int32_t         totalHeight;
    int32_t         scrollY;

    ScimitarUIState uiState;
    uint32_t        uiMetric;
    char            statusText[160];
    uint16_t        animFrame;
    uint32_t        lastAnimTick;

    uint32_t        ctxUsed;
    uint32_t        ctxTotal;
    uint8_t         ctxCompactPct;

    ChatSidebarItem sidebarItems[CHAT_SIDEBAR_MAX];
    short           sidebarCount;
    short           sidebarActive;
    short           sidebarArchiveCount;

    ChatBubble      bubbles[CHAT_MAX_BUBBLES];
} ChatView;

void    ChatView_Init(ChatView *cv, WindowPtr win, const Rect *frameRect,
                      const Rect *sidebarRect, const Rect *statusRect,
                      ControlHandle scrollBar);
void    ChatView_Dispose(ChatView *cv);
void    ChatView_Clear(ChatView *cv);
void    ChatView_ClearNoDraw(ChatView *cv);
short   ChatView_AddBubbleNoDraw(ChatView *cv, ChatRole role, const char *text);
void    ChatView_FinishBatch(ChatView *cv);

short   ChatView_AddBubble(ChatView *cv, ChatRole role, const char *text);
void    ChatView_BeginAssistant(ChatView *cv);
void    ChatView_BeginVerify(ChatView *cv);
void    ChatView_AppendAssistant(ChatView *cv, const char *text, short len);
void    ChatView_EndAssistant(ChatView *cv, Boolean ok, const char *errMsg);

void    ChatView_SetState(ChatView *cv, ScimitarUIState st, uint32_t metric, const char *statusMsg);
void    ChatView_SetContext(ChatView *cv, uint32_t used, uint32_t total, uint8_t compactPct);
void           ChatView_SetSidebar(ChatView *cv, const ChatSidebarItem *items, short count,
                                   short activeIdx, short archiveCount);
void           ChatView_TickAnim(ChatView *cv);

void           ChatView_Draw(ChatView *cv);
void           ChatView_DrawSidebar(ChatView *cv);
void           ChatView_DrawStatus(ChatView *cv);
ChatSidebarHit ChatView_SidebarHitTest(const ChatView *cv, Point localPt, short *chatIdxOut);

void    ChatView_ScrollTo(ChatView *cv, int32_t newY);
void    ChatView_ScrollBy(ChatView *cv, int32_t deltaY);
void    ChatView_ScrollToBottom(ChatView *cv);
void    ChatView_HandleScrollThumb(ChatView *cv);
void    ChatView_HandleScrollPart(ChatView *cv, short part);

/* Copy last assistant reply (or last bubble) to classic Mac clipboard */
Boolean ChatView_CopyLastReply(const ChatView *cv);

#endif /* SCIMITAR_CHATVIEW_H */
