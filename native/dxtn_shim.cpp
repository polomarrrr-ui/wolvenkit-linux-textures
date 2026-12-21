// libDirectXTexNetNative: C ABI over DirectXTex (everything except the WIC replacement, see dxtn_wic.cpp).
// Licence: MIT.
#include <cstring>
#include <new>
#include <vector>
#ifdef _OPENMP
#include <omp.h>
#endif

#include "dxtn_internal.h"

using namespace DirectX;

namespace dxtn
{
    TexMetadata ToMeta(const dxtn_meta* m)
    {
        TexMetadata t{};
        t.width = static_cast<size_t>(m->width);
        t.height = static_cast<size_t>(m->height);
        t.depth = static_cast<size_t>(m->depth);
        t.arraySize = static_cast<size_t>(m->arraySize);
        t.mipLevels = static_cast<size_t>(m->mipLevels);
        t.miscFlags = m->miscFlags;
        t.miscFlags2 = m->miscFlags2;
        t.format = static_cast<DXGI_FORMAT>(m->format);
        t.dimension = static_cast<TEX_DIMENSION>(m->dimension);
        return t;
    }

    void FromMeta(const TexMetadata& t, dxtn_meta* m)
    {
        if (!m) return;
        m->width = t.width; m->height = t.height; m->depth = t.depth;
        m->arraySize = t.arraySize; m->mipLevels = t.mipLevels;
        m->miscFlags = t.miscFlags; m->miscFlags2 = t.miscFlags2;
        m->format = static_cast<int32_t>(t.format);
        m->dimension = static_cast<int32_t>(t.dimension);
    }

    Image ToImage(const dxtn_image& i)
    {
        Image o{};
        o.width = static_cast<size_t>(i.width);
        o.height = static_cast<size_t>(i.height);
        o.format = static_cast<DXGI_FORMAT>(i.format);
        o.rowPitch = static_cast<size_t>(i.rowPitch);
        o.slicePitch = static_cast<size_t>(i.slicePitch);
        o.pixels = i.pixels;
        return o;
    }

    std::vector<Image> ToImages(const dxtn_image* imgs, uint64_t n)
    {
        std::vector<Image> v;
        v.reserve(static_cast<size_t>(n));
        for (uint64_t k = 0; k < n; ++k) v.push_back(ToImage(imgs[k]));
        return v;
    }

    // Hands a filled ScratchImage to the caller as an opaque handle.
    int32_t Out(HRESULT hr, ScratchImage&& s, void** out)
    {
        *out = nullptr;
        if (FAILED(hr)) return hr;
        auto p = new (std::nothrow) ScratchImage(std::move(s));
        if (!p) return E_OUTOFMEMORY;
        *out = p;
        return S_OK;
    }

    int32_t OutBlob(HRESULT hr, Blob&& b, void** out)
    {
        *out = nullptr;
        if (FAILED(hr)) return hr;
        auto p = new (std::nothrow) Blob(std::move(b));
        if (!p) return E_OUTOFMEMORY;
        *out = p;
        return S_OK;
    }
}

using namespace dxtn;

#define IMGS(imgs, n) auto _v = ToImages(imgs, n); const Image* _p = _v.data()

// ---------------------------------------------------------------- library info
DXTN_API int32_t dxtn_version() { return 1; }

DXTN_API void dxtn_set_omp_max_threads(int32_t n)
{
#ifdef _OPENMP
    if (n > 0) omp_set_num_threads(n);
#else
    (void)n;
#endif
}

// ---------------------------------------------------------------- blobs
DXTN_API void dxtn_blob_delete(void* b) { delete static_cast<Blob*>(b); }
DXTN_API uint8_t* dxtn_blob_ptr(void* b) { return static_cast<uint8_t*>(static_cast<Blob*>(b)->GetBufferPointer()); }
DXTN_API uint64_t dxtn_blob_size(void* b) { return static_cast<Blob*>(b)->GetBufferSize(); }

