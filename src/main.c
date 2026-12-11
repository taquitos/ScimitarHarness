/*
 * ScimitarHarness - Classic 68k Macintosh AI chat harness.
 * Color QuickDraw chat bubbles (user right, assistant left) + live animated
 * states (Ready, Connecting, Working, Thinking, Streaming, Error) over native
 * MacTCP (.IPP) OpenAI-compatible SSE streaming.
 */
#include <Types.h>
#include <Quickdraw.h>
#include <Fonts.h>
#include <Windows.h>
#include <Menus.h>
#include <Events.h>
#include <Dialogs.h>
#include <TextEdit.h>
#include <Memory.h>
#include <ToolUtils.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "prefs.h"
#include "mactcp.h"
#include "chatview.h"

/* Resource IDs */
#define rMenuBar        128
#define rWindow         128
#define rAboutAlert     128
#define rSettingsDialog 129
#define rSystemDialog   130
#define rHarnessDialog  131

/* Menu IDs & items */
#define mApple          128
#define iAbout          1

#define mFile           129
#define iClear          1
#define iCompact        2
#define iSettings       4
#define iSystemPrompt   5
#define iHarnessPrompt  6
#define iQuit           8

#define mEdit           130
#define iCut            1
#define iCopy           2
#define iPaste          3
#define iSelectAll      5

/* Settings dialog item numbers */
#define kDlgOK          1
#define kDlgCancel      2
#define kDlgHost        4
#define kDlgPort        6
#define kDlgPath        8
#define kDlgModel       10
#define kDlgApiKey      12
#define kDlgReasoning   14
#define kDlgMaxTokens   16
#define kDlgCtxWindow   18
#define kDlgCompactPct  20

/* System / Harness Prompt dialog item numbers */
#define kSysPromptEdit  4

/* Classic Mac font & control IDs */
#define kFontSystem     0
#define kFontGeneva     3
#define kPushButProc    0
#define kScrollBarProc  16

/* Window content layout (608 x 314) */
static const Rect kLogFrame    = {   8,   8, 240, 584 };
static const Rect kScrollRect  = {   8, 584, 240, 600 };
static const Rect kInputFrame  = { 248,   8, 290, 502 };
static const Rect kInputView   = { 252,  12, 286, 498 };
static const Rect kButtonRect  = { 253, 512, 285, 600 };
static const Rect kStatusRect  = { 295,   8, 312, 600 };

static WindowPtr      gWindow    = NULL;
static TEHandle       gInputTE   = NULL;
static ControlHandle  gScrollBar = NULL;
static ControlHandle  gSendBtn   = NULL;
static Boolean        gDone      = false;

static ScimitarClient gClient;
static ChatView       gChatView;

static void CToP(const char *src, Str255 dst)
{
    size_t n = strlen(src);
    if (n > 255) n = 255;
    dst[0] = (unsigned char)n;
    memcpy(dst + 1, src, n);
}

static void PToC(ConstStr255Param src, char *dst, short dstSize)
{
    short n = src[0];
    if (n >= dstSize) n = dstSize - 1;
    memcpy(dst, src + 1, (size_t)n);
    dst[n] = '\0';
}

static void FormatTokBadge(uint32_t n, char *out, size_t cap)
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
    } else {
        snprintf(out, cap, "%luk", (unsigned long)((n + 500u) / 1000u));
    }
}

static void SyncContextMeter(void)
{
    uint32_t used = 0, total = 0;
    Scimitar_GetContextStats(&gClient, &used, &total, NULL, NULL);
    ChatView_SetContext(&gChatView, used, total, gClient.prefs.autoCompactPct);
}

static void FormatReadyStatus(char *buf, size_t cap)
{
    char shortModel[32];
    Prefs_ShortModelName(gClient.prefs.model, shortModel, (short)sizeof(shortModel));
    snprintf(buf, cap, "Ready  |  %s  (Cmd-, Settings)", shortModel);
}

