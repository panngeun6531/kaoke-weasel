#pragma once

#define WEASEL_CODE_NAME "KaokeTyping"
#define WEASEL_REG_KEY L"Software\\KaokeTyping"
// narrow copy for char APIs (WinSparkle); keep equal to WEASEL_REG_KEY
#define WEASEL_REG_KEY_A "Software\\KaokeTyping"
#define RIME_REG_KEY L"Software\\KaokeTyping"
// HKLM key as seen by 64-bit processes when written by the 32-bit setup
#define WEASEL_REG_KEY_WOW64 L"Software\\WOW6432Node\\KaokeTyping"
// default user data folder (before ExpandEnvironmentStrings)
#define WEASEL_DEFAULT_USER_DIR L"%AppData%\\KaokeTyping"
// log / crash dump folder (before ExpandEnvironmentStrings)
#define WEASEL_LOG_DIR L"%TEMP%\\rime.kaoke"

#define STRINGIZE(x) #x
#define VERSION_STR(x) STRINGIZE(x)
#define WEASEL_VERSION VERSION_STR(VERSION_MAJOR.VERSION_MINOR.VERSION_PATCH)