// ---------------------------------------------------------------- scratch images
DXTN_API void dxtn_scratch_delete(void* h) { delete static_cast<ScratchImage*>(h); }

DXTN_API void dxtn_scratch_query(void* h, dxtn_meta* meta, uint64_t* nimages, uint8_t** pixels, uint64_t* pixelsSize)
{
    auto s = static_cast<ScratchImage*>(h);
    FromMeta(s->GetMetadata(), meta);
    if (nimages) *nimages = s->GetImageCount();
    if (pixels) *pixels = s->GetPixels();
    if (pixelsSize) *pixelsSize = s->GetPixelsSize();
}

DXTN_API uint64_t dxtn_scratch_images(void* h, dxtn_image* out, uint64_t capacity)
{
    auto s = static_cast<ScratchImage*>(h);
    const Image* imgs = s->GetImages();
    const size_t n = s->GetImageCount();
    for (size_t k = 0; k < n && k < capacity; ++k)
    {
        out[k].width = imgs[k].width; out[k].height = imgs[k].height;
        out[k].format = static_cast<int32_t>(imgs[k].format); out[k].reserved = 0;
        out[k].rowPitch = imgs[k].rowPitch; out[k].slicePitch = imgs[k].slicePitch;
        out[k].pixels = imgs[k].pixels;
    }
    return n;
}

DXTN_API int32_t dxtn_scratch_override_format(void* h, int32_t fmt)
try
{
    return static_cast<ScratchImage*>(h)->OverrideFormat(static_cast<DXGI_FORMAT>(fmt)) ? 1 : 0;
}
catch (...) { return HrFromException(); }

DXTN_API int32_t dxtn_scratch_is_alpha_all_opaque(void* h)
try
{
    return static_cast<ScratchImage*>(h)->IsAlphaAllOpaque() ? 1 : 0;
}
catch (...) { return HrFromException(); }

DXTN_API int32_t dxtn_initialize(const dxtn_meta* meta, uint32_t cp, void** out)
try
{
    ScratchImage s;
    return Out(s.Initialize(ToMeta(meta), static_cast<CP_FLAGS>(cp)), std::move(s), out);
}
catch (...) { return HrFromException(); }

DXTN_API int32_t dxtn_init_from_image(const dxtn_image* img, int32_t allow1D, uint32_t cp, void** out)
try
{
    ScratchImage s;
    return Out(s.InitializeFromImage(ToImage(*img), allow1D != 0, static_cast<CP_FLAGS>(cp)), std::move(s), out);
}
catch (...) { return HrFromException(); }

DXTN_API int32_t dxtn_init_array_from_images(const dxtn_image* imgs, uint64_t n, int32_t allow1D, uint32_t cp, void** out)
try
{
    IMGS(imgs, n);
    ScratchImage s;
    return Out(s.InitializeArrayFromImages(_p, static_cast<size_t>(n), allow1D != 0, static_cast<CP_FLAGS>(cp)), std::move(s), out);
}
catch (...) { return HrFromException(); }

DXTN_API int32_t dxtn_init_cube_from_images(const dxtn_image* imgs, uint64_t n, uint32_t cp, void** out)
try
{
    IMGS(imgs, n);
    ScratchImage s;
    return Out(s.InitializeCubeFromImages(_p, static_cast<size_t>(n), static_cast<CP_FLAGS>(cp)), std::move(s), out);
}
catch (...) { return HrFromException(); }

DXTN_API int32_t dxtn_init_3d_from_images(const dxtn_image* imgs, uint64_t depth, uint32_t cp, void** out)
try
{
    IMGS(imgs, depth);
    ScratchImage s;
    return Out(s.Initialize3DFromImages(_p, static_cast<size_t>(depth), static_cast<CP_FLAGS>(cp)), std::move(s), out);
}
catch (...) { return HrFromException(); }

