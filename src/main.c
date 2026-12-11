/*
 * ScimitarHarness - Classic 68k Macintosh AI chat harness.
 * Connects over native MacTCP (.IPP) to any OpenAI-compatible HTTP/1.0 SSE
 * streaming endpoint (directly on the LAN or via relay/scimitar_relay.py) and
 * streams text responses live into a scrollable QuickDraw/TextEdit window.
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

/* Resource IDs */
#define rMenuBar        128
#define rWindow         128
#define rAboutAlert     128
#define rSettingsDialog 129
#define rSystemDialog   130

/* Menu IDs & items */
#define mApple          128
#define iAbout          1

#define mFile           129
#define iClear          1
#define iSettings       2
#define iSystemPrompt   3
#define iQuit           5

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

/* System Prompt dialog item numbers */
#define kSysPromptEdit  4

/* Classic Mac font & control IDs */
#define kFontSystem     0
#define kFontGeneva     3
#define kPushButProc    0
#define kScrollBarProc  16

/* Transcript safety cap well below TextEdit's 32 KB ceiling */
#define kLogMaxBytes    24000
#define kLogTrimBytes   8000

/* Window content layout (608 x 314) */
static const Rect kLogFrame    = {   8,   8, 240, 584 };
static const Rect kLogView     = {  12,  12, 236, 580 };
static const Rect kScrollRect  = {   8, 584, 240, 600 };
static const Rect kInputFrame  = { 248,   8, 292, 502 };
static const Rect kInputView   = { 252,  12, 288, 498 };
static const Rect kButtonRect  = { 254, 512, 286, 600 };
static const Rect kStatusRect  = { 296,   8, 312, 600 };

static WindowPtr      gWindow    = NULL;
static TEHandle       gLogTE     = NULL;
static TEHandle       gInputTE   = NULL;
static TEHandle       gFocusTE   = NULL;
static ControlHandle  gScrollBar = NULL;
static ControlHandle  gSendBtn   = NULL;
static Boolean        gDone      = false;
static char           gStatus[160];

static ScimitarClient gClient;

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

static void DrawStatus(void)
{
    Str255 pstr;
    GrafPtr savePort;
    Rect r = kStatusRect;

    if (!gWindow) return;
    GetPort(&savePort);
    SetPort(gWindow);
    EraseRect(&r);
    TextFont(kFontGeneva);
    TextSize(9);
    TextFace(0);
    MoveTo(r.left + 2, r.bottom - 3);
    CToP(gStatus, pstr);
    DrawString(pstr);
    SetPort(savePort);
}

static void SetStatus(const char *msg)
{
    strncpy(gStatus, msg, sizeof(gStatus) - 1);
    gStatus[sizeof(gStatus) - 1] = '\0';
    DrawStatus();
}