static void DrawDefaultButtonOutline(Boolean active)
{
    Rect r = kButtonRect;
    GrafPtr savePort;

    if (!gWindow) return;
    GetPort(&savePort);
    SetPort(gWindow);
    InsetRect(&r, -4, -4);
    PenSize(3, 3);
    PenPat(active ? &qd.black : &qd.white);
    FrameRoundRect(&r, 16, 16);
    PenNormal();
    SetPort(savePort);
}

static void UpdateSendButton(Boolean busy)
{
    if (!gSendBtn) return;
    SetControlTitle(gSendBtn, busy ? "\pStop" : "\pSend");
    DrawDefaultButtonOutline(!busy);
}

static pascal void ScrollActionProc(ControlHandle ctl, short part)
{
    (void)ctl;
    ChatView_HandleScrollPart(&gChatView, part);
}

/* Callbacks from ScimitarClient */
static void OnStateChange(ScimitarUIState st, uint32_t metric, void *ctx)
{
    char buf[160];
    char shortModel[32];
    (void)ctx;

    Prefs_ShortModelName(gClient.prefs.model, shortModel, (short)sizeof(shortModel));
    SyncContextMeter();

    switch (st) {
    case SCIM_UI_READY:
        FormatReadyStatus(buf, sizeof(buf));
        ChatView_SetState(&gChatView, SCIM_UI_READY, metric, buf);
        UpdateSendButton(false);
        break;
    case SCIM_UI_CONNECTING:
        snprintf(buf, sizeof(buf), "Connecting to %s...", shortModel);
        ChatView_SetState(&gChatView, SCIM_UI_CONNECTING, metric, buf);
        UpdateSendButton(true);
        break;
    case SCIM_UI_WORKING:
        snprintf(buf, sizeof(buf), "Working -- %s...", shortModel);
        ChatView_SetState(&gChatView, SCIM_UI_WORKING, metric, buf);
        break;
    case SCIM_UI_THINKING:
        snprintf(buf, sizeof(buf), "Thinking... (%lu chars)",
                 (unsigned long)metric);
        ChatView_SetState(&gChatView, SCIM_UI_THINKING, metric, buf);
        break;
    case SCIM_UI_STREAMING:
        snprintf(buf, sizeof(buf), "Streaming %s... (%lu chars)",
                 shortModel, (unsigned long)metric);
        ChatView_SetState(&gChatView, SCIM_UI_STREAMING, metric, buf);
        break;
    case SCIM_UI_COMPACTING:
        if (metric > 0) {
            snprintf(buf, sizeof(buf), "Compacting context... (%lu)",
                     (unsigned long)metric);
        } else {
            snprintf(buf, sizeof(buf), "Compacting context...");
        }
        ChatView_SetState(&gChatView, SCIM_UI_COMPACTING, metric, buf);
        UpdateSendButton(true);
        break;
    case SCIM_UI_ERROR:
        /* Final error message is set in OnDone / OnCompacted */
        break;
    }
}

static void OnToken(const char *text, short len, void *ctx)
{
    (void)ctx;
    ChatView_AppendAssistant(&gChatView, text, len);
    SyncContextMeter();
}

static void OnDone(Boolean ok, const char *errMsg, void *ctx)
{
    char buf[160];
    (void)ctx;

    ChatView_EndAssistant(&gChatView, ok, errMsg);
    SyncContextMeter();
    if (!ok && errMsg && errMsg[0]) {
        ChatView_SetState(&gChatView, SCIM_UI_ERROR, 0, errMsg);
    } else {
        FormatReadyStatus(buf, sizeof(buf));
        ChatView_SetState(&gChatView, SCIM_UI_READY, gClient.streamChars, buf);
    }
    UpdateSendButton(false);
}

