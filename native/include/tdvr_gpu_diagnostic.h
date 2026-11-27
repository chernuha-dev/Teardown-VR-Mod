#pragma once
// SPDX-License-Identifier: MIT
#include <windows.h>
#include <cstdint>
struct TdvrGpuBreadcrumb {
    uint32_t count, completed, previous_op, next_op;
    char name[96];
};
struct TdvrGpuDiagnostic {
    uint32_t size, abi;
    int32_t engine_result, target_result, device_removed, dred_result, breadcrumb_result, page_fault_result;
    uint32_t nodes, truncated;
    uint64_t page_fault_address;
    TdvrGpuBreadcrumb breadcrumbs[16];
};
static_assert(sizeof(TdvrGpuDiagnostic) == 1840);
#ifdef TDVR_GPU_DIAGNOSTIC_BUILD
#define TDVR_GPU_API __declspec(dllexport)
#else
#define TDVR_GPU_API __declspec(dllimport)
#endif
extern "C" TDVR_GPU_API HRESULT WINAPI TdvrReadGpuDiagnostic(TdvrGpuDiagnostic* output);
