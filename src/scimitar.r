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
        "Clear Chat",        noIcon, "K", noMark, plain;
        "Compact Context",   noIcon, "M", noMark, plain;
        "-",                 noIcon, noKey, noMark, plain;
        "Settings...",       noIcon, ",", noMark, plain;
        "System Prompt...",  noIcon, "P", noMark, plain;
        "Harness Prompt...", noIcon, "H", noMark, plain;
        "-",                 noIcon, noKey, noMark, plain;
        "Quit",              noIcon, "Q", noMark, plain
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
    { 70, 110, 200, 530 },
    128,
    { OK, visible, silent; OK, visible, silent; OK, visible, silent; OK, visible, silent },
    noAutoCenter
};

resource 'DITL' (128) {
    {
        { 94, 326, 114, 404 },
        Button { enabled, "OK" };

        { 12, 16, 86, 404 },
        StaticText { disabled,
            "ScimitarHarness 1.1\r"
            "Classic 68k MacTCP OpenAI-compatible AI harness.\r"
            "Return: send | Cmd-.: stop | Cmd-M: compact | Cmd-,: Settings\r"
            "Prefs: System Folder:Preferences:ScimitarHarness Prefs"
        }
    }
};

/* Settings dialog: Host IP, Port, Path, Model, API Key, Reasoning, Max Tokens, Context Window, Auto-compact % */
resource 'DLOG' (129) {
    { 34, 100, 322, 540 },
    dBoxProc, visible, noGoAway, 0, 129, "Settings",
    noAutoCenter
};

resource 'DITL' (129) {
    {
        /* 1: Save */
        { 252, 344, 272, 424 },
        Button { enabled, "Save" };

        /* 2: Cancel */
        { 252, 250, 272, 330 },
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
        StaticText { disabled, "Reasoning:" };
        { 164, 124, 182, 244 },
        EditText { enabled, "" };

        /* 15-16: Max Tokens */
        { 166, 254, 182, 342 },
        StaticText { disabled, "Max tokens:" };
        { 164, 348, 182, 424 },
        EditText { enabled, "512" };

        /* 17-18: Context Window */
        { 196, 16, 212, 118 },
        StaticText { disabled, "Context win:" };
        { 194, 124, 212, 244 },
        EditText { enabled, "32768" };

        /* 19-20: Auto-compact threshold % */
        { 196, 254, 212, 342 },
        StaticText { disabled, "Compact %:" };
        { 194, 348, 212, 424 },
        EditText { enabled, "75" };

        /* 21: Hint */
        { 224, 16, 242, 424 },
        StaticText { disabled, "Compact %: 0=off, 10-95=auto-compact threshold." }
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

/* Harness Prompt dialog */
resource 'DLOG' (131) {
    { 64, 90, 256, 550 },
    dBoxProc, visible, noGoAway, 0, 131, "Harness Prompt",
    noAutoCenter
};

resource 'DITL' (131) {
    {
        /* 1: Save */
        { 158, 364, 178, 444 },
        Button { enabled, "Save" };

        /* 2: Cancel */
        { 158, 270, 178, 350 },
        Button { enabled, "Cancel" };

        /* 3: Label */
        { 14, 16, 30, 444 },
        StaticText { disabled, "Harness prompt (sent with 1st message & after compaction):" };

        /* 4: EditText */
        { 36, 16, 144, 444 },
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
    2048 * 1024,
    1536 * 1024
};
