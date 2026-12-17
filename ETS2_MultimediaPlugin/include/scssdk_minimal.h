#pragma once
#include <cstdint>

#ifdef _WIN32
#define SCSAPI_CALL __stdcall
#define SCSAPI_RESULT int32_t
#else
#define SCSAPI_CALL
#define SCSAPI_RESULT int32_t
#endif

#define SCS_RESULT_ok 0
#define SCS_RESULT_generic_error -1
#define SCS_MAKE_VERSION(major, minor) (((major) << 16) | (minor))
#define SCS_TELEMETRY_VERSION_1_00 SCS_MAKE_VERSION(1, 0)
#define SCS_TELEMETRY_VERSION_1_01 SCS_MAKE_VERSION(1, 1)

typedef uint32_t scs_u32_t;
typedef int32_t scs_s32_t;
typedef uint64_t scs_u64_t;
typedef const char* scs_string_t;
typedef void* scs_context_t;

typedef struct {
    scs_u32_t version;
} scs_sdk_init_params_t;

typedef struct {
    scs_string_t game_id;
    scs_u32_t game_version;
    scs_u32_t telemetry_version;
} scs_telemetry_init_params_v100_t;

typedef scs_telemetry_init_params_v100_t scs_telemetry_init_params_t;

extern "C" {
    __declspec(dllexport) SCSAPI_RESULT SCSAPI_CALL scs_telemetry_init(
        const scs_u32_t version,
        const scs_telemetry_init_params_t* const params
    );
    __declspec(dllexport) void SCSAPI_CALL scs_telemetry_shutdown(void);
}
