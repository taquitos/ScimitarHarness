#ifndef SCIMITAR_PREFS_H
#define SCIMITAR_PREFS_H

#include <Types.h>
#include <stdint.h>

#define PREFS_HOST_MAX      64
#define PREFS_PATH_MAX      96
#define PREFS_MODEL_MAX     96
#define PREFS_KEY_MAX       128
#define PREFS_REASONING_MAX 24
#define PREFS_SYSTEM_MAX    384
#define PREFS_HARNESS_MAX   1024

typedef struct {
    char     host[PREFS_HOST_MAX];
    uint16_t port;
    char     path[PREFS_PATH_MAX];
    char     model[PREFS_MODEL_MAX];
    char     apiKey[PREFS_KEY_MAX];
    char     reasoningEffort[PREFS_REASONING_MAX];
    uint32_t maxTokens;      /* 0 = omit (server default), or 16..1000000 */
    uint32_t contextWindow;
    uint8_t  autoCompactPct; /* 0 = off, 10..95 = % threshold */
    Boolean  toolsEnabled;
    Boolean  autoApproveWrites;
    Boolean  memoryEnabled;
    uint8_t  maxAgentTurns;  /* 1..20 */
    char     systemPrompt[PREFS_SYSTEM_MAX];
    char     harnessPrompt[PREFS_HARNESS_MAX];
} ScimitarPrefs;

void    Prefs_SetDefaults(ScimitarPrefs *p);
Boolean Prefs_Load(ScimitarPrefs *p);
Boolean Prefs_Save(const ScimitarPrefs *p);

/* Extract short display name (first part only) from a full model ID */
void    Prefs_ShortModelName(const char *fullModel, char *out, short outSize);

#endif /* SCIMITAR_PREFS_H */
