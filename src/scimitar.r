#include "Types.r"

resource 'MENU' (128) {
    128, textMenuProc, allEnabled, enabled, "\0x14",
    {
        "About ScimitarHarness...", noIcon, noKey, noMark, plain
    }
};

resource 'MENU' (129) {
    129, textMenuProc, allEnabled, enabled, "File",
    {
        "Clear Chat",       noIcon, "K", noMark, plain;
        "Settings...",      noIcon, ",", noMark, plain;
        "System Prompt...", noIcon, "P", noMark, plain;
        "-",                noIcon, noKey, noMark, plain;
        "Quit",             noIcon, "Q", noMark, plain
    }
};

resource 'MENU' (130) {
    130, textMenuProc, allEnabled, enabled, "Edit",
    {
        "Cut",        noIcon, "X", noMark, plain;
        "Copy",       noIcon, "C", noMark, plain;
        "Paste",      noIcon, "V", noMark, plain;
        "-",          noIcon, noKey, noMark, plain;
        "Select All", noIcon, "A", noMark, plain
    }
};

resource 'MBAR' (128) {
    { 128, 129, 130 }
};

/* Main chat window: fits cleanly inside 640x360 below menu bar */
resource 'WIND' (128) {
    { 42, 16, 356, 624 },
    noGrowDocProc, visible, goAway, 0, "ScimitarHarness",
    noAutoCenter
};

/* About alert */
resource 'ALRT' (128) {
    { 70, 110, 195, 530 },
    128,
    { OK, visible, silent; OK, visible, silent; OK, visible, silent; OK, visible, silent },
    noAutoCenter
};

resource 'DITL' (128) {
    {
        { 90, 326, 110, 404 },
        Button { enabled, "OK" };

        { 12, 16, 82, 404 },
        StaticText { disabled,
            "ScimitarHarness 1.0\r"
            "Classic 68k MacTCP OpenAI-compatible streaming AI harness.\r"
            "Return to send, Cmd-. to stop, Cmd-, for Settings.\r"
            "Prefs saved in System Folder:Preferences:ScimitarHarness Prefs"
        }
    }
};

/* Settings dialog: Host IP, Port, Path, Model, API Key, Reasoning Effort */
resource 'DLOG' (129) {
    { 48, 100, 304, 540 },
    dBoxProc, visible, noGoAway, 0, 129, "Settings",
    noAutoCenter
};

resource 'DITL' (129) {
    {
        /* 1: Save */
        { 222, 344, 242, 424 },
        Button { enabled, "Save" };

        /* 2: Cancel */
        { 222, 250, 242, 330 },
        Button { enabled, "Cancel" };

        /* 3-4: Host IP */
        { 16, 16, 32, 118 },
        StaticText { disabled, "Host IP:" };
        { 14, 124, 32, 424 },
        EditText { enabled, "192.168.1.100" };

        /* 5-6: Port */
        { 46, 16, 62, 118 },
        StaticText { disabled, "Port:" };
        { 44, 124, 62, 224 },
        EditText { enabled, "18006" };

        /* 7-8: Endpoint Path */
        { 76, 16, 92, 118 },
        StaticText { disabled, "Path:" };
        { 74, 124, 92, 424 },
        EditText { enabled, "/v1/chat/completions" };

        /* 9-10: Model */
        { 106, 16, 122, 118 },
        StaticText { disabled, "Model:" };
        { 104, 124, 122, 424 },
        EditText { enabled, "local-model" };

        /* 11-12: Optional API Key */
        { 136, 16, 152, 118 },
        StaticText { disabled, "API Key (opt):" };
        { 134, 124, 152, 424 },
        EditText { enabled, "" };

        /* 13-14: Optional Reasoning Effort */
        { 166, 16, 182, 118 },
        StaticText { disabled, "Reasoning (opt):" };
        { 164, 124, 182, 250 },
        EditText { enabled, "" };

        /* 15-16: Max Tokens */
        { 166, 260, 182, 342 },
        StaticText { disabled, "Max tokens:" };
        { 164, 348, 182, 424 },
        EditText { enabled, "512" };

        /* 17: Hint */
        { 194, 16, 212, 424 },
        StaticText { disabled, "Leave API Key & Reasoning blank when using scimitar_relay.py." }
    }
};

/* System Prompt dialog */
resource 'DLOG' (130) {
    { 70, 100, 250, 540 },
    dBoxProc, visible, noGoAway, 0, 130, "System Prompt",
    noAutoCenter
};

resource 'DITL' (130) {
    {
        /* 1: Save */
        { 146, 344, 166, 424 },
        Button { enabled, "Save" };

        /* 2: Cancel */
        { 146, 250, 166, 330 },
        Button { enabled, "Cancel" };

        /* 3: Label */
        { 14, 16, 30, 424 },
        StaticText { disabled, "System prompt (leave blank to omit):" };

        /* 4: EditText */
        { 36, 16, 132, 424 },
        EditText { enabled, "" }
    }
};

resource 'SIZE' (-1) {
    dontSaveScreen,
    ignoreSuspendResumeEvents,
    reserved,
    cannotBackground,
    needsActivateOnFGSwitch,
    backgroundAndForeground,
    dontGetFrontClicks,
    ignoreChildDiedEvents,
    is32BitCompatible,
    notHighLevelEventAware,
    onlyLocalHLEvents,
    notStationeryAware,
    dontUseTextEditServices,
    reserved,
    reserved,
    reserved,
    1024 * 1024,
    512 * 1024
};