// ---------------------------------------------------------------- DDS / HDR / TGA
DXTN_API int32_t dxtn_get_metadata_dds(const uint8_t* src, uint64_t size, uint32_t flags, dxtn_meta* meta)
try
{
    TexMetadata m{};
    HRESULT hr = GetMetadataFromDDSMemory(src, static_cast<size_t>(size), static_cast<DDS_FLAGS>(flags), m);
    if (SUCCEEDED(hr)) FromMeta(m, meta);
    return hr;
}
catch (...) { return HrFromException(); }

DXTN_API int32_t dxtn_get_metadata_hdr(const uint8_t* src, uint64_t size, dxtn_meta* meta)
try
{
    TexMetadata m{};
    HRESULT hr = GetMetadataFromHDRMemory(src, static_cast<size_t>(size), m);
    if (SUCCEEDED(hr)) FromMeta(m, meta);
    return hr;
}
catch (...) { return HrFromException(); }

DXTN_API int32_t dxtn_get_metadata_tga(const uint8_t* src, uint64_t size, dxtn_meta* meta)
try
{
    TexMetadata m{};
    HRESULT hr = GetMetadataFromTGAMemory(src, static_cast<size_t>(size), TGA_FLAGS_NONE, m);
    if (SUCCEEDED(hr)) FromMeta(m, meta);
    return hr;
}
catch (...) { return HrFromException(); }

DXTN_API int32_t dxtn_load_dds(const uint8_t* src, uint64_t size, uint32_t flags, dxtn_meta* meta, void** out)
try
{
    ScratchImage s; TexMetadata m{};
    HRESULT hr = LoadFromDDSMemory(src, static_cast<size_t>(size), static_cast<DDS_FLAGS>(flags), &m, s);
    if (SUCCEEDED(hr)) FromMeta(m, meta);
    return Out(hr, std::move(s), out);
}
catch (...) { return HrFromException(); }

DXTN_API int32_t dxtn_load_hdr(const uint8_t* src, uint64_t size, dxtn_meta* meta, void** out)
try
{
    ScratchImage s; TexMetadata m{};
    HRESULT hr = LoadFromHDRMemory(src, static_cast<size_t>(size), &m, s);
    if (SUCCEEDED(hr)) FromMeta(m, meta);
    return Out(hr, std::move(s), out);
}
catch (...) { return HrFromException(); }

DXTN_API int32_t dxtn_load_tga(const uint8_t* src, uint64_t size, dxtn_meta* meta, void** out)
try
{
    ScratchImage s; TexMetadata m{};
    HRESULT hr = LoadFromTGAMemory(src, static_cast<size_t>(size), TGA_FLAGS_NONE, &m, s);
    if (SUCCEEDED(hr)) FromMeta(m, meta);
    return Out(hr, std::move(s), out);
}
catch (...) { return HrFromException(); }

DXTN_API int32_t dxtn_save_dds(const dxtn_image* imgs, uint64_t n, const dxtn_meta* meta, uint32_t flags, void** blob)
try
{
    IMGS(imgs, n);
    Blob b;
    return OutBlob(SaveToDDSMemory(_p, static_cast<size_t>(n), ToMeta(meta), static_cast<DDS_FLAGS>(flags), b), std::move(b), blob);
}
catch (...) { return HrFromException(); }

DXTN_API int32_t dxtn_save_hdr(const dxtn_image* img, void** blob)
try
{
    Blob b;
    return OutBlob(SaveToHDRMemory(ToImage(*img), b), std::move(b), blob);
}
catch (...) { return HrFromException(); }

DXTN_API int32_t dxtn_save_tga(const dxtn_image* img, void** blob)
try
{
    Blob b;
    return OutBlob(SaveToTGAMemory(ToImage(*img), TGA_FLAGS_NONE, b, nullptr), std::move(b), blob);
}
catch (...) { return HrFromException(); }

// ---------------------------------------------------------------- image operations
// "single" != 0 calls DirectXTex's single-image overload with imgs[0] (meta ignored).