static void SetReadyStatus(void)
{
    char buf[160];
    snprintf(buf, sizeof(buf), "Ready  |  %s @ %s:%u  (Return to send, Cmd-, Settings)",
             gClient.prefs.model, gClient.prefs.host, (unsigned)gClient.prefs.port);
    SetStatus(buf);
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

static short CalcLogMaxScroll(void)
{
    short totalH, viewH;
    if (!gLogTE || (*gLogTE)->lineHeight <= 0) return 0;
    totalH = (short)((*gLogTE)->nLines * (*gLogTE)->lineHeight);
    viewH = (short)(kLogView.bottom - kLogView.top);
    if (totalH <= viewH) return 0;
    return (short)((totalH - viewH + (*gLogTE)->lineHeight - 1) / (*gLogTE)->lineHeight);
}

static short CalcLogCurScroll(void)
{
    short diff;
    if (!gLogTE || (*gLogTE)->lineHeight <= 0) return 0;
    diff = (short)(kLogView.top - (*gLogTE)->destRect.top);
    if (diff < 0) diff = 0;
    return (short)(diff / (*gLogTE)->lineHeight);
}

static void SyncLogScrollBar(void)
{
    short maxVal, curVal;
    if (!gScrollBar || !gLogTE) return;
    maxVal = CalcLogMaxScroll();
    curVal = CalcLogCurScroll();
    if (curVal > maxVal) curVal = maxVal;
    SetControlMaximum(gScrollBar, maxVal);
    SetControlValue(gScrollBar, curVal);
}

static void ScrollLogToLine(short targetLine)
{
    short maxVal, curLine, deltaPx;
    GrafPtr savePort;

    if (!gLogTE) return;
    maxVal = CalcLogMaxScroll();
    if (targetLine < 0) targetLine = 0;
    if (targetLine > maxVal) targetLine = maxVal;
    curLine = CalcLogCurScroll();
    if (targetLine == curLine) {
        SyncLogScrollBar();
        return;
    }
    deltaPx = (short)((curLine - targetLine) * (*gLogTE)->lineHeight);
    GetPort(&savePort);
    SetPort(gWindow);
    TEScroll(0, deltaPx, gLogTE);
    SyncLogScrollBar();
    SetPort(savePort);
}

static void ScrollLogToBottom(void)
{
    ScrollLogToLine(CalcLogMaxScroll());
}

static pascal void ScrollActionProc(ControlHandle ctl, short part)
{
    short cur = GetControlValue(ctl);
    short page = (short)((kLogView.bottom - kLogView.top) / (*gLogTE)->lineHeight - 1);
    if (page < 1) page = 1;

    switch (part) {
    case inUpButton:   ScrollLogToLine((short)(cur - 1));    break;
    case inDownButton: ScrollLogToLine((short)(cur + 1));    break;
    case inPageUp:     ScrollLogToLine((short)(cur - page)); break;
    case inPageDown:   ScrollLogToLine((short)(cur + page)); break;
    default: break;
    }
}

static void AppendLogText(const char *text, short len)
{
    GrafPtr savePort;
    long curLen;

    if (!gLogTE || !text || len <= 0) return;

    GetPort(&savePort);
    SetPort(gWindow);

    curLen = (*gLogTE)->teLength;
    if (curLen + len > kLogMaxBytes) {
        long trimTo = kLogTrimBytes;
        if (trimTo > curLen) trimTo = curLen;
        TESetSelect(0, trimTo, gLogTE);
        TEDelete(gLogTE);
        curLen = (*gLogTE)->teLength;
    }

    TESetSelect(curLen, curLen, gLogTE);
    TEInsert((Ptr)text, len, gLogTE);
    ScrollLogToBottom();

    SetPort(savePort);
}

static void AppendLogStr(const char *s)
{
    AppendLogText(s, (short)strlen(s));
}

static void SetFocus(TEHandle target)
{
    if (gFocusTE == target) return;
    if (gFocusTE) TEDeactivate(gFocusTE);
    gFocusTE = target;
    if (gFocusTE) TEActivate(gFocusTE);
}

static void OnToken(const char *text, short len, void *ctx)
{
    (void)ctx;
    AppendLogText(text, len);
}

static void OnDone(Boolean ok, const char *errMsg, void *ctx)
{
    (void)ctx;
    if (!ok && errMsg && errMsg[0]) {
        AppendLogStr("\r[");
        AppendLogStr(errMsg);
        AppendLogStr("]\r\r");
        SetStatus(errMsg);
    } else {
        AppendLogStr("\r\r");
        SetReadyStatus();
    }
    UpdateSendButton(false);
    SetFocus(gInputTE);
}

static void ClearChat(void)
{
    GrafPtr savePort;
    if (gClient.state != SCIM_IDLE) {
        Scimitar_Abort(&gClient);
    }
    Scimitar_ClearHistory(&gClient);

    GetPort(&savePort);
    SetPort(gWindow);
    TESetSelect(0, (*gLogTE)->teLength, gLogTE);
    TEDelete(gLogTE);
    ScrollLogToLine(0);
    AppendLogStr("ScimitarHarness ready. Type a message below and press Return.\r"
                 "Configure your endpoint in File -> Settings... (Cmd-,).\r\r");
    SetPort(savePort);
    SetReadyStatus();
    SetFocus(gInputTE);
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

    GetPort(&savePort);
    SetPort(gWindow);
    TESetSelect(0, (*gInputTE)->teLength, gInputTE);
    TEDelete(gInputTE);
    (*gInputTE)->destRect = kInputView;
    TECalText(gInputTE);
    SetPort(savePort);

    AppendLogStr("You: ");
    AppendLogStr(prompt + start);
    AppendLogStr("\rAssistant: ");

    errBuf[0] = '\0';
    if (!Scimitar_StartChat(&gClient, prompt + start, errBuf, sizeof(errBuf))) {
        AppendLogStr("[");
        AppendLogStr(errBuf);
        AppendLogStr("]\r\r");
        SetStatus(errBuf);
        return;
    }

    UpdateSendButton(true);
    {
        char st[160];
        snprintf(st, sizeof(st), "Streaming from %s @ %s:%u...",
                 gClient.prefs.model, gClient.prefs.host, (unsigned)gClient.prefs.port);
        SetStatus(st);
    }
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

        Prefs_Save(&gClient.prefs);
        SetReadyStatus();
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
    }

    DisposeDialog(dlg);
}