static void OnCompacted(uint32_t beforeTokens, uint32_t afterTokens,
                        Boolean ok, const char *errMsg,
                        Boolean autoTriggered, void *ctx)
{
    char bStr[16], aStr[16], msg[160];
    (void)ctx;

    /* Drop any empty pending assistant placeholder so the compaction pill sits above the next reply */
    if (gChatView.activeAssistantIdx >= 0 &&
        gChatView.activeAssistantIdx < gChatView.bubbleCount &&
        gChatView.bubbles[gChatView.activeAssistantIdx].textLen == 0) {
        ChatView_EndAssistant(&gChatView, true, NULL);
    }

    SyncContextMeter();
    if (ok) {
        FormatTokBadge(beforeTokens, bStr, sizeof(bStr));
        FormatTokBadge(afterTokens, aStr, sizeof(aStr));
        snprintf(msg, sizeof(msg), "%s: %s -> %s tok (harness refreshed)",
                 autoTriggered ? "Auto-compacted context" : "Compacted context",
                 bStr, aStr);
        ChatView_AddBubble(&gChatView, CHAT_ROLE_SYSTEM, msg);
    } else if (errMsg && errMsg[0]) {
        ChatView_AddBubble(&gChatView, CHAT_ROLE_ERROR, errMsg);
        ChatView_SetState(&gChatView, SCIM_UI_ERROR, 0, errMsg);
    }

    if (gClient.state == SCIM_IDLE) {
        if (ok) {
            FormatReadyStatus(msg, sizeof(msg));
            ChatView_SetState(&gChatView, SCIM_UI_READY, afterTokens, msg);
        }
        UpdateSendButton(false);
    }
}

static void ClearChat(void)
{
    char buf[160];
    if (gClient.state != SCIM_IDLE) {
        Scimitar_Abort(&gClient);
    }
    Scimitar_ClearHistory(&gClient);
    ChatView_Clear(&gChatView);
    ChatView_AddBubble(&gChatView, CHAT_ROLE_SYSTEM,
                       "ScimitarHarness ready. Type a message below and press Return.");
    SyncContextMeter();
    FormatReadyStatus(buf, sizeof(buf));
    ChatView_SetState(&gChatView, SCIM_UI_READY, 0, buf);
    UpdateSendButton(false);
}

static void CompactChatNow(void)
{
    char errBuf[128];
    if (gClient.state != SCIM_IDLE) {
        SysBeep(10);
        return;
    }
    errBuf[0] = '\0';
    if (!Scimitar_StartCompact(&gClient, errBuf, sizeof(errBuf))) {
        ChatView_AddBubble(&gChatView, CHAT_ROLE_SYSTEM, errBuf);
        return;
    }
    UpdateSendButton(true);
}

static void SendPrompt(void)
{
    char prompt[SCIM_MAX_MSG_LEN];
    char errBuf[160];
    long len;
    Handle hText;
    short start, end;
    GrafPtr savePort;

    if (gClient.state != SCIM_IDLE) {
        Scimitar_Abort(&gClient);
        return;
    }

    len = (*gInputTE)->teLength;
    if (len <= 0) return;
    if (len >= (long)sizeof(prompt)) len = (long)sizeof(prompt) - 1;

    hText = (*gInputTE)->hText;
    HLock(hText);
    memcpy(prompt, *hText, (size_t)len);
    HUnlock(hText);
    prompt[len] = '\0';

    start = 0;
    while (start < len && (prompt[start] == ' ' || prompt[start] == '\r' ||
                           prompt[start] == '\n' || prompt[start] == '\t')) {
        start++;
    }
    end = (short)len;
    while (end > start && (prompt[end - 1] == ' ' || prompt[end - 1] == '\r' ||
                           prompt[end - 1] == '\n' || prompt[end - 1] == '\t')) {
        end--;
    }
    if (end <= start) return;
    prompt[end] = '\0';

    /* Clear input box */
    GetPort(&savePort);
    SetPort(gWindow);
    TESetSelect(0, (*gInputTE)->teLength, gInputTE);
    TEDelete(gInputTE);
    (*gInputTE)->destRect = kInputView;
    TECalText(gInputTE);
    SetPort(savePort);

    /* Right-aligned user bubble + placeholder left-side assistant bubble */
    ChatView_AddBubble(&gChatView, CHAT_ROLE_USER, prompt + start);
    ChatView_BeginAssistant(&gChatView);

    errBuf[0] = '\0';
    if (!Scimitar_StartChat(&gClient, prompt + start, errBuf, sizeof(errBuf))) {
        ChatView_EndAssistant(&gChatView, false, errBuf);
        ChatView_SetState(&gChatView, SCIM_UI_ERROR, 0, errBuf);
        return;
    }

    UpdateSendButton(true);
}

