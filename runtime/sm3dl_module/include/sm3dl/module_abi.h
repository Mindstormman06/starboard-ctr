#ifndef SM3DL_MODULE_ABI_H
#define SM3DL_MODULE_ABI_H

#include <stddef.h>
#include <stdint.h>

#if defined(_WIN32)
#define SM3DL_ABI_CALL __cdecl
#define SM3DL_MODULE_EXPORT __declspec(dllexport)
#else
#define SM3DL_ABI_CALL
#define SM3DL_MODULE_EXPORT __attribute__((visibility("default")))
#endif

#ifdef __cplusplus
extern "C" {
#endif

enum {
  SM3DL_RUNTIME_ABI_V1 = 1,
  SM3DL_MODULE_QUERY_ABI_V1 = 1,
};

typedef uint32_t Sm3dlLogLevelV1;
enum {
  SM3DL_LOG_DEBUG_V1 = 0,
  SM3DL_LOG_INFO_V1 = 1,
  SM3DL_LOG_WARNING_V1 = 2,
  SM3DL_LOG_ERROR_V1 = 3,
};

typedef uint32_t Sm3dlModuleStatusV1;
/* In C++ the status constants share the typedef's type so that
 * `cond ? SM3DL_MODULE_X_V1 : status` has one type (GCC -Wextra otherwise
 * rejects mixing an anonymous enum with uint32_t). C keeps the plain enum;
 * values and ABI are unchanged. */
#ifdef __cplusplus
enum : Sm3dlModuleStatusV1 {
#else
enum {
#endif
  SM3DL_MODULE_OK_V1 = 0,
  SM3DL_MODULE_INVALID_ARGUMENT_V1 = 1,
  SM3DL_MODULE_INCOMPATIBLE_ABI_V1 = 2,
  SM3DL_MODULE_HOST_ERROR_V1 = 3,
  SM3DL_MODULE_TITLE_ERROR_V1 = 4,
  SM3DL_MODULE_SERVICE_NOT_FOUND_V1 = 5,
  SM3DL_MODULE_OPERATION_NOT_SUPPORTED_V1 = 6,
  SM3DL_MODULE_MALFORMED_REQUEST_V1 = 7,
  SM3DL_MODULE_RESPONSE_TOO_SMALL_V1 = 8,
  SM3DL_MODULE_SERVICE_BUSY_V1 = 9,
};

typedef struct Sm3dlReadOnlyBytesV1 {
  const uint8_t *data;
  size_t size;
} Sm3dlReadOnlyBytesV1;

typedef struct Sm3dlMutableBytesV1 {
  uint8_t *data;
  size_t size;
} Sm3dlMutableBytesV1;

typedef struct Sm3dlFrameInputV1 {
  uint32_t struct_size;
  uint32_t flags;
  uint64_t presentation_time_ns;
  uint64_t simulation_step_ns;
  Sm3dlReadOnlyBytesV1 input_snapshot;
} Sm3dlFrameInputV1;

typedef uint32_t Sm3dlGuestMemoryAccessV1;
enum {
  SM3DL_GUEST_MEMORY_READ_V1 = 1U << 0U,
  SM3DL_GUEST_MEMORY_WRITE_V1 = 1U << 1U,
};

typedef struct Sm3dlGuestMemoryMapRequestV1 {
  uint32_t struct_size;
  Sm3dlGuestMemoryAccessV1 access;
  uint32_t guest_address;
  uint32_t byte_count;
} Sm3dlGuestMemoryMapRequestV1;

typedef struct Sm3dlGuestMemoryViewV1 {
  uint32_t struct_size;
  Sm3dlGuestMemoryAccessV1 access;
  uint8_t *data;
  size_t size;
  uint64_t content_version;
  uint64_t token;
} Sm3dlGuestMemoryViewV1;

typedef uint32_t Sm3dlGuestMemoryUnmapFlagsV1;
enum {
  SM3DL_GUEST_MEMORY_UNMAP_WRITTEN_V1 = 1U << 0U,
};

typedef void(SM3DL_ABI_CALL *Sm3dlLogFnV1)(void *host_context,
                                                 Sm3dlLogLevelV1 level,
                                                 const char *message,
                                                 size_t message_size);

typedef uint64_t(SM3DL_ABI_CALL *Sm3dlMonotonicTimeFnV1)(
    void *host_context);

typedef Sm3dlModuleStatusV1(SM3DL_ABI_CALL *Sm3dlInvokeServiceFnV1)(
    void *host_context, uint32_t service, uint32_t operation,
    Sm3dlReadOnlyBytesV1 request, Sm3dlMutableBytesV1 response,
    size_t *response_size);

typedef struct Sm3dlHostApiV1 {
  uint32_t struct_size;
  uint32_t abi_version;
  void *host_context;
  Sm3dlLogFnV1 log;
  Sm3dlMonotonicTimeFnV1 monotonic_time_ns;
  Sm3dlInvokeServiceFnV1 invoke_service;
} Sm3dlHostApiV1;

typedef Sm3dlModuleStatusV1(SM3DL_ABI_CALL *Sm3dlInitializeFnV1)(
    const Sm3dlHostApiV1 *host, const char *private_content_index,
    size_t private_content_index_size);

typedef Sm3dlModuleStatusV1(SM3DL_ABI_CALL *Sm3dlRunFrameFnV1)(
    const Sm3dlFrameInputV1 *input);

typedef void(SM3DL_ABI_CALL *Sm3dlShutdownFnV1)(void);

typedef size_t(SM3DL_ABI_CALL *Sm3dlStateSizeFnV1)(void);

typedef Sm3dlModuleStatusV1(SM3DL_ABI_CALL *Sm3dlSaveStateFnV1)(
    Sm3dlMutableBytesV1 destination, size_t *written_size);

typedef Sm3dlModuleStatusV1(SM3DL_ABI_CALL *Sm3dlLoadStateFnV1)(
    Sm3dlReadOnlyBytesV1 source);

typedef Sm3dlModuleStatusV1(
    SM3DL_ABI_CALL *Sm3dlMapGuestMemoryFnV1)(
    const Sm3dlGuestMemoryMapRequestV1 *request,
    Sm3dlGuestMemoryViewV1 *view);

typedef Sm3dlModuleStatusV1(
    SM3DL_ABI_CALL *Sm3dlUnmapGuestMemoryFnV1)(uint64_t token,
                                                     uint32_t flags);

typedef struct Sm3dlModuleApiV1 {
  uint32_t struct_size;
  uint32_t abi_version;
  uint8_t module_identity_sha256[32];
  Sm3dlInitializeFnV1 initialize;
  Sm3dlRunFrameFnV1 run_frame;
  Sm3dlShutdownFnV1 shutdown;
  Sm3dlStateSizeFnV1 state_size;
  Sm3dlSaveStateFnV1 save_state;
  Sm3dlLoadStateFnV1 load_state;
  Sm3dlMapGuestMemoryFnV1 map_guest_memory;
  Sm3dlUnmapGuestMemoryFnV1 unmap_guest_memory;
} Sm3dlModuleApiV1;

typedef const Sm3dlModuleApiV1 *(
    SM3DL_ABI_CALL *Sm3dlQueryModuleApiV1)(uint32_t query_abi,
                                                 uint32_t runtime_abi);

#define SM3DL_MODULE_QUERY_SYMBOL_V1 "Sm3dlQueryModuleV1"

#ifdef __cplusplus
}
#endif

#endif