static void DrawWindow(WindowPtr w)
{
    Rect r;

    SetPort(w);
    EraseRect(&w->portRect);

    r = kLogFrame;
    FrameRect(&r);
    r = kInputFrame;
    FrameRect(&r);

    if (gLogTE) {
        r = kLogView;
        TEUpdate(&r, gLogTE);
    }
    if (gInputTE) {
        r = kInputView;
        TEUpdate(&r, gInputTE);
    }

    DrawControls(w);
    DrawDefaultButtonOutline(gClient.state == SCIM_IDLE);
    DrawStatus();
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
        case iClear:        ClearChat();            break;
        case iSettings:     DoSettingsDialog();     break;
        case iSystemPrompt: DoSystemPromptDialog(); break;
        case iQuit:         gDone = true;           break;
        }
        break;

    case mEdit:
        switch (item) {
        case iCut:
            if (gFocusTE == gInputTE) TECut(gInputTE);
            break;
        case iCopy:
            if (gFocusTE) TECopy(gFocusTE);
            break;
        case iPaste:
            if (gFocusTE == gInputTE) TEPaste(gInputTE);
            break;
        case iSelectAll:
            if (gFocusTE) TESetSelect(0, (*gFocusTE)->teLength, gFocusTE);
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
                    ScrollLogToLine(GetControlValue(ctl));
                }
            } else {
                ControlActionUPP upp = NewControlActionUPP(ScrollActionProc);
                TrackControl(ctl, localPt, upp);
            }
        }
        return;
    }

    if (PtInRect(localPt, &kInputFrame)) {
        SetFocus(gInputTE);
        TEClick(localPt, extend, gInputTE);
    } else if (PtInRect(localPt, &kLogFrame)) {
        SetFocus(gLogTE);
        TEClick(localPt, extend, gLogTE);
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

    SetFocus(gInputTE);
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
        if (w == gWindow) {
            if (event->modifiers & activeFlag) {
                if (gFocusTE) TEActivate(gFocusTE);
            } else {
                if (gFocusTE) TEDeactivate(gFocusTE);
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

    gWindow = GetNewWindow(rWindow, NULL, (WindowPtr)-1);
    if (!gWindow) return 1;
    SetPort(gWindow);

    TextFont(kFontGeneva);
    TextSize(10);
    rView = kLogView;
    rDest = kLogView;
    gLogTE = TENew(&rDest, &rView);
    if (gLogTE) {
        (*gLogTE)->crOnly = 0;
    }

    rView = kInputView;
    rDest = kInputView;
    gInputTE = TENew(&rDest, &rView);
    if (gInputTE) {
        (*gInputTE)->crOnly = 0;
        TEAutoView(true, gInputTE);
    }

    TextFont(kFontSystem);
    TextSize(12);
    gScrollBar = NewControl(gWindow, &kScrollRect, "\p", true, 0, 0, 0, kScrollBarProc, 0);
    gSendBtn   = NewControl(gWindow, &kButtonRect, "\pSend", true, 0, 0, 1, kPushButProc, 0);

    loadedPrefs = Prefs_Load(&prefs);
    Scimitar_Init(&gClient, &prefs, OnToken, OnDone, NULL);

    SetFocus(gInputTE);
    if (loadedPrefs) {
        AppendLogStr("ScimitarHarness ready. Type a message below and press Return.\r\r");
    } else {
        AppendLogStr("Welcome to ScimitarHarness!\r"
                     "Open File -> Settings... (Cmd-,) to set your Host IP, Port, and Model.\r"
                     "Preferences are saved in System Folder:Preferences:ScimitarHarness Prefs.\r\r");
    }
    SetReadyStatus();
    DrawWindow(gWindow);

    while (!gDone) {
        unsigned long sleepTicks = (gClient.state != SCIM_IDLE) ? 2 : 10;
        if (WaitNextEvent(everyEvent, &event, sleepTicks, NULL)) {
            DoEvent(&event);
        }
        Scimitar_Poll(&gClient);
        if (gFocusTE == gInputTE) {
            GrafPtr savePort;
            GetPort(&savePort);
            SetPort(gWindow);
            TEIdle(gInputTE);
            SetPort(savePort);
        }
    }

    Scimitar_Shutdown(&gClient);
    if (gLogTE) TEDispose(gLogTE);
    if (gInputTE) TEDispose(gInputTE);
    if (gWindow) DisposeWindow(gWindow);
    return 0;
}