static void SetDlgText(DialogPtr dlg, short itemNo, const char *cstr)
{
    short iType;
    Handle hItem;
    Rect box;
    Str255 pstr;
    GetDialogItem(dlg, itemNo, &iType, &hItem, &box);
    CToP(cstr, pstr);
    SetDialogItemText(hItem, pstr);
}

static void GetDlgText(DialogPtr dlg, short itemNo, char *dst, short dstSize)
{
    short iType;
    Handle hItem;
    Rect box;
    Str255 pstr;
    GetDialogItem(dlg, itemNo, &iType, &hItem, &box);
    GetDialogItemText(hItem, pstr);
    PToC(pstr, dst, dstSize);
}

static void DoSettingsDialog(void)
{
    DialogPtr dlg;
    short itemHit = 0;
    char tmp[160];

    if (gClient.state != SCIM_IDLE) {
        SysBeep(10);
        return;
    }

    dlg = GetNewDialog(rSettingsDialog, NULL, (WindowPtr)-1);
    if (!dlg) return;

    SetDlgText(dlg, kDlgHost, gClient.prefs.host);
    snprintf(tmp, sizeof(tmp), "%u", (unsigned)gClient.prefs.port);
    SetDlgText(dlg, kDlgPort, tmp);
    SetDlgText(dlg, kDlgPath, gClient.prefs.path);
    SetDlgText(dlg, kDlgModel, gClient.prefs.model);
    SetDlgText(dlg, kDlgApiKey, gClient.prefs.apiKey);
    SetDlgText(dlg, kDlgReasoning, gClient.prefs.reasoningEffort);
    snprintf(tmp, sizeof(tmp), "%u", (unsigned)gClient.prefs.maxTokens);
    SetDlgText(dlg, kDlgMaxTokens, tmp);
    snprintf(tmp, sizeof(tmp), "%lu", (unsigned long)gClient.prefs.contextWindow);
    SetDlgText(dlg, kDlgCtxWindow, tmp);
    snprintf(tmp, sizeof(tmp), "%u", (unsigned)gClient.prefs.autoCompactPct);
    SetDlgText(dlg, kDlgCompactPct, tmp);

    SelectDialogItemText(dlg, kDlgHost, 0, 32767);

    do {
        ModalDialog(NULL, &itemHit);
    } while (itemHit != kDlgOK && itemHit != kDlgCancel);

    if (itemHit == kDlgOK) {
        ip_addr testIP;
        long val;

        GetDlgText(dlg, kDlgHost, tmp, sizeof(tmp));
        if (Scimitar_ParseIPv4(tmp, &testIP)) {
            strncpy(gClient.prefs.host, tmp, sizeof(gClient.prefs.host) - 1);
            gClient.prefs.host[sizeof(gClient.prefs.host) - 1] = '\0';
        }

        GetDlgText(dlg, kDlgPort, tmp, sizeof(tmp));
        val = strtol(tmp, NULL, 10);
        if (val > 0 && val <= 65535) gClient.prefs.port = (uint16_t)val;

        GetDlgText(dlg, kDlgPath, tmp, sizeof(tmp));
        if (tmp[0] == '/') {
            strncpy(gClient.prefs.path, tmp, sizeof(gClient.prefs.path) - 1);
            gClient.prefs.path[sizeof(gClient.prefs.path) - 1] = '\0';
        }

        GetDlgText(dlg, kDlgModel, tmp, sizeof(tmp));
        if (tmp[0]) {
            strncpy(gClient.prefs.model, tmp, sizeof(gClient.prefs.model) - 1);
            gClient.prefs.model[sizeof(gClient.prefs.model) - 1] = '\0';
        }

        GetDlgText(dlg, kDlgApiKey, tmp, sizeof(tmp));
        strncpy(gClient.prefs.apiKey, tmp, sizeof(gClient.prefs.apiKey) - 1);
        gClient.prefs.apiKey[sizeof(gClient.prefs.apiKey) - 1] = '\0';

        GetDlgText(dlg, kDlgReasoning, tmp, sizeof(tmp));
        strncpy(gClient.prefs.reasoningEffort, tmp, sizeof(gClient.prefs.reasoningEffort) - 1);
        gClient.prefs.reasoningEffort[sizeof(gClient.prefs.reasoningEffort) - 1] = '\0';

        GetDlgText(dlg, kDlgMaxTokens, tmp, sizeof(tmp));
        val = strtol(tmp, NULL, 10);
        if (val >= 16 && val <= 8192) gClient.prefs.maxTokens = (uint16_t)val;

        GetDlgText(dlg, kDlgCtxWindow, tmp, sizeof(tmp));
        val = strtol(tmp, NULL, 10);
        if (val >= 256 && val <= 2000000) gClient.prefs.contextWindow = (uint32_t)val;

        GetDlgText(dlg, kDlgCompactPct, tmp, sizeof(tmp));
        val = strtol(tmp, NULL, 10);
        if (val == 0 || (val >= 10 && val <= 95)) gClient.prefs.autoCompactPct = (uint8_t)val;

        Prefs_Save(&gClient.prefs);
        Scimitar_RefreshContextEstimate(&gClient);
        SyncContextMeter();
        FormatReadyStatus(tmp, sizeof(tmp));
        ChatView_SetState(&gChatView, SCIM_UI_READY, 0, tmp);
    }

    DisposeDialog(dlg);
}

