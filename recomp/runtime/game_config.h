// Per-game identity, set by build.ps1 with -D. Defaults keep Zuma building.
#pragma once
#ifndef GAME_ROOT_FOLDER
#define GAME_ROOT_FOLDER "Zuma"
#endif
#ifndef GAME_EXE_NAME
#define GAME_EXE_NAME "Zuma.exe"
#endif
// Optional thiscall on the application object that saves progress when the
// Android activity pauses. 0 disables it; the game then saves on its own.
#ifndef GAME_SAVE_HOOK
#define GAME_SAVE_HOOK 0u
#endif
