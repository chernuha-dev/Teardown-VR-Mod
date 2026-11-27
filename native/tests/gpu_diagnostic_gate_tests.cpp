// SPDX-License-Identifier: MIT
#include "tdvr_gpu_diagnostic.h"
int main() {
    TdvrGpuDiagnostic report{};
    if (TdvrReadGpuDiagnostic(nullptr) != E_INVALIDARG || TdvrReadGpuDiagnostic(&report) != E_INVALIDARG) return 1;
    report.size = sizeof(report); report.abi = 1;
    return TdvrReadGpuDiagnostic(&report) == HRESULT_FROM_WIN32(ERROR_NOT_SUPPORTED) ? 0 : 1;
}