static void DoSystemPromptDialog(void)
{
    DialogPtr dlg;
    short itemHit = 0;
    char tmp[PREFS_SYSTEM_MAX];

    if (gClient.state != SCIM_IDLE) {
        SysBeep(10);
        return;
    }

    dlg = GetNewDialog(rSystemDialog, NULL, (WindowPtr)-1);
    if (!dlg) return;

    SetDlgText(dlg, kSysPromptEdit, gClient.prefs.systemPrompt);
    SelectDialogItemText(dlg, kSysPromptEdit, 0, 32767);

    do {
        ModalDialog(NULL, &itemHit);
    } while (itemHit != kDlgOK && itemHit != kDlgCancel);

    if (itemHit == kDlgOK) {
        GetDlgText(dlg, kSysPromptEdit, tmp, sizeof(tmp));
        strncpy(gClient.prefs.systemPrompt, tmp, sizeof(gClient.prefs.systemPrompt) - 1);
        gClient.prefs.systemPrompt[sizeof(gClient.prefs.systemPrompt) - 1] = '\0';
        Prefs_Save(&gClient.prefs);
        Scimitar_RefreshContextEstimate(&gClient);
        SyncContextMeter();
    }

    DisposeDialog(dlg);
}

static void DoHarnessPromptDialog(void)
{
    DialogPtr dlg;
    short itemHit = 0;
    char tmp[PREFS_HARNESS_MAX];

    if (gClient.state != SCIM_IDLE) {
        SysBeep(10);
        return;
    }

    dlg = GetNewDialog(rHarnessDialog, NULL, (WindowPtr)-1);
    if (!dlg) return;

    SetDlgText(dlg, kSysPromptEdit, gClient.prefs.harnessPrompt);
    SelectDialogItemText(dlg, kSysPromptEdit, 0, 32767);

    do {
        ModalDialog(NULL, &itemHit);
    } while (itemHit != kDlgOK && itemHit != kDlgCancel);

    if (itemHit == kDlgOK) {
        GetDlgText(dlg, kSysPromptEdit, tmp, sizeof(tmp));
        strncpy(gClient.prefs.harnessPrompt, tmp, sizeof(gClient.prefs.harnessPrompt) - 1);
        gClient.prefs.harnessPrompt[sizeof(gClient.prefs.harnessPrompt) - 1] = '\0';
        Prefs_Save(&gClient.prefs);
        Scimitar_RefreshContextEstimate(&gClient);
        SyncContextMeter();
    }

    DisposeDialog(dlg);
}

