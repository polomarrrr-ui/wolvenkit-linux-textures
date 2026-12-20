#pragma once
#include <DirectXTex.h>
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
}
