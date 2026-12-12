#include "memory.h"

#include <Files.h>
#include <stdio.h>
#include <string.h>

static const unsigned char kMemoryFileName[] = "\pScimitarHarness Memory";

#ifndef kOnSystemDisk
#define kOnSystemDisk ((int16_t)-32768)
#endif
#ifndef kPreferencesFolderType
#define kPreferencesFolderType 'pref'
#endif
#ifndef fsRdPerm
#define fsRdPerm 1
#endif
#ifndef fsWrPerm
#define fsWrPerm 2
#endif

static char sMemoryText[SCIM_MEMORY_MAX];

static void LocatePrefsFolder(int16_t *vRefNum, int32_t *dirID)
{
    if (FindFolder(kOnSystemDisk, kPreferencesFolderType, true, vRefNum, dirID) != noErr) {
        *vRefNum = 0;
        *dirID = 0;
    }
}

Boolean Memory_Load(void)
{
    int16_t vRef = 0;
    int32_t dirID = 0;
    short refNum = 0;
    long eof = 0, i;
    OSErr err;

    sMemoryText[0] = '\0';
    LocatePrefsFolder(&vRef, &dirID);

    err = HOpen(vRef, dirID, kMemoryFileName, fsRdPerm, &refNum);
    if (err != noErr) return false;

    err = GetEOF(refNum, &eof);
    if (err != noErr || eof <= 0) {
        FSClose(refNum);
        return false;
    }
    if (eof >= (long)sizeof(sMemoryText)) eof = (long)sizeof(sMemoryText) - 1;

    err = FSRead(refNum, &eof, sMemoryText);
    FSClose(refNum);
    if (err != noErr && err != eofErr) {
        sMemoryText[0] = '\0';
        return false;
    }
    sMemoryText[eof] = '\0';

    /* Normalize Mac CR -> LF internally for clean JSON encoding */
    for (i = 0; i < eof; i++) {
        if (sMemoryText[i] == '\r') sMemoryText[i] = '\n';
    }
    return true;
}

Boolean Memory_Save(void)
{
    int16_t vRef = 0;
    int32_t dirID = 0;
    short refNum = 0;
    static char diskBuf[SCIM_MEMORY_MAX];
    long len, i;
    OSErr err;

    LocatePrefsFolder(&vRef, &dirID);
    HCreate(vRef, dirID, kMemoryFileName, 'ttxt', 'TEXT');
    err = HOpen(vRef, dirID, kMemoryFileName, fsWrPerm, &refNum);
    if (err != noErr) return false;

    len = (long)strlen(sMemoryText);
    if (len >= (long)sizeof(diskBuf)) len = (long)sizeof(diskBuf) - 1;
    for (i = 0; i < len; i++) {
        diskBuf[i] = (sMemoryText[i] == '\n') ? '\r' : sMemoryText[i];
    }

    SetEOF(refNum, 0);
    if (len > 0) {
        err = FSWrite(refNum, &len, diskBuf);
    } else {
        err = noErr;
    }
    FSClose(refNum);
    return (err == noErr);
}

const char *Memory_GetText(void)
{
    return sMemoryText;
}

Boolean Memory_AddEntry(const char *entry, char *errOut, short errCap)
{
    size_t curLen, addLen;
    char clean[384];
    short j = 0;
    const char *p = entry;

    if (!entry || !entry[0]) {
        if (errOut) snprintf(errOut, (size_t)errCap, "Memory entry is empty.");
        return false;
    }

    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
    while (*p && j < (short)sizeof(clean) - 1) {
        char ch = *p++;
        if (ch == '\r' || ch == '\n') ch = ' ';
        clean[j++] = ch;
    }
    while (j > 0 && (clean[j - 1] == ' ' || clean[j - 1] == '\t')) j--;
    clean[j] = '\0';
    if (!clean[0]) {
        if (errOut) snprintf(errOut, (size_t)errCap, "Memory entry is empty.");
        return false;
    }

    /* Avoid exact duplicate line */
    if (strstr(sMemoryText, clean) != NULL) {
        return true;
    }

    curLen = strlen(sMemoryText);
    addLen = strlen(clean) + 4; /* "\n- " + NUL */
    if (curLen + addLen >= sizeof(sMemoryText)) {
        if (errOut) {
            snprintf(errOut, (size_t)errCap,
                     "Memory store full (%lu/%lu bytes). Use replace or clear.",
                     (unsigned long)curLen, (unsigned long)(sizeof(sMemoryText) - 1));
        }
        return false;
    }

    if (curLen > 0 && sMemoryText[curLen - 1] != '\n') {
        sMemoryText[curLen++] = '\n';
    }
    if (clean[0] != '-' && clean[0] != '*') {
        sMemoryText[curLen++] = '-';
        sMemoryText[curLen++] = ' ';
    }
    strncpy(sMemoryText + curLen, clean, sizeof(sMemoryText) - 1 - curLen);
    sMemoryText[sizeof(sMemoryText) - 1] = '\0';
    return Memory_Save();
}

Boolean Memory_ReplaceText(const char *newText, char *errOut, short errCap)
{
    size_t i, n;
    if (!newText) newText = "";
    n = strlen(newText);
    if (n >= sizeof(sMemoryText)) n = sizeof(sMemoryText) - 1;
    for (i = 0; i < n; i++) {
        sMemoryText[i] = (newText[i] == '\r') ? '\n' : newText[i];
    }
    sMemoryText[n] = '\0';
    if (!Memory_Save()) {
        if (errOut) snprintf(errOut, (size_t)errCap, "Failed to save memory file.");
        return false;
    }
    return true;
}

void Memory_Clear(void)
{
    sMemoryText[0] = '\0';
    Memory_Save();
}
