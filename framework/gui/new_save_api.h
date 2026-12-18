#ifndef DT_NEW_SAVE_API_H
#define DT_NEW_SAVE_API_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
    DT_NEW_SAVE_V1 = 1,
    DT_NEW_SAVE_RUNTIME_V1 = 1,
    DT_NEW_SAVE_TEXT_DISABLED = 1,
    DT_NEW_SAVE_TEXT_NUMBER = 2
};

typedef struct DTNewSaveWidgets {
    uint32_t size;
    void (*text)(const char* text);
    int32_t (*checkbox)(const char* label, int32_t* checked);
    int32_t (*text_field)(const char* label, char* value, size_t capacity, uint32_t flags);
    int32_t (*choice)(const char* label, const char* const* options, size_t count, size_t* selected);
    // Available when size includes this member. Describes the preceding control.
    void (*tooltip)(const char* text);
    // Draw a button that opens a detail window. Draw its contents and call
    // end_settings() only when begin_settings() returns nonzero.
    int32_t (*begin_settings)(const char* button, const char* title);
    void (*end_settings)(void);
    // Open a detail window with two independent scroll panes. Draw the
    // first pane, call next_settings_pane(), then draw the second pane.
    // Finish with end_settings() when begin_split_settings() returns nonzero.
    int32_t (*begin_split_settings)(const char* button, const char* title);
    void (*next_settings_pane)(void);
    void (*separator)(void);
    void (*label_value)(const char* label, const char* value);
} DTNewSaveWidgets;

typedef struct DTNewSaveProvider {
    uint32_t version;
    uint32_t size;
    const char* module_id;
    const char* title;
    // Return a draft for this site or NULL to omit the section.
    void* (*begin)(const wchar_t* site_file);
    // Draw controls and return nonzero when the draft is valid.
    int32_t (*draw)(void* draft, const DTNewSaveWidgets* widgets);
    void (*destroy)(void* draft);
    // Legacy host callbacks. Leave both NULL when registering with the runtime.
    int32_t (*can_host)(void);
    void* (*launch_draft)(const char* module_id);
} DTNewSaveProvider;

// Legacy provider discovery signature.
typedef const DTNewSaveProvider* (*DTGetNewSaveProviderFn)(uint32_t version);

typedef struct DTNewSaveRuntime {
    uint32_t version;
    uint32_t size;
    // Smaller priorities appear first. Equal priorities are ordered by module_id.
    int32_t (*register_section)(const DTNewSaveProvider* provider, int32_t priority);
    // The draft is borrowed during the approved site's native launch.
    void* (*launch_draft)(const char* module_id);
} DTNewSaveRuntime;

typedef const DTNewSaveRuntime* (*DTGetNewSaveRuntimeFn)(uint32_t version);
// Export DTRegisterNewSaveSettings with this signature. The runtime calls it
// on the main thread after the loader has loaded the native mod DLLs.
typedef void (*DTRegisterNewSaveSettingsFn)(const DTNewSaveRuntime* runtime);

#ifdef __cplusplus
}
#endif

#endif
