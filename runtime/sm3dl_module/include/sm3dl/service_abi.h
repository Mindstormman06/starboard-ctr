#ifndef SM3DL_SERVICE_ABI_H
#define SM3DL_SERVICE_ABI_H

#include "sm3dl/module_abi.h"

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
  SM3DL_SERVICE_SCHEMA_V1 = 1,

  /* FourCC values are written in little-endian byte order. */
  SM3DL_SERVICE_KERNEL_V1 = 0x4E52454BU,     /* KERN */
  SM3DL_SERVICE_PICA_V1 = 0x41434950U,       /* PICA */
  SM3DL_SERVICE_AUDIO_V1 = 0x49445541U,      /* AUDI */
  SM3DL_SERVICE_FILESYSTEM_V1 = 0x53595346U, /* FSYS */
  SM3DL_SERVICE_INPUT_V1 = 0x33444948U,      /* HID3 */
  SM3DL_SERVICE_SCHEDULER_V1 = 0x44484353U,  /* SCHD */
};

typedef struct Sm3dlServiceRequestHeaderV1 {
  uint32_t struct_size;
  uint32_t schema_version;
} Sm3dlServiceRequestHeaderV1;

typedef struct Sm3dlServiceResponseHeaderV1 {
  uint32_t struct_size;
  uint32_t schema_version;
} Sm3dlServiceResponseHeaderV1;

typedef struct Sm3dlPayloadRangeV1 {
  uint32_t offset;
  uint32_t size;
} Sm3dlPayloadRangeV1;

typedef uint32_t Sm3dlKernelOperationV1;
enum {
  SM3DL_KERNEL_DISPATCH_SVC_V1 = 1,
};

typedef struct Sm3dlKernelSvcRequestV1 {
  Sm3dlServiceRequestHeaderV1 header;
  uint32_t svc_number;
  uint32_t argument_count;
  uint64_t arguments[8];
} Sm3dlKernelSvcRequestV1;

typedef struct Sm3dlKernelSvcResponseV1 {
  Sm3dlServiceResponseHeaderV1 header;
  int32_t result;
  uint32_t output_count;
  uint64_t outputs[8];
} Sm3dlKernelSvcResponseV1;

typedef uint32_t Sm3dlPicaOperationV1;
enum {
  SM3DL_PICA_WRITE_REGISTERS_V1 = 1,
  SM3DL_PICA_SUBMIT_GSP_COMMAND_V1 = 2,
  SM3DL_PICA_SET_FRAMEBUFFER_V1 = 3,
  SM3DL_PICA_SET_LCD_FORCE_BLACK_V1 = 4,
  SM3DL_PICA_TAKE_INTERRUPTS_V1 = 5,
  SM3DL_PICA_FLUSH_V1 = 6,
};

typedef struct Sm3dlPicaWriteRegistersRequestV1 {
  Sm3dlServiceRequestHeaderV1 header;
  uint32_t base_register;
  uint32_t register_count;
  Sm3dlPayloadRangeV1 values;
  Sm3dlPayloadRangeV1 masks;
} Sm3dlPicaWriteRegistersRequestV1;

typedef struct Sm3dlPicaWriteRegistersResponseV1 {
  Sm3dlServiceResponseHeaderV1 header;
} Sm3dlPicaWriteRegistersResponseV1;

typedef struct Sm3dlPicaSubmitGspCommandRequestV1 {
  Sm3dlServiceRequestHeaderV1 header;
  uint64_t frame_sequence;
  uint32_t control;
  uint32_t parameters[7];
  uint32_t command_word_count;
  uint32_t reserved;
  Sm3dlPayloadRangeV1 command_words;
} Sm3dlPicaSubmitGspCommandRequestV1;

typedef uint32_t Sm3dlPicaSubmissionFlagsV1;
enum {
  SM3DL_PICA_DISPLAY_TRANSFER_DEFERRED_V1 = 1U << 0U,
  SM3DL_PICA_MEMORY_FILL_DEFERRED_V1 = 1U << 1U,
  SM3DL_PICA_DISPLAY_TRANSFER_CPU_COPY_SUPPRESSED_V1 = 1U << 2U,
};

typedef struct Sm3dlPicaSubmitGspCommandResponseV1 {
  Sm3dlServiceResponseHeaderV1 header;
  uint64_t submission_id;
  Sm3dlPicaSubmissionFlagsV1 flags;
  uint32_t reserved;
} Sm3dlPicaSubmitGspCommandResponseV1;

