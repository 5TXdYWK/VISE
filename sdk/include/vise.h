#ifndef VISE_H
#define VISE_H

/*
 * VISE public C ABI.
 *
 * Plugins talk to the host through this header only. No C++ types, no
 * exceptions, and no raw pointers into the game image cross this boundary.
 * See docs/abi.md for versioning and lifetime rules.
 */

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define VISE_ABI_MAJOR 1
#define VISE_ABI_MINOR 0

#if defined(_WIN32)
#  define VISE_CALL __cdecl
#  ifdef VISE_BUILDING_CORE
#    define VISE_EXPORT __declspec(dllexport)
#  else
#    define VISE_EXPORT __declspec(dllimport)
#  endif
#  define VISE_PLUGIN_EXPORT __declspec(dllexport)
#else
#  define VISE_CALL
#  if defined(VISE_BUILDING_CORE)
#    define VISE_EXPORT __attribute__((visibility("default")))
#  else
#    define VISE_EXPORT
#  endif
#  define VISE_PLUGIN_EXPORT __attribute__((visibility("default")))
#endif

typedef enum vise_status {
    VISE_OK = 0,
    VISE_ERR_INVALID_ARG = 1,
    VISE_ERR_ABI_MISMATCH = 2,
    VISE_ERR_NOT_SUPPORTED = 3,
    VISE_ERR_ALREADY_REGISTERED = 4,
    VISE_ERR_OUT_OF_MEMORY = 5,
    VISE_ERR_NOT_FOUND = 6,
    VISE_ERR_UNAVAILABLE = 7,
    VISE_ERR_INTERNAL = 8
} vise_status_t;

/* Borrowed view. Valid only for the duration of the call, unless a
 * function's docs say otherwise. data may be NULL when len is 0. */
typedef struct vise_str_view {
    const char *data;
    size_t len;
} vise_str_view_t;

/* Opaque generation-counted handle. id == 0 is never a valid object. */
typedef struct vise_handle {
    uint32_t id;
    uint32_t generation;
} vise_handle_t;

typedef enum vise_log_level {
    VISE_LOG_TRACE = 0,
    VISE_LOG_DEBUG = 1,
    VISE_LOG_INFO = 2,
    VISE_LOG_WARN = 3,
    VISE_LOG_ERROR = 4
} vise_log_level_t;

/* dt_seconds is the time since the previous tick delivered to this callback. */
typedef void (VISE_CALL *vise_tick_fn)(void *user, double dt_seconds);

/* Called on the overlay thread once the shared UI is up. May be a no-op
 * until the DX12 host lands. */
typedef void (VISE_CALL *vise_ui_fn)(void *user);

/*
 * Size-tagged host vtable. Always check size, abi_major, and abi_minor
 * before calling anything. ctx is an opaque host pointer; pass it back
 * as the first argument of every function in this struct.
 *
 * Major must match exactly. A host is usable if its minor is >= the
 * minor this plugin was compiled against and size >= sizeof(*host)
 * as known to the plugin.
 */
typedef struct vise_host_api_v1 {
    uint32_t size;
    uint16_t abi_major;
    uint16_t abi_minor;
    void *ctx;

    void (VISE_CALL *log)(
        void *ctx,
        vise_log_level_t level,
        vise_str_view_t message);

    vise_status_t (VISE_CALL *register_tick)(
        void *ctx,
        vise_tick_fn fn,
        void *user,
        vise_handle_t *out_handle);

    vise_status_t (VISE_CALL *unregister_tick)(
        void *ctx,
        vise_handle_t handle);

    /* out_present is set to 1 if the named capability is available, 0 if not.
     * Unknown names return VISE_OK and 0, not an error. */
    vise_status_t (VISE_CALL *query_capability)(
        void *ctx,
        vise_str_view_t name,
        int32_t *out_present);

    vise_status_t (VISE_CALL *register_ui)(
        void *ctx,
        vise_str_view_t tab_name,
        vise_ui_fn fn,
        void *user,
        vise_handle_t *out_handle);

    vise_status_t (VISE_CALL *unregister_ui)(
        void *ctx,
        vise_handle_t handle);
} vise_host_api_v1;

typedef struct vise_plugin_info_v1 {
    uint32_t size;
    uint16_t abi_major;
    uint16_t abi_minor;
    vise_str_view_t name;
    vise_str_view_t version;
    vise_str_view_t author;
} vise_plugin_info_v1;

/* Exported by every .asi as vise_plugin_init. Fill *info before returning.
 * The name/version/author views must remain valid for the life of the plugin. */
typedef vise_status_t (VISE_CALL *vise_plugin_entry_fn)(
    const vise_host_api_v1 *host,
    vise_plugin_info_v1 *info);

/* Optional vise_plugin_shutdown export. Called with the original host table
 * after init has returned VISE_OK, before the session or module is destroyed. */
typedef void (VISE_CALL *vise_plugin_shutdown_fn)(const vise_host_api_v1 *host);

#ifdef __cplusplus
#define VISE_PLUGIN_ENTRY_LINKAGE extern "C"
#else
#define VISE_PLUGIN_ENTRY_LINKAGE
#endif

#define VISE_PLUGIN_ENTRY \
    VISE_PLUGIN_ENTRY_LINKAGE VISE_PLUGIN_EXPORT vise_status_t VISE_CALL vise_plugin_init

#define VISE_PLUGIN_SHUTDOWN \
    VISE_PLUGIN_ENTRY_LINKAGE VISE_PLUGIN_EXPORT void VISE_CALL vise_plugin_shutdown

static inline int vise_handle_valid(vise_handle_t handle)
{
    return handle.id != 0;
}

static inline int vise_host_compatible(const vise_host_api_v1 *host)
{
    if (!host)
        return 0;
    if (host->abi_major != VISE_ABI_MAJOR)
        return 0;
#if VISE_ABI_MINOR > 0
    if (host->abi_minor < VISE_ABI_MINOR)
        return 0;
#endif
    if (host->size < sizeof(vise_host_api_v1))
        return 0;
    return 1;
}

static inline const char *vise_status_name(vise_status_t status)
{
    switch (status) {
    case VISE_OK:                    return "ok";
    case VISE_ERR_INVALID_ARG:       return "invalid_arg";
    case VISE_ERR_ABI_MISMATCH:      return "abi_mismatch";
    case VISE_ERR_NOT_SUPPORTED:     return "not_supported";
    case VISE_ERR_ALREADY_REGISTERED: return "already_registered";
    case VISE_ERR_OUT_OF_MEMORY:     return "out_of_memory";
    case VISE_ERR_NOT_FOUND:         return "not_found";
    case VISE_ERR_UNAVAILABLE:       return "unavailable";
    case VISE_ERR_INTERNAL:          return "internal";
    default:                         return "unknown";
    }
}

#ifdef __cplusplus
}
#endif

#endif /* VISE_H */
