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

typedef struct {
    char     host[PREFS_HOST_MAX];
    uint16_t port;
    char     path[PREFS_PATH_MAX];
    char     model[PREFS_MODEL_MAX];
    char     apiKey[PREFS_KEY_MAX];
    char     reasoningEffort[PREFS_REASONING_MAX];
    uint16_t maxTokens;
    char     systemPrompt[PREFS_SYSTEM_MAX];
} ScimitarPrefs;

void    Prefs_SetDefaults(ScimitarPrefs *p);
Boolean Prefs_Load(ScimitarPrefs *p);
Boolean Prefs_Save(const ScimitarPrefs *p);

#endif /* SCIMITAR_PREFS_H */