typedef struct Sm3dlPicaSetFramebufferRequestV1 {
  Sm3dlServiceRequestHeaderV1 header;
  uint32_t screen;
  uint32_t active_buffer;
  uint32_t address_left;
  uint32_t address_right;
  uint32_t stride;
  uint32_t format;
  uint32_t shown_buffer;
  uint32_t reserved;
} Sm3dlPicaSetFramebufferRequestV1;

typedef struct Sm3dlPicaSetFramebufferResponseV1 {
  Sm3dlServiceResponseHeaderV1 header;
} Sm3dlPicaSetFramebufferResponseV1;

typedef struct Sm3dlPicaSetLcdForceBlackRequestV1 {
  Sm3dlServiceRequestHeaderV1 header;
  uint32_t force_black;
  uint32_t reserved;
} Sm3dlPicaSetLcdForceBlackRequestV1;

typedef struct Sm3dlPicaSetLcdForceBlackResponseV1 {
  Sm3dlServiceResponseHeaderV1 header;
} Sm3dlPicaSetLcdForceBlackResponseV1;

typedef struct Sm3dlPicaTakeInterruptsRequestV1 {
  Sm3dlServiceRequestHeaderV1 header;
} Sm3dlPicaTakeInterruptsRequestV1;

typedef struct Sm3dlPicaTakeInterruptsResponseV1 {
  Sm3dlServiceResponseHeaderV1 header;
  uint32_t interrupt_count;
  uint32_t reserved;
  Sm3dlPayloadRangeV1 interrupts;
} Sm3dlPicaTakeInterruptsResponseV1;

typedef struct Sm3dlPicaFlushRequestV1 {
  Sm3dlServiceRequestHeaderV1 header;
  uint64_t frame_sequence;
} Sm3dlPicaFlushRequestV1;

typedef struct Sm3dlPicaFlushResponseV1 {
  Sm3dlServiceResponseHeaderV1 header;
  uint64_t completed_submission_id;
} Sm3dlPicaFlushResponseV1;

typedef uint32_t Sm3dlAudioOperationV1;
enum {
  SM3DL_AUDIO_SUBMIT_PCM_V1 = 1,
  SM3DL_AUDIO_SET_STREAM_STATE_V1 = 2,
};

typedef uint32_t Sm3dlAudioSampleFormatV1;
enum {
  SM3DL_AUDIO_S16_V1 = 1,
  SM3DL_AUDIO_F32_V1 = 2,
};

typedef uint32_t Sm3dlAudioStreamStateV1;
enum {
  SM3DL_AUDIO_STREAM_STOPPED_V1 = 0,
  SM3DL_AUDIO_STREAM_PLAYING_V1 = 1,
  SM3DL_AUDIO_STREAM_PAUSED_V1 = 2,
};

typedef struct Sm3dlAudioSubmitPcmRequestV1 {
  Sm3dlServiceRequestHeaderV1 header;
  uint32_t stream_id;
  Sm3dlAudioSampleFormatV1 sample_format;
  uint32_t channel_count;
  uint32_t sample_rate_hz;
  uint32_t frame_count;
  uint32_t reserved;
  Sm3dlPayloadRangeV1 samples;
} Sm3dlAudioSubmitPcmRequestV1;

typedef struct Sm3dlAudioSubmitPcmResponseV1 {
  Sm3dlServiceResponseHeaderV1 header;
  uint32_t accepted_frame_count;
  uint32_t queued_frame_count;
} Sm3dlAudioSubmitPcmResponseV1;

typedef struct Sm3dlAudioSetStreamStateRequestV1 {
  Sm3dlServiceRequestHeaderV1 header;
  uint32_t stream_id;
  Sm3dlAudioStreamStateV1 state;
} Sm3dlAudioSetStreamStateRequestV1;

typedef struct Sm3dlAudioSetStreamStateResponseV1 {
  Sm3dlServiceResponseHeaderV1 header;
} Sm3dlAudioSetStreamStateResponseV1;

typedef uint32_t Sm3dlFilesystemOperationV1;
enum {
  SM3DL_FILESYSTEM_OPEN_V1 = 1,
  SM3DL_FILESYSTEM_READ_V1 = 2,
  SM3DL_FILESYSTEM_WRITE_V1 = 3,
  SM3DL_FILESYSTEM_CLOSE_V1 = 4,
  SM3DL_FILESYSTEM_STAT_V1 = 5,
  SM3DL_FILESYSTEM_RESIZE_V1 = 6,
  SM3DL_FILESYSTEM_REMOVE_FILE_V1 = 7,
};