DXTN_API int32_t dxtn_flip_rotate(const dxtn_image* imgs, uint64_t n, const dxtn_meta* meta, int32_t single, uint32_t flags, void** out)
try
{
    IMGS(imgs, n); ScratchImage s;
    HRESULT hr = single ? FlipRotate(_p[0], static_cast<TEX_FR_FLAGS>(flags), s)
                        : FlipRotate(_p, static_cast<size_t>(n), ToMeta(meta), static_cast<TEX_FR_FLAGS>(flags), s);
    return Out(hr, std::move(s), out);
}
catch (...) { return HrFromException(); }

DXTN_API int32_t dxtn_resize(const dxtn_image* imgs, uint64_t n, const dxtn_meta* meta, int32_t single, uint64_t w, uint64_t h, uint32_t filter, void** out)
try
{
    IMGS(imgs, n); ScratchImage s;
    HRESULT hr = single ? Resize(_p[0], static_cast<size_t>(w), static_cast<size_t>(h), static_cast<TEX_FILTER_FLAGS>(filter), s)
                        : Resize(_p, static_cast<size_t>(n), ToMeta(meta), static_cast<size_t>(w), static_cast<size_t>(h), static_cast<TEX_FILTER_FLAGS>(filter), s);
    return Out(hr, std::move(s), out);
}
catch (...) { return HrFromException(); }

// TEX_FILTER_FORCE_WIC: on Windows DirectXTex converts through a WIC format converter. WIC is colour-space agnostic between
// integer formats (R8G8B8A8_UNORM <-> R8G8B8A8_UNORM_SRGB keeps the values) and treats float as linear scRGB and integer as
// sRGB (float <-> integer applies the sRGB curve). DirectXTex's own converter instead converts UNORM <-> UNORM_SRGB, so
// WolvenKit's gamma step (SaveToXBM: Convert(MakeSRGB(fmt), FORCE_WIC)) brightened sRGB textures on Linux only.
// DirectXTex only takes the WIC path when both formats have a WIC pixel format (UseWICConversion -> DXGIToWIC, checked
// before FORCE_WIC) and, for the multi-image overload, the image is not premultiplied. Other pairs run DirectXTex's own
// converter on Windows too, so their flags must be left alone (review 2026-12-21, F2).
static bool IsWicFormat(DXGI_FORMAT f)
{
    switch (f)
    {
    case DXGI_FORMAT_R32G32B32A32_FLOAT: case DXGI_FORMAT_R16G16B16A16_FLOAT: case DXGI_FORMAT_R16G16B16A16_UNORM:
    case DXGI_FORMAT_R8G8B8A8_UNORM: case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:
    case DXGI_FORMAT_B8G8R8A8_UNORM: case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB:
    case DXGI_FORMAT_B8G8R8X8_UNORM: case DXGI_FORMAT_B8G8R8X8_UNORM_SRGB:
    case DXGI_FORMAT_R10G10B10_XR_BIAS_A2_UNORM: case DXGI_FORMAT_R10G10B10A2_UNORM:
    case DXGI_FORMAT_B5G5R5A1_UNORM: case DXGI_FORMAT_B5G6R5_UNORM:
    case DXGI_FORMAT_R32_FLOAT: case DXGI_FORMAT_D32_FLOAT: case DXGI_FORMAT_R16_FLOAT:
    case DXGI_FORMAT_R16_UNORM: case DXGI_FORMAT_D16_UNORM: case DXGI_FORMAT_R8_UNORM:
    case DXGI_FORMAT_A8_UNORM: case DXGI_FORMAT_R1_UNORM:
    case DXGI_FORMAT_R32G32B32_FLOAT: // WIC2 (Windows 8 and later)
        return true;
    default:
        return false;
    }
}

