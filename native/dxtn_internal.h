#pragma once
#include <DirectXTex.h>
#include <new>
#include <vector>
#include "dxtn.h"

namespace dxtn
{
    DirectX::TexMetadata ToMeta(const dxtn_meta* m);
    void FromMeta(const DirectX::TexMetadata& t, dxtn_meta* m);
    DirectX::Image ToImage(const dxtn_image& i);
    std::vector<DirectX::Image> ToImages(const dxtn_image* imgs, uint64_t n);
    int32_t Out(HRESULT hr, DirectX::ScratchImage&& s, void** out);
    int32_t OutBlob(HRESULT hr, DirectX::Blob&& b, void** out);

    // C++ exceptions must not cross the C ABI into .NET (that aborts the process): every entry point that allocates
    // ends in `catch (...) { return dxtn::HrFromException(); }` (review 2026-12-21).
    inline int32_t HrFromException() noexcept
    {
        try { throw; }
        catch (const std::bad_alloc&) { return static_cast<int32_t>(0x8007000EL); } // E_OUTOFMEMORY
        catch (...) { return static_cast<int32_t>(0x80004005L); }                   // E_FAIL
    }
}
