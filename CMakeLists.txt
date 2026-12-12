cmake_minimum_required(VERSION 3.16)
project(ScimitarHarness C)

include(add_application)

add_application(ScimitarHarness
    TYPE APPL
    CREATOR SCIM
    src/main.c
    src/mactcp.c
    src/prefs.c
    src/chatview.c
    src/chatstore.c
    src/memory.c
    src/skills.c
    src/tools.c
    src/scimitar.r
    src/icon.r
)