static void DrawWindow(WindowPtr w)
{
    Rect r;

    SetPort(w);
    EraseRect(&w->portRect);

    ChatView_Draw(&gChatView);

    r = kInputFrame;
    FrameRect(&r);
    if (gInputTE) {
        r = kInputView;
        TEUpdate(&r, gInputTE);
    }

    DrawControls(w);
    DrawDefaultButtonOutline(gClient.state == SCIM_IDLE);
    ChatView_DrawStatus(&gChatView);
}

static void DoMenuCommand(long menuResult)
{
    short menuID = HiWord(menuResult);
    short item   = LoWord(menuResult);

    switch (menuID) {
    case mApple:
        if (item == iAbout) {
            Alert(rAboutAlert, NULL);
        }
        break;

    case mFile:
        switch (item) {
        case iClear:         ClearChat();             break;
        case iCompact:       CompactChatNow();        break;
        case iSettings:      DoSettingsDialog();      break;
        case iSystemPrompt:  DoSystemPromptDialog();  break;
        case iHarnessPrompt: DoHarnessPromptDialog(); break;
        case iQuit:          gDone = true;            break;
        }
        break;

    case mEdit:
        switch (item) {
        case iCut:
            TECut(gInputTE);
            break;
        case iCopy:
            if ((*gInputTE)->selStart != (*gInputTE)->selEnd) {
                TECopy(gInputTE);
            } else {
                ChatView_CopyLastReply(&gChatView);
            }
            break;
        case iPaste:
            TEPaste(gInputTE);
            break;
        case iSelectAll:
            TESetSelect(0, (*gInputTE)->teLength, gInputTE);
            break;
        }
        break;
    }

    HiliteMenu(0);
}

static void HandleContentClick(WindowPtr w, EventRecord *event)
{
    Point localPt;
    ControlHandle ctl;
    short part;
    Boolean extend = (event->modifiers & shiftKey) != 0;

    SetPort(w);
    localPt = event->where;
    GlobalToLocal(&localPt);

    part = FindControl(localPt, w, &ctl);
    if (part != 0 && ctl != NULL) {
        if (ctl == gSendBtn) {
            if (TrackControl(ctl, localPt, NULL) != 0) {
                SendPrompt();
            }
        } else if (ctl == gScrollBar) {
            if (part == inThumb) {
                if (TrackControl(ctl, localPt, NULL) != 0) {
                    ChatView_HandleScrollThumb(&gChatView);
                }
            } else {
                ControlActionUPP upp = NewControlActionUPP(ScrollActionProc);
                TrackControl(ctl, localPt, upp);
            }
        }
        return;
    }

    if (PtInRect(localPt, &kInputFrame)) {
        TEClick(localPt, extend, gInputTE);
    }
}

static void HandleKey(EventRecord *event)
{
    char ch = (char)(event->message & charCodeMask);
    GrafPtr savePort;

    if (event->modifiers & cmdKey) {
        if (ch == '.') {
            if (gClient.state != SCIM_IDLE) {
                Scimitar_Abort(&gClient);
            }
            return;
        }
        DoMenuCommand(MenuKey(ch));
        return;
    }

    if (ch == '\r' || ch == 0x03) {
        if (gClient.state == SCIM_IDLE) {
            SendPrompt();
        }
        return;
    }

    GetPort(&savePort);
    SetPort(gWindow);
    TEKey(ch, gInputTE);
    TESelView(gInputTE);
    SetPort(savePort);
}

