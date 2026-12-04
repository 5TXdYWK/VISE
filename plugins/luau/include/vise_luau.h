#ifndef VISE_LUAU_H
#define VISE_LUAU_H

#include <vise.h>

#define VISE_LUAU_MAX_SOURCE_BYTES (64u * 1024u)

/* Optional cooperating host interface. Calls share the plugin's host thread.
 * Queue UTF-8 source after init. The plugin copies it and attempts the latest
 * queued edit on the next host tick. A failed edit preserves the running VM. */
typedef vise_status_t (VISE_CALL *vise_luau_queue_source_fn)(vise_str_view_t source);

#define VISE_LUAU_QUEUE_SOURCE \
    VISE_PLUGIN_ENTRY_LINKAGE VISE_PLUGIN_EXPORT vise_status_t VISE_CALL vise_luau_queue_source

/* Select one trusted, absolute UTF-8 directory on the host thread before
 * queueing source. Watches regular direct .luau children in filename order. */
typedef vise_status_t (VISE_CALL *vise_luau_watch_directory_fn)(vise_str_view_t directory);

#define VISE_LUAU_WATCH_DIRECTORY \
    VISE_PLUGIN_ENTRY_LINKAGE VISE_PLUGIN_EXPORT vise_status_t VISE_CALL vise_luau_watch_directory

#endif