static uint32_t EmulateWicConvertFlags(DXGI_FORMAT src, DXGI_FORMAT dst, uint32_t filter, bool premultiplied)
{
    if (!(filter & TEX_FILTER_FORCE_WIC)) return filter;
    if ((filter & TEX_FILTER_FORCE_NON_WIC) || premultiplied || !IsWicFormat(src) || !IsWicFormat(dst))
        return filter & ~static_cast<uint32_t>(TEX_FILTER_FORCE_WIC);  // Windows: plain DirectXTex converter, caller's flags
    filter &= ~static_cast<uint32_t>(TEX_FILTER_FORCE_WIC | TEX_FILTER_SRGB);
    const bool fs = FormatDataType(src) == FORMAT_TYPE_FLOAT, fd = FormatDataType(dst) == FORMAT_TYPE_FLOAT;
    if (!fs && !fd) filter |= TEX_FILTER_SRGB;            // both treated alike: no curve
    else if (fs && !fd) filter |= TEX_FILTER_SRGB_OUT;    // scRGB -> sRGB integer
    else if (!fs && fd) filter |= TEX_FILTER_SRGB_IN;     // sRGB integer -> scRGB
    return filter;
}

DXTN_API int32_t dxtn_convert(const dxtn_image* imgs, uint64_t n, const dxtn_meta* meta, int32_t single, int32_t fmt, uint32_t filter, float threshold, void** out)
try
{
    IMGS(imgs, n); ScratchImage s;
    if (n > 0)
    {
        const bool pm = !single && meta && (meta->miscFlags2 & TEX_MISC2_ALPHA_MODE_MASK) == TEX_ALPHA_MODE_PREMULTIPLIED;
        filter = EmulateWicConvertFlags(_p[0].format, static_cast<DXGI_FORMAT>(fmt), filter, pm);
    }
    HRESULT hr = single ? Convert(_p[0], static_cast<DXGI_FORMAT>(fmt), static_cast<TEX_FILTER_FLAGS>(filter), threshold, s)
                        : Convert(_p, static_cast<size_t>(n), ToMeta(meta), static_cast<DXGI_FORMAT>(fmt), static_cast<TEX_FILTER_FLAGS>(filter), threshold, s);
    return Out(hr, std::move(s), out);
}
catch (...) { return HrFromException(); }

DXTN_API int32_t dxtn_convert_single_plane(const dxtn_image* imgs, uint64_t n, const dxtn_meta* meta, int32_t single, void** out)
try
{
    IMGS(imgs, n); ScratchImage s;
    HRESULT hr = single ? ConvertToSinglePlane(_p[0], s) : ConvertToSinglePlane(_p, static_cast<size_t>(n), ToMeta(meta), s);
    return Out(hr, std::move(s), out);
}
catch (...) { return HrFromException(); }

DXTN_API int32_t dxtn_generate_mipmaps(const dxtn_image* imgs, uint64_t n, const dxtn_meta* meta, int32_t single, uint32_t filter, uint64_t levels, int32_t allow1D, void** out)
try
{
    IMGS(imgs, n); ScratchImage s;
    HRESULT hr = single ? GenerateMipMaps(_p[0], static_cast<TEX_FILTER_FLAGS>(filter), static_cast<size_t>(levels), s, allow1D != 0)
                        : GenerateMipMaps(_p, static_cast<size_t>(n), ToMeta(meta), static_cast<TEX_FILTER_FLAGS>(filter), static_cast<size_t>(levels), s);
    return Out(hr, std::move(s), out);
}
catch (...) { return HrFromException(); }

// single != 0: imgs = "depth" base images (GenerateMipMaps3D(baseImages, depth, ...)).
DXTN_API int32_t dxtn_generate_mipmaps_3d(const dxtn_image* imgs, uint64_t n, const dxtn_meta* meta, int32_t single, uint32_t filter, uint64_t levels, void** out)
try
{
    IMGS(imgs, n); ScratchImage s;
    HRESULT hr = single ? GenerateMipMaps3D(_p, static_cast<size_t>(n), static_cast<TEX_FILTER_FLAGS>(filter), static_cast<size_t>(levels), s)
                        : GenerateMipMaps3D(_p, static_cast<size_t>(n), ToMeta(meta), static_cast<TEX_FILTER_FLAGS>(filter), static_cast<size_t>(levels), s);
    return Out(hr, std::move(s), out);
}
catch (...) { return HrFromException(); }