typedef uint32_t Sm3dlFilesystemRootV1;
enum {
  SM3DL_FILESYSTEM_CONTENT_V1 = 1,
  SM3DL_FILESYSTEM_SAVE_V1 = 2,
};

typedef uint32_t Sm3dlFilesystemOpenFlagsV1;
/* Additive operation; existing request layouts and title ABI remain unchanged. */
typedef struct Sm3dlFilesystemRemoveFileRequestV1 {
  Sm3dlServiceRequestHeaderV1 header;
  Sm3dlFilesystemRootV1 root;
  uint32_t reserved;
  Sm3dlPayloadRangeV1 utf8_path;
} Sm3dlFilesystemRemoveFileRequestV1;

typedef struct Sm3dlFilesystemRemoveFileResponseV1 {
  Sm3dlServiceResponseHeaderV1 header;
  uint32_t removed;
  uint32_t reserved;
} Sm3dlFilesystemRemoveFileResponseV1;

enum {
  SM3DL_FILESYSTEM_OPEN_READ_V1 = 1U << 0U,
  SM3DL_FILESYSTEM_OPEN_WRITE_V1 = 1U << 1U,
  SM3DL_FILESYSTEM_OPEN_CREATE_V1 = 1U << 2U,
  SM3DL_FILESYSTEM_OPEN_TRUNCATE_V1 = 1U << 3U,
};

typedef struct Sm3dlFilesystemOpenRequestV1 {
  Sm3dlServiceRequestHeaderV1 header;
  Sm3dlFilesystemRootV1 root;
  Sm3dlFilesystemOpenFlagsV1 flags;
  Sm3dlPayloadRangeV1 utf8_path;
} Sm3dlFilesystemOpenRequestV1;

typedef struct Sm3dlFilesystemOpenResponseV1 {
  Sm3dlServiceResponseHeaderV1 header;
  uint64_t handle;
  uint64_t size;
} Sm3dlFilesystemOpenResponseV1;

typedef struct Sm3dlFilesystemReadRequestV1 {
  Sm3dlServiceRequestHeaderV1 header;
  uint64_t handle;
  uint64_t offset;
  uint32_t requested_size;
  uint32_t reserved;
} Sm3dlFilesystemReadRequestV1;

typedef struct Sm3dlFilesystemReadResponseV1 {
  Sm3dlServiceResponseHeaderV1 header;
  uint32_t returned_size;
  uint32_t end_of_file;
  Sm3dlPayloadRangeV1 data;
} Sm3dlFilesystemReadResponseV1;

typedef struct Sm3dlFilesystemWriteRequestV1 {
  Sm3dlServiceRequestHeaderV1 header;
  uint64_t handle;
  uint64_t offset;
  Sm3dlPayloadRangeV1 data;
} Sm3dlFilesystemWriteRequestV1;

typedef struct Sm3dlFilesystemWriteResponseV1 {
  Sm3dlServiceResponseHeaderV1 header;
  uint32_t written_size;
  uint32_t reserved;
} Sm3dlFilesystemWriteResponseV1;

typedef struct Sm3dlFilesystemCloseRequestV1 {
  Sm3dlServiceRequestHeaderV1 header;
  uint64_t handle;
} Sm3dlFilesystemCloseRequestV1;

typedef struct Sm3dlFilesystemCloseResponseV1 {
  Sm3dlServiceResponseHeaderV1 header;
} Sm3dlFilesystemCloseResponseV1;

typedef struct Sm3dlFilesystemStatRequestV1 {
  Sm3dlServiceRequestHeaderV1 header;
  Sm3dlFilesystemRootV1 root;
  uint32_t reserved;
  Sm3dlPayloadRangeV1 utf8_path;
} Sm3dlFilesystemStatRequestV1;

typedef struct Sm3dlFilesystemStatResponseV1 {
  Sm3dlServiceResponseHeaderV1 header;
  uint64_t size;
  uint64_t modified_time_ns;
  uint32_t flags;
  uint32_t reserved;
} Sm3dlFilesystemStatResponseV1;

typedef uint32_t Sm3dlFilesystemStatFlagsV1;
enum {
  SM3DL_FILESYSTEM_STAT_REGULAR_FILE_V1 = 1U << 0U,
  SM3DL_FILESYSTEM_STAT_DIRECTORY_V1 = 1U << 1U,
};

typedef struct Sm3dlFilesystemResizeRequestV1 {
  Sm3dlServiceRequestHeaderV1 header;
  uint64_t handle;
  uint64_t size;
} Sm3dlFilesystemResizeRequestV1;