static void DoEvent(EventRecord *event)
{
    WindowPtr w;
    short part;

    switch (event->what) {
    case mouseDown:
        part = FindWindow(event->where, &w);
        switch (part) {
        case inMenuBar:
            DoMenuCommand(MenuSelect(event->where));
            break;
        case inSysWindow:
            SystemClick(event, w);
            break;
        case inContent:
            if (w != FrontWindow()) {
                SelectWindow(w);
            } else {
                HandleContentClick(w, event);
            }
            break;
        case inGoAway:
            if (TrackGoAway(w, event->where)) {
                gDone = true;
            }
            break;
        case inDrag:
            DragWindow(w, event->where, &qd.screenBits.bounds);
            break;
        }
        break;

    case keyDown:
    case autoKey:
        HandleKey(event);
        break;

    case updateEvt:
        w = (WindowPtr)event->message;
        BeginUpdate(w);
        DrawWindow(w);
        EndUpdate(w);
        break;

    case activateEvt:
        w = (WindowPtr)event->message;
        if (w == gWindow && gInputTE) {
            if (event->modifiers & activeFlag) {
                TEActivate(gInputTE);
            } else {
                TEDeactivate(gInputTE);
            }
        }
        break;
    }
}

int main(void)
{
    EventRecord event;
    Handle menuBar;
    Rect rView, rDest;
    ScimitarPrefs prefs;
    Boolean loadedPrefs;
    char statusBuf[160];

    MaxApplZone();
    MoreMasters();
    MoreMasters();

    InitGraf(&qd.thePort);
    InitFonts();
    InitWindows();
    InitMenus();
    TEInit();
    InitDialogs(NULL);
    InitCursor();

    menuBar = GetNewMBar(rMenuBar);
    if (menuBar != NULL) {
        SetMenuBar(menuBar);
        DrawMenuBar();
    }

    FlushEvents(everyEvent, 0);

    /* Color QuickDraw window for chat bubbles and animated indicators */
    gWindow = GetNewCWindow(rWindow, NULL, (WindowPtr)-1);
    if (!gWindow) return 1;
    SetPort(gWindow);

    /* Input TextEdit (Geneva 10pt) */
    TextFont(kFontGeneva);
    TextSize(10);
    rView = kInputView;
    rDest = kInputView;
    gInputTE = TENew(&rDest, &rView);
    if (gInputTE) {
        (*gInputTE)->crOnly = 0;
        TEAutoView(true, gInputTE);
        TEActivate(gInputTE);
    }

    /* Scrollbar and Send/Stop button */
    TextFont(kFontSystem);
    TextSize(12);
    gScrollBar = NewControl(gWindow, &kScrollRect, "\p", true, 0, 0, 0, kScrollBarProc, 0);
    gSendBtn   = NewControl(gWindow, &kButtonRect, "\pSend", true, 0, 0, 1, kPushButProc, 0);

    ChatView_Init(&gChatView, gWindow, &kLogFrame, &kStatusRect, gScrollBar);

    loadedPrefs = Prefs_Load(&prefs);
    Scimitar_Init(&gClient, &prefs, OnStateChange, OnToken, OnDone, OnCompacted, NULL);

    if (loadedPrefs) {
        ChatView_AddBubble(&gChatView, CHAT_ROLE_SYSTEM,
                           "ScimitarHarness ready. Type a message below and press Return.");
    } else {
        ChatView_AddBubble(&gChatView, CHAT_ROLE_SYSTEM,
                           "Welcome to ScimitarHarness! Open File -> Settings... (Cmd-,) to configure.");
    }

    SyncContextMeter();
    FormatReadyStatus(statusBuf, sizeof(statusBuf));
    ChatView_SetState(&gChatView, SCIM_UI_READY, 0, statusBuf);
    DrawWindow(gWindow);

    while (!gDone) {
        unsigned long sleepTicks = (gClient.state != SCIM_IDLE) ? 2 : 6;
        if (WaitNextEvent(everyEvent, &event, sleepTicks, NULL)) {
            DoEvent(&event);
        }
        Scimitar_Poll(&gClient);
        ChatView_TickAnim(&gChatView);
        if (gInputTE) {
            GrafPtr savePort;
            GetPort(&savePort);
            SetPort(gWindow);
            TEIdle(gInputTE);
            SetPort(savePort);
        }
    }

    Scimitar_Shutdown(&gClient);
    ChatView_Dispose(&gChatView);
    if (gInputTE) TEDispose(gInputTE);
    if (gWindow) DisposeWindow(gWindow);
    return 0;
}