DXTN_API int32_t dxtn_premultiply_alpha(const dxtn_image* imgs, uint64_t n, const dxtn_meta* meta, int32_t single, uint32_t flags, void** out)
try
{
    IMGS(imgs, n); ScratchImage s;
    HRESULT hr = single ? PremultiplyAlpha(_p[0], static_cast<TEX_PMALPHA_FLAGS>(flags), s)
                        : PremultiplyAlpha(_p, static_cast<size_t>(n), ToMeta(meta), static_cast<TEX_PMALPHA_FLAGS>(flags), s);
    return Out(hr, std::move(s), out);
}
catch (...) { return HrFromException(); }

DXTN_API int32_t dxtn_compress(const dxtn_image* imgs, uint64_t n, const dxtn_meta* meta, int32_t single, int32_t fmt, uint32_t flags, float threshold, void** out)
try
{
    IMGS(imgs, n); ScratchImage s;
    HRESULT hr = single ? Compress(_p[0], static_cast<DXGI_FORMAT>(fmt), static_cast<TEX_COMPRESS_FLAGS>(flags), threshold, s)
                        : Compress(_p, static_cast<size_t>(n), ToMeta(meta), static_cast<DXGI_FORMAT>(fmt), static_cast<TEX_COMPRESS_FLAGS>(flags), threshold, s);
    return Out(hr, std::move(s), out);
}
catch (...) { return HrFromException(); }

DXTN_API int32_t dxtn_decompress(const dxtn_image* imgs, uint64_t n, const dxtn_meta* meta, int32_t single, int32_t fmt, void** out)
try
{
    IMGS(imgs, n); ScratchImage s;
    HRESULT hr = single ? Decompress(_p[0], static_cast<DXGI_FORMAT>(fmt), s)
                        : Decompress(_p, static_cast<size_t>(n), ToMeta(meta), static_cast<DXGI_FORMAT>(fmt), s);
    return Out(hr, std::move(s), out);
}
catch (...) { return HrFromException(); }

DXTN_API int32_t dxtn_compute_normal_map(const dxtn_image* imgs, uint64_t n, const dxtn_meta* meta, int32_t single, uint32_t flags, float amplitude, int32_t fmt, void** out)
try
{
    IMGS(imgs, n); ScratchImage s;
    HRESULT hr = single ? ComputeNormalMap(_p[0], static_cast<CNMAP_FLAGS>(flags), amplitude, static_cast<DXGI_FORMAT>(fmt), s)
                        : ComputeNormalMap(_p, static_cast<size_t>(n), ToMeta(meta), static_cast<CNMAP_FLAGS>(flags), amplitude, static_cast<DXGI_FORMAT>(fmt), s);
    return Out(hr, std::move(s), out);
}
catch (...) { return HrFromException(); }

DXTN_API int32_t dxtn_evaluate_image(const dxtn_image* imgs, uint64_t n, const dxtn_meta* meta, int32_t single, dxtn_eval_fn fn)
try
{
    IMGS(imgs, n);
    auto f = [fn](const XMVECTOR* pixels, size_t width, size_t y) { fn(pixels, width, y); };
    return single ? EvaluateImage(_p[0], f) : EvaluateImage(_p, static_cast<size_t>(n), ToMeta(meta), f);
}
catch (...) { return HrFromException(); }

