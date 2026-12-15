#pragma once

#define IDI_OPENDM_APP          101

// Control IDs
#define IDC_TOOLBAR             201
#define IDC_TREE_CATEGORIES     202
#define IDC_LIST_DOWNLOADS      203
#define IDC_STATUSBAR           204
#define IDC_EDIT_SEARCH         205
#define IDC_BTN_SEARCH_CLEAR    206

// Custom Window Messages
#define WM_APP_TRAYICON         (WM_APP + 1)
#define WM_APP_ITEM_EVENT       (WM_APP + 2)
#define WM_APP_COMPLETION_ACT   (WM_APP + 3)
#define WM_APP_IPC_ADD_DOWNLOAD (WM_APP + 4)
#define WM_APP_IPC_ADD_BATCH    (WM_APP + 5)
#define WM_APP_IPC_SHOW_WINDOW  (WM_APP + 6)
#define WM_APP_PROBE_DONE       (WM_APP + 7)
#define WM_APP_HASH_DONE        (WM_APP + 8)
#define WM_APP_GRABBER_PROGRESS (WM_APP + 9)
#define WM_APP_GRABBER_DONE     (WM_APP + 10)

// Menu / Toolbar Command IDs
#define IDM_TASKS_ADD_URL       1001
#define IDM_TASKS_ADD_BATCH     1002
#define IDM_TASKS_GRABBER       1003
#define IDM_TASKS_IMPORT_LIST   1004
#define IDM_TASKS_EXPORT_EF2    1005
#define IDM_TASKS_EXPORT_TXT    1006
#define IDM_TASKS_EXIT          1007

#define IDM_FILE_OPEN           1101
#define IDM_FILE_OPEN_FOLDER    1102
#define IDM_FILE_PROPERTIES     1103
#define IDM_FILE_REDOWNLOAD     1104
#define IDM_FILE_REFRESH_ADDR   1105
#define IDM_FILE_COPY_URL       1106
#define IDM_FILE_REMOVE         1107
#define IDM_FILE_DELETE_DISK    1108

#define IDM_DL_RESUME           1201
#define IDM_DL_STOP             1202
#define IDM_DL_STOP_ALL         1203
#define IDM_DL_DELETE_COMPLETE  1204
#define IDM_DL_OPTIONS          1205
#define IDM_DL_SCHEDULER        1206
#define IDM_DL_START_QUEUE      1207
#define IDM_DL_STOP_QUEUE       1208
#define IDM_DL_SPEED_LIMIT      1209
#define IDM_DL_SHOW_PROGRESS    1210

#define IDM_VIEW_DROP_TARGET    1301
#define IDM_VIEW_CLIPBOARD_MON  1302
#define IDM_VIEW_SHOW_MAIN      1303
#define IDM_VIEW_THEME_SYSTEM   1304
#define IDM_VIEW_THEME_LIGHT    1305
#define IDM_VIEW_THEME_DARK     1306
#define IDM_VIEW_LIQUID_GLASS   1307
#define IDM_VIEW_LANG_EN        1308
#define IDM_VIEW_LANG_VI        1309
#define IDM_VIEW_FOCUS_SEARCH   1310

#define IDM_HELP_INSTALL_EXT    1401
#define IDM_HELP_ABOUT          1402

#define IDM_MOVE_QUEUE_BASE     1500
#define IDM_MOVE_QUEUE_MAX      1550
