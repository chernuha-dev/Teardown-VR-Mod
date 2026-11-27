// SPDX-License-Identifier: MIT
#include "tdvr_gpu_diagnostic.h"
#include "tdvr_engine_probe.h"
#include <d3d12.h>
#include <wrl/client.h>
#include <string>
#include <cwctype>
#include <iterator>
namespace {
bool read(const void* address,void* output,size_t bytes) {
    SIZE_T copied = 0;
    return address && ReadProcessMemory(GetCurrentProcess(),address,output,bytes,&copied) && copied == bytes;
}
bool development_process() {
    HMODULE self = nullptr;
    wchar_t module[32768]{},exe[32768]{},profile[32768]{};
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
        reinterpret_cast<LPCWSTR>(&TdvrReadGpuDiagnostic),&self)
        || !GetModuleFileNameW(self,module,static_cast<DWORD>(std::size(module)))
        || !GetModuleFileNameW(nullptr,exe,static_cast<DWORD>(std::size(exe)))
        || !GetEnvironmentVariableW(L"TDVR_DEV_PROFILE",profile,static_cast<DWORD>(std::size(profile)))) return false;
    std::wstring path(module),executable(exe);
    for (auto& c : path) c = static_cast<wchar_t>(std::towlower(c));
    for (auto& c : executable) c = static_cast<wchar_t>(std::towlower(c));
    const auto build = path.rfind(L"\\build\\");
    return build != std::wstring::npos && executable.find(path.substr(0,build)+L"\\local\\") == 0;
}
void name(const D3D12_AUTO_BREADCRUMB_NODE1& node,char (&output)[96]) {
    if (node.pCommandListDebugNameA) {
        for (size_t i = 0; i < 95; ++i)
            if (!read(node.pCommandListDebugNameA+i,&output[i],1) || !output[i]) return;
    } else if (node.pCommandListDebugNameW) {
        wchar_t wide[96]{};
        for (size_t i = 0; i < 95; ++i)
            if (!read(node.pCommandListDebugNameW+i,&wide[i],sizeof(wchar_t)) || !wide[i]) break;
        WideCharToMultiByte(CP_UTF8,0,wide,-1,output,96,nullptr,nullptr);
    }
}
}
HRESULT WINAPI TdvrReadGpuDiagnostic(TdvrGpuDiagnostic* output) {
    if (!output || output->size != sizeof(*output) || output->abi != 1) return E_INVALIDARG;
    if (!development_process()) return HRESULT_FROM_WIN32(ERROR_NOT_SUPPORTED);
    // Reuse the already-running, hash-gated engine probe. Its target observer
    // must have validated this process's Core before any device/DRED call here.
    const auto engine = GetModuleHandleW(L"tdvr_engine_probe.dll");
    using EngineStats = HRESULT (WINAPI*)(TdvrEngineStats*);
    using TargetStats = HRESULT (WINAPI*)(TdvrEngineTargetStats*);
    const auto get_engine = engine ? reinterpret_cast<EngineStats>(GetProcAddress(engine,"TdvrGetEngineStats")) : nullptr;
    const auto get_target = engine ? reinterpret_cast<TargetStats>(GetProcAddress(engine,"TdvrGetEngineTargetStats")) : nullptr;
    TdvrGpuDiagnostic report{sizeof(TdvrGpuDiagnostic),1};
    report.device_removed = report.dred_result = report.breadcrumb_result = report.page_fault_result = E_PENDING;
    TdvrEngineStats identity{sizeof(TdvrEngineStats),1};
    TdvrEngineTargetStats target{sizeof(TdvrEngineTargetStats),1};
    if (!get_engine || !get_target) return HRESULT_FROM_WIN32(ERROR_NOT_SUPPORTED);
    report.engine_result = get_engine(&identity); report.target_result = get_target(&target);
    if (FAILED(report.engine_result) || FAILED(report.target_result) || !identity.identity_matched || !identity.hook_installed
        || !target.valid_samples || !target.known_mask) return HRESULT_FROM_WIN32(ERROR_NOT_SUPPORTED);
    uintptr_t game = 0,scene = 0,renderer = 0,device = 0,table = 0,methods[38]{};
    const auto base = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    const auto core = GetModuleHandleW(L"D3D12Core.dll");
    if (!core || !read(reinterpret_cast<void*>(base+0xc50030),&game,sizeof(game)) || !game
        || !read(reinterpret_cast<void*>(game+0x48),&scene,sizeof(scene)) || !scene
        || !read(reinterpret_cast<void*>(scene+0x9c0),&renderer,sizeof(renderer)) || !renderer
        || !read(reinterpret_cast<void*>(renderer+0xe38),&device,sizeof(device)) || !device
        || !read(reinterpret_cast<void*>(device),&table,sizeof(table)) || !read(reinterpret_cast<void*>(table),methods,sizeof(methods))) return E_FAIL;
    for (const auto slot : {0,7,37}) {
        HMODULE owner = nullptr;
        if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            reinterpret_cast<LPCWSTR>(methods[slot]),&owner) || owner != core) return E_ACCESSDENIED;
    }
    auto* confirmed = reinterpret_cast<ID3D12Device*>(device);
    report.device_removed = confirmed->GetDeviceRemovedReason();
    Microsoft::WRL::ComPtr<ID3D12DeviceRemovedExtendedData1> dred;
    report.dred_result = confirmed->QueryInterface(IID_PPV_ARGS(&dred));
    if (SUCCEEDED(report.dred_result)) {
        D3D12_DRED_AUTO_BREADCRUMBS_OUTPUT1 crumbs{};
        report.breadcrumb_result = dred->GetAutoBreadcrumbsOutput1(&crumbs);
        const auto* pointer = crumbs.pHeadAutoBreadcrumbNode;
        while (SUCCEEDED(report.breadcrumb_result) && pointer && report.nodes < 16) {
            D3D12_AUTO_BREADCRUMB_NODE1 node{};
            if (!read(pointer,&node,sizeof(node))) { report.breadcrumb_result = E_FAIL; break; }
            auto& item = report.breadcrumbs[report.nodes++];
            item.count = node.BreadcrumbCount; item.previous_op = item.next_op = UINT32_MAX;
            read(node.pLastBreadcrumbValue,&item.completed,sizeof(item.completed)); name(node,item.name);
            D3D12_AUTO_BREADCRUMB_OP op{};
            if (node.pCommandHistory && item.completed && item.completed <= item.count
                && read(node.pCommandHistory+item.completed-1,&op,sizeof(op))) item.previous_op = op;
            if (node.pCommandHistory && item.completed < item.count
                && read(node.pCommandHistory+item.completed,&op,sizeof(op))) item.next_op = op;
            pointer = node.pNext;
        }
        report.truncated = pointer ? 1u : 0u;
        D3D12_DRED_PAGE_FAULT_OUTPUT1 fault{};
        report.page_fault_result = dred->GetPageFaultAllocationOutput1(&fault);
        if (SUCCEEDED(report.page_fault_result)) report.page_fault_address = fault.PageFaultVA;
    }
    *output = report; return S_OK;
}