typedef struct Sm3dlFilesystemResizeResponseV1 {
  Sm3dlServiceResponseHeaderV1 header;
} Sm3dlFilesystemResizeResponseV1;

typedef uint32_t Sm3dlInputOperationV1;
enum {
  SM3DL_INPUT_READ_STATE_V1 = 1,
};

/*
 * The abstract 3DS control surface has exactly one route for every native
 * digital channel. Values intentionally match the native HID bit layout so a
 * game module can project them without a title-specific host convention.
 */
typedef uint64_t Sm3dlInputButtonsV1;
enum {
  SM3DL_INPUT_BUTTON_A_V1 = 1U << 0U,
  SM3DL_INPUT_BUTTON_B_V1 = 1U << 1U,
  SM3DL_INPUT_BUTTON_SELECT_V1 = 1U << 2U,
  SM3DL_INPUT_BUTTON_START_V1 = 1U << 3U,
  SM3DL_INPUT_BUTTON_DPAD_RIGHT_V1 = 1U << 4U,
  SM3DL_INPUT_BUTTON_DPAD_LEFT_V1 = 1U << 5U,
  SM3DL_INPUT_BUTTON_DPAD_UP_V1 = 1U << 6U,
  SM3DL_INPUT_BUTTON_DPAD_DOWN_V1 = 1U << 7U,
  SM3DL_INPUT_BUTTON_R_V1 = 1U << 8U,
  SM3DL_INPUT_BUTTON_L_V1 = 1U << 9U,
  SM3DL_INPUT_BUTTON_X_V1 = 1U << 10U,
  SM3DL_INPUT_BUTTON_Y_V1 = 1U << 11U,
  SM3DL_INPUT_BUTTON_DEBUG_V1 = 1U << 12U,
  SM3DL_INPUT_BUTTON_GPIO14_V1 = 1U << 13U,
  SM3DL_INPUT_BUTTON_ZL_V1 = 1U << 14U,
  SM3DL_INPUT_BUTTON_ZR_V1 = 1U << 15U,
  SM3DL_INPUT_BUTTON_MASK_V1 = 0xFFFFU,
};

typedef struct Sm3dlInputReadStateRequestV1 {
  Sm3dlServiceRequestHeaderV1 header;
  uint32_t player_index;
  uint32_t reserved;
} Sm3dlInputReadStateRequestV1;

typedef uint32_t Sm3dlInputStateFlagsV1;
enum {
  SM3DL_INPUT_TOUCH_VALID_V1 = 1U << 0U,
  SM3DL_INPUT_GYROSCOPE_VALID_V1 = 1U << 1U,
  SM3DL_INPUT_ACCELEROMETER_VALID_V1 = 1U << 2U,
  SM3DL_INPUT_TOUCH_PRESSED_V1 = 1U << 3U,
};

typedef struct Sm3dlInputReadStateResponseV1 {
  Sm3dlServiceResponseHeaderV1 header;
  uint64_t sample_sequence;
  uint64_t buttons;
  float left_stick_x;
  float left_stick_y;
  float right_stick_x;
  float right_stick_y;
  float touch_x;
  float touch_y;
  float gyroscope_x;
  float gyroscope_y;
  float gyroscope_z;
  float accelerometer_x;
  float accelerometer_y;
  float accelerometer_z;
  Sm3dlInputStateFlagsV1 flags;
  uint32_t reserved;
} Sm3dlInputReadStateResponseV1;

typedef uint32_t Sm3dlSchedulerOperationV1;
enum {
  SM3DL_SCHEDULER_YIELD_V1 = 1,
};

typedef uint32_t Sm3dlSchedulerYieldReasonV1;
enum {
  SM3DL_SCHEDULER_YIELD_COOPERATIVE_V1 = 1,
  SM3DL_SCHEDULER_YIELD_WAIT_EVENT_V1 = 2,
  SM3DL_SCHEDULER_YIELD_WAIT_DEADLINE_V1 = 3,
};

typedef struct Sm3dlSchedulerYieldRequestV1 {
  Sm3dlServiceRequestHeaderV1 header;
  uint64_t thread_token;
  uint64_t deadline_ns;
  Sm3dlSchedulerYieldReasonV1 reason;
  uint32_t reserved;
} Sm3dlSchedulerYieldRequestV1;

typedef struct Sm3dlSchedulerYieldResponseV1 {
  Sm3dlServiceResponseHeaderV1 header;
  uint64_t resume_time_ns;
  uint32_t interrupted;
  uint32_t reserved;
} Sm3dlSchedulerYieldResponseV1;

#ifdef __cplusplus
}
#endif

#endif