DXTN_API int32_t dxtn_transform_image(const dxtn_image* imgs, uint64_t n, const dxtn_meta* meta, int32_t single, dxtn_transform_fn fn, void** out)
try
{
    IMGS(imgs, n); ScratchImage s;
    auto f = [fn](XMVECTOR* outPixels, const XMVECTOR* inPixels, size_t width, size_t y) { fn(outPixels, inPixels, width, y); };
    HRESULT hr = single ? TransformImage(_p[0], f, s) : TransformImage(_p, static_cast<size_t>(n), ToMeta(meta), f, s);
    return Out(hr, std::move(s), out);
}
catch (...) { return HrFromException(); }

DXTN_API int32_t dxtn_copy_rectangle(const dxtn_image* src, uint64_t x, uint64_t y, uint64_t w, uint64_t h,
                                     const dxtn_image* dst, uint32_t filter, uint64_t xOffset, uint64_t yOffset)
try
{
    Rect r(static_cast<size_t>(x), static_cast<size_t>(y), static_cast<size_t>(w), static_cast<size_t>(h));
    return CopyRectangle(ToImage(*src), r, ToImage(*dst), static_cast<TEX_FILTER_FLAGS>(filter), static_cast<size_t>(xOffset), static_cast<size_t>(yOffset));
}
catch (...) { return HrFromException(); }

DXTN_API int32_t dxtn_compute_mse(const dxtn_image* a, const dxtn_image* b, uint32_t flags, float* mse, float* mseV4)
try
{
    float v[4] = {};
    HRESULT hr = ComputeMSE(ToImage(*a), ToImage(*b), *mse, v, static_cast<CMSE_FLAGS>(flags));
    if (mseV4) std::memcpy(mseV4, v, sizeof(v));
    return hr;
}
catch (...) { return HrFromException(); }

// ---------------------------------------------------------------- format helpers
DXTN_API int32_t dxtn_fmt_query(int32_t fmt, int32_t what, int32_t arg)
try
{
    auto f = static_cast<DXGI_FORMAT>(fmt);
    switch (what)
    {
    case 0: return IsValid(f);
    case 1: return IsCompressed(f);
    case 2: return IsPacked(f);
    case 3: return IsVideo(f);
    case 4: return IsPlanar(f);
    case 5: return IsPalettized(f);
    case 6: return IsDepthStencil(f);
    case 7: return IsSRGB(f);
    case 8: return IsTypeless(f, arg != 0);
    case 9: return HasAlpha(f);
    case 10: return static_cast<int32_t>(BitsPerPixel(f));
    case 11: return static_cast<int32_t>(BitsPerColor(f));
    case 12: return IsBGR(f);
    case 13: return static_cast<int32_t>(BytesPerBlock(f));
    case 20: return MakeSRGB(f);
    case 21: return MakeLinear(f);
    case 22: return MakeTypeless(f);
    case 23: return MakeTypelessUNORM(f);
    case 24: return MakeTypelessFLOAT(f);
    default: return -1;
    }
}
catch (...) { return HrFromException(); }

DXTN_API int32_t dxtn_compute_pitch(int32_t fmt, uint64_t w, uint64_t h, uint32_t cp, uint64_t* rowPitch, uint64_t* slicePitch)
try
{
    size_t r = 0, s = 0;
    HRESULT hr = ComputePitch(static_cast<DXGI_FORMAT>(fmt), static_cast<size_t>(w), static_cast<size_t>(h), r, s, static_cast<CP_FLAGS>(cp));
    *rowPitch = r; *slicePitch = s;
    return hr;
}
catch (...) { return HrFromException(); }

DXTN_API uint64_t dxtn_compute_scanlines(int32_t fmt, uint64_t h)
{
    return ComputeScanlines(static_cast<DXGI_FORMAT>(fmt), static_cast<size_t>(h));
}

DXTN_API uint64_t dxtn_compute_index(const dxtn_meta* meta, uint64_t mip, uint64_t item, uint64_t slice)
{
    return ToMeta(meta).ComputeIndex(static_cast<size_t>(mip), static_cast<size_t>(item), static_cast<size_t>(slice));
}
