// libDirectXTexNetNative: a C ABI over DirectXTex for the managed Linux implementation of DirectXTexNet.
// Licence: MIT (same as DirectXTex and DirectXTexNet).
#pragma once
#include <cstdint>

#if defined(_WIN32)
#define DXTN_API extern "C" __declspec(dllexport)
#else
#define DXTN_API extern "C" __attribute__((visibility("default")))
#endif

// Layouts must match DirectXTexNetImpl.Linux/Native.cs (StructLayout.Sequential).
struct dxtn_meta
{
    uint64_t width, height, depth, arraySize, mipLevels;
    uint32_t miscFlags, miscFlags2;
    int32_t format;
    int32_t dimension;
};

struct dxtn_image
{
    uint64_t width, height;
    int32_t format;
    int32_t reserved;
    uint64_t rowPitch, slicePitch;
    uint8_t* pixels;
};

// Containers used for the WIC replacement (values = DirectXTexNet.WICCodecs).
enum dxtn_container : int32_t
{
    DXTN_BMP = 1, DXTN_JPEG = 2, DXTN_PNG = 3, DXTN_TIFF = 4, DXTN_GIF = 5, DXTN_WMP = 6, DXTN_ICO = 7, DXTN_HEIF = 8
};

typedef void (*dxtn_eval_fn)(const void* pixels, uint64_t width, uint64_t y);
typedef void (*dxtn_transform_fn)(void* outPixels, const void* inPixels, uint64_t width, uint64_t y);
