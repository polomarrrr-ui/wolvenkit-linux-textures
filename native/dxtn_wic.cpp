// libDirectXTexNetNative: replacement for DirectXTex's WIC functions (Windows-only) on Linux.
// PNG (libpng), JPEG (libjpeg-turbo), TIFF (libtiff), BMP (own code).
// Goal: the same DXGI formats and colour-space decisions as DirectXTex + Windows WIC with WIC_FLAGS_NONE,
// so that callers (WolvenKit) see the same ScratchImage on Linux as on Windows.
// Licence: MIT.
// System and codec headers first: DirectXTex's non-Windows sal.h defines macros that break glibc headers.
#include <algorithm>
#include <cmath>
#include <csetjmp>
#include <cstdint>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#include <png.h>
#include <tiffio.h>
#define _BASETSD_H_ // INT32 comes from DirectX-Headers' basetsd.h stub
#include <jpeglib.h>
#include <jerror.h>

#include "dxtn_internal.h"

using namespace DirectX;
using namespace dxtn;

namespace
{
    constexpr HRESULT E_NOTSUP = static_cast<HRESULT>(0x80070032L);
    constexpr HRESULT E_BADDATA = static_cast<HRESULT>(0x8007000DL);
    constexpr HRESULT E_FAIL_ = static_cast<HRESULT>(0x80004005L);

    constexpr uint32_t F_FORCE_RGB = 0x1, F_ALLOW_MONO = 0x8, F_IGNORE_SRGB = 0x20, F_FORCE_SRGB = 0x40,
                       F_FORCE_LINEAR = 0x80, F_DEFAULT_SRGB = 0x100;

    // ---------------------------------------------------------------- shared helpers
    // Finishes a decoded image the way DirectXTex's DecodeMetadata does (sRGB + FORCE_RGB).
    HRESULT Finish(ScratchImage& img, bool hasColourSpaceInfo, bool srgbInFile, uint32_t flags, TEX_ALPHA_MODE alpha,
                   TexMetadata* out)
    {
        DXGI_FORMAT f = img.GetMetadata().format;
        if ((flags & F_FORCE_RGB) && (f == DXGI_FORMAT_B8G8R8A8_UNORM || f == DXGI_FORMAT_B8G8R8X8_UNORM))
        {
            // BGRA -> RGBA in place (same size)
            const Image* im = img.GetImage(0, 0, 0);
            for (size_t y = 0; y < im->height; ++y)
            {
                uint8_t* p = im->pixels + y * im->rowPitch;
                for (size_t x = 0; x < im->width; ++x, p += 4) std::swap(p[0], p[2]);
            }
            img.OverrideFormat(DXGI_FORMAT_R8G8B8A8_UNORM);
            f = DXGI_FORMAT_R8G8B8A8_UNORM;
        }
        if (!(flags & F_IGNORE_SRGB))
        {
            bool srgb = hasColourSpaceInfo ? srgbInFile : (flags & F_DEFAULT_SRGB) != 0;
            if (srgb) img.OverrideFormat(MakeSRGB(f));
        }
        if (out)
        {
            *out = img.GetMetadata();
            out->SetAlphaMode(alpha);
        }
        return S_OK;
    }

    struct MemWriter
    {
        std::vector<uint8_t> data;
        void Put(const void* p, size_t n) { auto c = static_cast<const uint8_t*>(p); data.insert(data.end(), c, c + n); }
        void U16(uint16_t v) { Put(&v, 2); }
        void U32(uint32_t v) { Put(&v, 4); }
    };

    HRESULT ToBlob(const std::vector<uint8_t>& v, Blob& blob)
    {
        HRESULT hr = blob.Initialize(v.size());
        if (FAILED(hr)) return hr;
        std::memcpy(blob.GetBufferPointer(), v.data(), v.size());
        return S_OK;
    }

    // Minimal EXIF reader: returns 1 (sRGB), 0xFFFF (uncalibrated) or 0 (absent). tiff = start of the TIFF header.
    uint16_t ExifColorSpace(const uint8_t* tiff, size_t len)
    {
        if (len < 8) return 0;
        bool le = tiff[0] == 'I';
        auto u16 = [&](size_t o) -> uint16_t { return o + 2 > len ? 0 : (le ? (tiff[o] | tiff[o + 1] << 8) : (tiff[o] << 8 | tiff[o + 1])); };
        auto u32 = [&](size_t o) -> uint32_t {
            return o + 4 > len ? 0 : (le ? (tiff[o] | tiff[o + 1] << 8 | tiff[o + 2] << 16 | uint32_t(tiff[o + 3]) << 24)
                                        : (uint32_t(tiff[o]) << 24 | tiff[o + 1] << 16 | tiff[o + 2] << 8 | tiff[o + 3]));
        };
        auto findTag = [&](uint32_t ifd, uint16_t tag, uint32_t& val) -> bool {
            uint16_t n = u16(ifd);
            for (uint16_t i = 0; i < n; ++i)
            {
                size_t e = ifd + 2 + size_t(i) * 12;
                if (e + 12 > len) return false;
                if (u16(e) == tag)
                {
                    val = (u16(e + 2) == 3) ? u16(e + 8) : u32(e + 8);
                    return true;
                }
            }
            return false;
        };
        uint32_t exif = 0, cs = 0;
        if (!findTag(u32(4), 0x8769, exif)) return 0;
        if (!findTag(exif, 0xA001, cs)) return 0;
        return static_cast<uint16_t>(cs);
    }

    // EXIF APP1 payload with ColorSpace = 1 (written for sRGB JPEGs, like WIC's System.Image.ColorSpace).
    std::vector<uint8_t> ExifSrgbBlock()
    {
        const uint8_t b[] = {
            'E', 'x', 'i', 'f', 0, 0,
            'I', 'I', 42, 0, 8, 0, 0, 0,             // TIFF header, IFD0 at 8
            1, 0,                                    // IFD0: 1 entry
            0x69, 0x87, 4, 0, 1, 0, 0, 0, 26, 0, 0, 0, // ExifIFD pointer -> 26
            0, 0, 0, 0,                              // next IFD
            1, 0,                                    // ExifIFD: 1 entry
            0x01, 0xA0, 3, 0, 1, 0, 0, 0, 1, 0, 0, 0,  // ColorSpace SHORT 1
            0, 0, 0, 0 };
        return std::vector<uint8_t>(b, b + sizeof(b));
    }

    // ---------------------------------------------------------------- what WIC would write
    enum class Kind { Unsupported, Mono, Gray8, Gray16, GrayFloat, Alpha8, RGB8, RGBA8, RGB565, RGBA5551, RGBA16, RGBA1010102, RGBFloat, RGBAFloat };

    Kind KindOf(DXGI_FORMAT f)
    {
        switch (f)
        {
        case DXGI_FORMAT_R1_UNORM: return Kind::Mono;
        case DXGI_FORMAT_R8_UNORM: return Kind::Gray8;
        case DXGI_FORMAT_A8_UNORM: return Kind::Alpha8;
        case DXGI_FORMAT_R16_UNORM: return Kind::Gray16;
        case DXGI_FORMAT_R16_FLOAT: case DXGI_FORMAT_R32_FLOAT: case DXGI_FORMAT_D32_FLOAT: return Kind::GrayFloat;
        case DXGI_FORMAT_R8G8B8A8_UNORM: case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:
        case DXGI_FORMAT_B8G8R8A8_UNORM: case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB: return Kind::RGBA8;
        case DXGI_FORMAT_B8G8R8X8_UNORM: case DXGI_FORMAT_B8G8R8X8_UNORM_SRGB: return Kind::RGB8;
        case DXGI_FORMAT_B5G6R5_UNORM: return Kind::RGB565;
        case DXGI_FORMAT_B5G5R5A1_UNORM: return Kind::RGBA5551;
        case DXGI_FORMAT_R16G16B16A16_UNORM: return Kind::RGBA16;
        case DXGI_FORMAT_R10G10B10A2_UNORM: return Kind::RGBA1010102;
        case DXGI_FORMAT_R32G32B32_FLOAT: return Kind::RGBFloat;
        case DXGI_FORMAT_R16G16B16A16_FLOAT: case DXGI_FORMAT_R32G32B32A32_FLOAT:
        case DXGI_FORMAT_R10G10B10_XR_BIAS_A2_UNORM: return Kind::RGBAFloat;
        default: return Kind::Unsupported;
        }
    }

    // Converts one image to "target" with DirectXTex (keeps the scratch alive in "hold").
    HRESULT ConvTo(const Image& src, DXGI_FORMAT target, ScratchImage& hold, const Image*& out, bool srgbOut = false)
    {
        if (src.format == target) { out = &src; return S_OK; }
        HRESULT hr = Convert(src, target, srgbOut ? TEX_FILTER_SRGB_OUT : TEX_FILTER_DEFAULT, TEX_THRESHOLD_DEFAULT, hold);
        if (FAILED(hr)) return hr;
        out = hold.GetImage(0, 0, 0);
        return S_OK;
    }

    // 8-bit target for a high-precision or float source: float (scRGB, linear) goes through sRGB, like WIC's
    // float -> 8bpp conversion; integer sources are scaled.
    DXGI_FORMAT EightBitTarget(Kind k, bool srgbFormat)
    {
        if (k == Kind::RGBAFloat || k == Kind::RGBFloat) return DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
        return srgbFormat ? DXGI_FORMAT_R8G8B8A8_UNORM_SRGB : DXGI_FORMAT_R8G8B8A8_UNORM;
    }

    // ---------------------------------------------------------------- PNG
    struct PngRead { const uint8_t* p; size_t n, pos; };

    void PngReadFn(png_structp st, png_bytep out, png_size_t len)
    {
        auto r = static_cast<PngRead*>(png_get_io_ptr(st));
        if (r->pos + len > r->n) png_error(st, "read past end");
        std::memcpy(out, r->p + r->pos, len);
        r->pos += len;
    }
    void PngWriteFn(png_structp st, png_bytep data, png_size_t len)
    {
        bool ok = true;
        try { static_cast<MemWriter*>(png_get_io_ptr(st))->Put(data, len); } catch (...) { ok = false; }
        if (!ok) png_error(st, "out of memory");                   // no C++ exception through libpng's C frames
    }
    void PngFlushFn(png_structp) {}
    void PngWarn(png_structp, png_const_charp) {}

    HRESULT DecodePNG(const uint8_t* src, size_t size, uint32_t flags, TexMetadata* meta, ScratchImage& img)
    {
        png_structp st = png_create_read_struct(PNG_LIBPNG_VER_STRING, nullptr, nullptr, PngWarn);
        if (!st) return E_OUTOFMEMORY;
        png_infop info = png_create_info_struct(st);
        PngRead rd{ src, size, 0 };
        std::vector<png_bytep> rows;
        if (setjmp(png_jmpbuf(st))) { png_destroy_read_struct(&st, &info, nullptr); img.Release(); return E_BADDATA; }
        png_set_read_fn(st, &rd, PngReadFn);
        png_read_info(st, info);
        const int ct = png_get_color_type(st, info);
        const int bd = png_get_bit_depth(st, info);
        const bool trns = png_get_valid(st, info, PNG_INFO_tRNS) != 0;
        const png_uint_32 w = png_get_image_width(st, info), h = png_get_image_height(st, info);

        // WIC native formats for PNG and DirectXTex's conversion of them (DetermineFormat / g_WICConvert).
        DXGI_FORMAT fmt; TEX_ALPHA_MODE am = TEX_ALPHA_MODE_UNKNOWN; bool bgr = false;
        if (ct == PNG_COLOR_TYPE_PALETTE)
        {
            png_set_palette_to_rgb(st); png_set_tRNS_to_alpha(st);
            if (!trns) png_set_filler(st, 0xFF, PNG_FILLER_AFTER);
            fmt = DXGI_FORMAT_R8G8B8A8_UNORM;                      // 8bppIndexed -> 32bppRGBA
        }
        else if (ct == PNG_COLOR_TYPE_GRAY && !trns)
        {
            if (bd < 8) png_set_expand_gray_1_2_4_to_8(st);
            if (bd == 1 && (flags & F_ALLOW_MONO)) { /* R1 is not a useful D3D format; keep R8 like most callers */ }
            fmt = (bd == 16) ? DXGI_FORMAT_R16_UNORM : DXGI_FORMAT_R8_UNORM;
            if (bd == 16) png_set_swap(st);
        }
        else if (ct == PNG_COLOR_TYPE_RGB && !trns)
        {
            if (bd == 16) { png_set_swap(st); png_set_filler(st, 0xFFFF, PNG_FILLER_AFTER); fmt = DXGI_FORMAT_R16G16B16A16_UNORM; }
            else { png_set_filler(st, 0xFF, PNG_FILLER_AFTER); fmt = DXGI_FORMAT_R8G8B8A8_UNORM; }
            am = TEX_ALPHA_MODE_OPAQUE;                            // 24bppBGR / 48bppRGB -> RGBA, opaque
        }
        else
        {
            // RGBA, gray+alpha, or gray/RGB with tRNS: 32bppBGRA (8-bit) or 64bppRGBA (16-bit)
            if (ct == PNG_COLOR_TYPE_GRAY || ct == PNG_COLOR_TYPE_GRAY_ALPHA) { if (bd < 8) png_set_expand_gray_1_2_4_to_8(st); png_set_gray_to_rgb(st); }
            if (trns) png_set_tRNS_to_alpha(st);
            if (bd == 16) { png_set_swap(st); fmt = DXGI_FORMAT_R16G16B16A16_UNORM; }
            else { png_set_bgr(st); bgr = true; fmt = DXGI_FORMAT_B8G8R8A8_UNORM; }
        }
        (void)bgr;
        png_set_interlace_handling(st);
        png_read_update_info(st, info);

        HRESULT hr = img.Initialize2D(fmt, w, h, 1, 1);
        if (FAILED(hr)) { png_destroy_read_struct(&st, &info, nullptr); return hr; }
        const Image* im = img.GetImage(0, 0, 0);
        if (png_get_rowbytes(st, info) > im->rowPitch) png_error(st, "row size mismatch");
        rows.resize(h);
        for (png_uint_32 y = 0; y < h; ++y) rows[y] = im->pixels + size_t(y) * im->rowPitch;
        png_read_image(st, rows.data());
        png_read_end(st, nullptr);

        // Colour space: sRGB chunk, else gAMA == 45455, else unknown (WIC metadata reader)
        int intent = 0; bool known = false, srgb = false;
        if (png_get_sRGB(st, info, &intent)) { known = true; srgb = true; }
        else if (png_get_valid(st, info, PNG_INFO_gAMA))
        {
            png_fixed_point g = 0;
            if (png_get_gAMA_fixed(st, info, &g)) { known = true; srgb = (g == 45455); }
        }
        png_destroy_read_struct(&st, &info, nullptr);
        return Finish(img, known, srgb, flags, am, meta);
    }

    HRESULT EncodePNG(const Image& src, uint32_t flags, std::vector<uint8_t>& out)
    {
        const Kind k = KindOf(src.format);
        if (k == Kind::Unsupported) return E_NOTSUP;
        const bool srgb = !(flags & F_FORCE_LINEAR) && ((flags & F_FORCE_SRGB) || IsSRGB(src.format));

        // PNG encoder pixel formats: Gray 1/2/4/8/16, 24bppBGR, 32bppBGRA, 48bppRGB, 64bppRGBA.
        ScratchImage hold; const Image* im = nullptr; int ct, bd; bool bgr = false, swap16 = false, stripX = false;
        HRESULT hr = S_OK;
        switch (k)
        {
        case Kind::Mono: case Kind::Gray8: hr = ConvTo(src, DXGI_FORMAT_R8_UNORM, hold, im); ct = PNG_COLOR_TYPE_GRAY; bd = 8; break;
        case Kind::Gray16: hr = ConvTo(src, DXGI_FORMAT_R16_UNORM, hold, im); ct = PNG_COLOR_TYPE_GRAY; bd = 16; swap16 = true; break;
        case Kind::GrayFloat: hr = ConvTo(src, DXGI_FORMAT_R16_UNORM, hold, im, true); ct = PNG_COLOR_TYPE_GRAY; bd = 16; swap16 = true; break;
        case Kind::RGB8: case Kind::RGB565:
            hr = ConvTo(src, src.format == DXGI_FORMAT_B5G6R5_UNORM ? DXGI_FORMAT_B8G8R8X8_UNORM : src.format, hold, im);
            ct = PNG_COLOR_TYPE_RGB; bd = 8; bgr = true; stripX = true; break;
        case Kind::RGBA8: case Kind::RGBA5551: case Kind::Alpha8:
            if (src.format == DXGI_FORMAT_B8G8R8A8_UNORM || src.format == DXGI_FORMAT_B8G8R8A8_UNORM_SRGB) { im = &src; bgr = true; }
            else hr = ConvTo(src, IsSRGB(src.format) ? DXGI_FORMAT_R8G8B8A8_UNORM_SRGB : DXGI_FORMAT_R8G8B8A8_UNORM, hold, im);
            ct = PNG_COLOR_TYPE_RGBA; bd = 8; break;
        case Kind::RGBA16: case Kind::RGBA1010102:
            hr = ConvTo(src, DXGI_FORMAT_R16G16B16A16_UNORM, hold, im); ct = PNG_COLOR_TYPE_RGBA; bd = 16; swap16 = true; break;
        // float (scRGB, linear) -> 64bppRGBA goes through the sRGB curve, as WIC's converter does (checked against Windows)
        case Kind::RGBAFloat:
            hr = ConvTo(src, DXGI_FORMAT_R16G16B16A16_UNORM, hold, im, true); ct = PNG_COLOR_TYPE_RGBA; bd = 16; swap16 = true; break;
        case Kind::RGBFloat:
            hr = ConvTo(src, DXGI_FORMAT_R16G16B16A16_UNORM, hold, im, true); ct = PNG_COLOR_TYPE_RGB; bd = 16; swap16 = true; stripX = true; break;
        default: return E_NOTSUP;
        }
        if (FAILED(hr)) return hr;

        png_structp st = png_create_write_struct(PNG_LIBPNG_VER_STRING, nullptr, nullptr, PngWarn);
        if (!st) return E_OUTOFMEMORY;
        png_infop info = png_create_info_struct(st);
        MemWriter mw;
        if (setjmp(png_jmpbuf(st))) { png_destroy_write_struct(&st, &info); return E_FAIL_; }
        png_set_write_fn(st, &mw, PngWriteFn, PngFlushFn);
        png_set_IHDR(st, info, static_cast<png_uint_32>(im->width), static_cast<png_uint_32>(im->height), bd, ct,
                     PNG_INTERLACE_NONE, PNG_COMPRESSION_TYPE_DEFAULT, PNG_FILTER_TYPE_DEFAULT);
        // chunks as Windows writes them (WIC PNG encoder + DirectXTex): sRGB + gAMA 0.45455, or gAMA 1.0; pHYs 72 dpi
        if (srgb) { png_set_sRGB(st, info, PNG_sRGB_INTENT_PERCEPTUAL); png_set_gAMA_fixed(st, info, 45455); }
        else png_set_gAMA_fixed(st, info, 100000);                 // gamma 1.0, as DirectXTex writes for linear data
        png_set_pHYs(st, info, 2834, 2834, PNG_RESOLUTION_METER);
        png_text txt{}; txt.compression = PNG_TEXT_COMPRESSION_NONE;
        txt.key = const_cast<char*>("Software"); txt.text = const_cast<char*>("DirectXTex");
        png_set_text(st, info, &txt, 1);
        png_write_info(st, info);
        if (bgr) png_set_bgr(st);
        if (swap16) png_set_swap(st);
        if (stripX) png_set_filler(st, 0, PNG_FILLER_AFTER);
        for (size_t y = 0; y < im->height; ++y) png_write_row(st, im->pixels + y * im->rowPitch);
        png_write_end(st, info);
        png_destroy_write_struct(&st, &info);
        out.swap(mw.data);
        return S_OK;
    }

    // ---------------------------------------------------------------- JPEG
    struct JpegErr { jpeg_error_mgr mgr; jmp_buf jb; };
    void JpegErrorExit(j_common_ptr c) { longjmp(reinterpret_cast<JpegErr*>(c->err)->jb, 1); }
    void JpegNoMsg(j_common_ptr) {}

    // JPEG output into a std::vector owned by the caller. Replaces jpeg_mem_dest, whose buffer handling made the error
    // path free a pointer libjpeg had already freed after growing the buffer (review 2026-12-21, EncodeJPEG note).
    struct JpegVecDest { jpeg_destination_mgr pub; std::vector<uint8_t>* out; JOCTET buf[65536]; };
    bool JpegAppend(JpegVecDest* d, size_t n) noexcept
    {
        try { d->out->insert(d->out->end(), d->buf, d->buf + n); return true; } catch (...) { return false; }
    }
    void JpegDestInit(j_compress_ptr c)
    {
        auto d = reinterpret_cast<JpegVecDest*>(c->dest);
        d->pub.next_output_byte = d->buf; d->pub.free_in_buffer = sizeof(d->buf);
    }
    boolean JpegDestEmpty(j_compress_ptr c)
    {
        auto d = reinterpret_cast<JpegVecDest*>(c->dest);
        if (!JpegAppend(d, sizeof(d->buf))) ERREXIT(c, JERR_OUT_OF_MEMORY);
        d->pub.next_output_byte = d->buf; d->pub.free_in_buffer = sizeof(d->buf);
        return TRUE;
    }
    void JpegDestTerm(j_compress_ptr c)
    {
        auto d = reinterpret_cast<JpegVecDest*>(c->dest);
        if (!JpegAppend(d, sizeof(d->buf) - d->pub.free_in_buffer)) ERREXIT(c, JERR_OUT_OF_MEMORY);
    }

    HRESULT DecodeJPEG(const uint8_t* src, size_t size, uint32_t flags, TexMetadata* meta, ScratchImage& img)
    {
        jpeg_decompress_struct cinfo{}; JpegErr err{};
        cinfo.err = jpeg_std_error(&err.mgr); err.mgr.error_exit = JpegErrorExit; err.mgr.output_message = JpegNoMsg;
        if (setjmp(err.jb)) { jpeg_destroy_decompress(&cinfo); img.Release(); return E_BADDATA; }
        jpeg_create_decompress(&cinfo);
        jpeg_mem_src(&cinfo, src, static_cast<unsigned long>(size));
        jpeg_save_markers(&cinfo, JPEG_APP0 + 1, 0xFFFF);
        jpeg_read_header(&cinfo, TRUE);
        const bool gray = cinfo.jpeg_color_space == JCS_GRAYSCALE;
        const bool cmyk = cinfo.jpeg_color_space == JCS_CMYK || cinfo.jpeg_color_space == JCS_YCCK;
        cinfo.out_color_space = gray ? JCS_GRAYSCALE : (cmyk ? JCS_CMYK : JCS_EXT_RGBA);
        jpeg_start_decompress(&cinfo);
        const DXGI_FORMAT fmt = gray ? DXGI_FORMAT_R8_UNORM : DXGI_FORMAT_R8G8B8A8_UNORM;
        HRESULT hr = img.Initialize2D(fmt, cinfo.output_width, cinfo.output_height, 1, 1);
        if (FAILED(hr)) { jpeg_destroy_decompress(&cinfo); return hr; }
        const Image* im = img.GetImage(0, 0, 0);
        // CMYK row buffer from libjpeg's own pool: freed by jpeg_destroy_decompress, also after an error longjmp
        // (a std::vector here leaked when the error handler jumped over its destructor; review 2026-12-21, F4).
        JSAMPROW line = cmyk ? (*cinfo.mem->alloc_sarray)(reinterpret_cast<j_common_ptr>(&cinfo), JPOOL_IMAGE, cinfo.output_width * 4, 1)[0] : nullptr;
        while (cinfo.output_scanline < cinfo.output_height)
        {
            uint8_t* row = im->pixels + size_t(cinfo.output_scanline) * im->rowPitch;
            JSAMPROW r = cmyk ? line : row;
            jpeg_read_scanlines(&cinfo, &r, 1);
            if (cmyk)
            {
                const bool inv = cinfo.saw_Adobe_marker;          // Adobe CMYK JPEGs are stored inverted
                for (size_t x = 0; x < cinfo.output_width; ++x)
                {
                    unsigned c = line[x * 4], m = line[x * 4 + 1], y = line[x * 4 + 2], kk = line[x * 4 + 3];
                    if (!inv) { c = 255 - c; m = 255 - m; y = 255 - y; kk = 255 - kk; }
                    row[x * 4] = uint8_t(c * kk / 255); row[x * 4 + 1] = uint8_t(m * kk / 255);
                    row[x * 4 + 2] = uint8_t(y * kk / 255); row[x * 4 + 3] = 255;
                }
            }
        }
        // EXIF ColorSpace (WIC's System.Image.ColorSpace)
        bool known = false, srgb = false;
        for (jpeg_saved_marker_ptr m = cinfo.marker_list; m; m = m->next)
        {
            if (m->marker == JPEG_APP0 + 1 && m->data_length > 6 && std::memcmp(m->data, "Exif\0\0", 6) == 0)
            {
                uint16_t cs = ExifColorSpace(m->data + 6, m->data_length - 6);
                if (cs) { known = true; srgb = (cs == 1); }
            }
        }
        jpeg_finish_decompress(&cinfo);
        jpeg_destroy_decompress(&cinfo);
        return Finish(img, known, srgb, flags, gray ? TEX_ALPHA_MODE_UNKNOWN : TEX_ALPHA_MODE_OPAQUE, meta);
    }

    HRESULT EncodeJPEG(const Image& src, uint32_t flags, float quality, std::vector<uint8_t>& out)
    {
        const Kind k = KindOf(src.format);
        if (k == Kind::Unsupported) return E_NOTSUP;
        const bool srgb = !(flags & F_FORCE_LINEAR) && ((flags & F_FORCE_SRGB) || IsSRGB(src.format));
        const bool gray = (k == Kind::Mono || k == Kind::Gray8 || k == Kind::Gray16 || k == Kind::GrayFloat);
        ScratchImage hold; const Image* im = nullptr;
        HRESULT hr = gray ? ConvTo(src, DXGI_FORMAT_R8_UNORM, hold, im) : ConvTo(src, EightBitTarget(k, IsSRGB(src.format)), hold, im);
        if (FAILED(hr)) return hr;

        jpeg_compress_struct cinfo{}; JpegErr err{};
        cinfo.err = jpeg_std_error(&err.mgr); err.mgr.error_exit = JpegErrorExit; err.mgr.output_message = JpegNoMsg;
        std::vector<uint8_t> bytes;                                 // declared before setjmp: destroyed normally on error
        JpegVecDest dest{};
        dest.out = &bytes;
        dest.pub.init_destination = JpegDestInit; dest.pub.empty_output_buffer = JpegDestEmpty; dest.pub.term_destination = JpegDestTerm;
        if (setjmp(err.jb)) { jpeg_destroy_compress(&cinfo); return E_FAIL_; }
        jpeg_create_compress(&cinfo);
        cinfo.dest = &dest.pub;
        cinfo.image_width = static_cast<JDIMENSION>(im->width);
        cinfo.image_height = static_cast<JDIMENSION>(im->height);
        cinfo.input_components = gray ? 1 : 4;
        cinfo.in_color_space = gray ? JCS_GRAYSCALE : JCS_EXT_RGBA;
        jpeg_set_defaults(&cinfo);
        int q = static_cast<int>(std::lround((quality < 0 ? 0.9f : quality) * 100.0f));
        jpeg_set_quality(&cinfo, q < 1 ? 1 : (q > 100 ? 100 : q), TRUE);
        jpeg_start_compress(&cinfo, TRUE);
        if (srgb) { auto exif = ExifSrgbBlock(); jpeg_write_marker(&cinfo, JPEG_APP0 + 1, exif.data(), static_cast<unsigned>(exif.size())); }
        while (cinfo.next_scanline < cinfo.image_height)
        {
            JSAMPROW r = im->pixels + size_t(cinfo.next_scanline) * im->rowPitch;
            jpeg_write_scanlines(&cinfo, &r, 1);
        }
        jpeg_finish_compress(&cinfo);
        jpeg_destroy_compress(&cinfo);
        out.swap(bytes);
        return S_OK;
    }

    // ---------------------------------------------------------------- BMP
    HRESULT DecodeBMP(const uint8_t* src, size_t size, uint32_t flags, TexMetadata* meta, ScratchImage& img)
    {
        auto u16 = [&](size_t o) -> uint32_t { return src[o] | src[o + 1] << 8; };
        auto u32 = [&](size_t o) -> uint32_t { return src[o] | src[o + 1] << 8 | src[o + 2] << 16 | uint32_t(src[o + 3]) << 24; };
        if (size < 26 || src[0] != 'B' || src[1] != 'M') return E_BADDATA;
        const uint32_t off = u32(10), hs = u32(14);
        // OS/2 1.x (12) or Windows BITMAPINFOHEADER and later (>= 40): every field read below lies inside the header
        // (review 2026-12-21, F1: 13..39 read past the input).
        if ((hs != 12 && hs < 40) || 14 + size_t(hs) > size) return E_BADDATA;
        int32_t w, h; uint32_t bpp, comp = 0, clrUsed = 0;
        if (hs == 12) { w = int16_t(u16(18)); h = int16_t(u16(20)); bpp = u16(24); }
        else { w = int32_t(u32(18)); h = int32_t(u32(22)); bpp = u16(28); comp = u32(30); clrUsed = u32(46); }
        if (bpp != 1 && bpp != 2 && bpp != 4 && bpp != 8 && bpp != 16 && bpp != 24 && bpp != 32) return E_BADDATA;
        if (h == INT32_MIN) return E_BADDATA;
        const bool topDown = h < 0; if (h < 0) h = -h;
        if (w <= 0 || h <= 0) return E_BADDATA;
        uint32_t rm = 0, gm = 0, bm = 0, am = 0;
        if (comp == 3 || comp == 6) // BI_BITFIELDS / BI_ALPHABITFIELDS
        {
            size_t mo = (hs >= 52) ? 54 : 14 + hs;
            if (mo + 12 > size) return E_BADDATA;
            rm = u32(mo); gm = u32(mo + 4); bm = u32(mo + 8);
            if (hs >= 56 || comp == 6) am = (mo + 16 <= size) ? u32(mo + 12) : 0;
        }
        else if (comp != 0) return E_NOTSUP;                       // RLE/JPEG/PNG BMPs: not supported here
        if ((comp == 3 || comp == 6) && bpp != 16 && bpp != 32) return E_BADDATA;
        if (bpp == 16 && comp == 0) { rm = 0x7C00; gm = 0x03E0; bm = 0x001F; }
        if (bpp == 32 && comp == 0) { rm = 0xFF0000; gm = 0xFF00; bm = 0xFF; }

        // WIC: 24bpp -> R8G8B8A8 (opaque); 32bpp without alpha mask -> B8G8R8X8; with alpha (V5) -> B8G8R8A8;
        // palettes -> R8G8B8A8; 555 -> B5G5R5A1 (opaque); 565 -> B5G6R5.
        DXGI_FORMAT fmt; TEX_ALPHA_MODE amode = TEX_ALPHA_MODE_UNKNOWN;
        if (bpp <= 8) fmt = DXGI_FORMAT_R8G8B8A8_UNORM;
        else if (bpp == 16) { fmt = (gm == 0x07E0) ? DXGI_FORMAT_B5G6R5_UNORM : DXGI_FORMAT_B5G5R5A1_UNORM; if (fmt == DXGI_FORMAT_B5G5R5A1_UNORM) amode = TEX_ALPHA_MODE_OPAQUE; }
        else if (bpp == 24) { fmt = DXGI_FORMAT_R8G8B8A8_UNORM; amode = TEX_ALPHA_MODE_OPAQUE; }
        else if (bpp == 32) fmt = am ? DXGI_FORMAT_B8G8R8A8_UNORM : DXGI_FORMAT_B8G8R8X8_UNORM;
        else return E_NOTSUP;

        const size_t stride = ((size_t(w) * bpp + 31) / 32) * 4;
        if (size_t(off) + stride * size_t(h) > size) return E_BADDATA;
        const size_t palOff = 14 + hs + ((comp == 3 && hs == 40) ? 12 : 0);
        const uint32_t palN = bpp <= 8 ? (clrUsed ? clrUsed : (1u << bpp)) : 0;
        const size_t palEntry = (hs == 12) ? 3 : 4;
        if (palN && palOff + palN * palEntry > size) return E_BADDATA;

        HRESULT hr = img.Initialize2D(fmt, size_t(w), size_t(h), 1, 1);
        if (FAILED(hr)) return hr;
        const Image* im = img.GetImage(0, 0, 0);
        auto shiftOf = [](uint32_t m) { int s = 0; if (!m) return 0; while (!(m & 1)) { m >>= 1; ++s; } return s; };
        auto scale = [&](uint32_t v, uint32_t m) -> uint8_t { if (!m) return 255; uint32_t mx = m >> shiftOf(m); return uint8_t(((v & m) >> shiftOf(m)) * 255 / mx); };
        for (int32_t y = 0; y < h; ++y)
        {
            const uint8_t* s = src + off + stride * size_t(topDown ? y : h - 1 - y);
            uint8_t* d = im->pixels + size_t(y) * im->rowPitch;
            for (int32_t x = 0; x < w; ++x)
            {
                if (bpp <= 8)
                {
                    uint32_t idx = (bpp == 8) ? s[x] : (s[(x * bpp) / 8] >> (8 - bpp - (x * bpp) % 8)) & ((1u << bpp) - 1);
                    if (idx >= palN) idx = 0;
                    const uint8_t* pe = src + palOff + idx * palEntry;
                    d[x * 4] = pe[2]; d[x * 4 + 1] = pe[1]; d[x * 4 + 2] = pe[0]; d[x * 4 + 3] = 255;
                }
                else if (bpp == 16)
                {
                    reinterpret_cast<uint16_t*>(d)[x] = uint16_t(s[x * 2] | s[x * 2 + 1] << 8) | (fmt == DXGI_FORMAT_B5G5R5A1_UNORM ? 0x8000 : 0);
                }
                else if (bpp == 24)
                {
                    d[x * 4] = s[x * 3 + 2]; d[x * 4 + 1] = s[x * 3 + 1]; d[x * 4 + 2] = s[x * 3]; d[x * 4 + 3] = 255;
                }
                else
                {
                    uint32_t v = s[x * 4] | s[x * 4 + 1] << 8 | s[x * 4 + 2] << 16 | uint32_t(s[x * 4 + 3]) << 24;
                    d[x * 4] = scale(v, bm); d[x * 4 + 1] = scale(v, gm); d[x * 4 + 2] = scale(v, rm);
                    d[x * 4 + 3] = am ? scale(v, am) : 255;
                }
            }
        }
        return Finish(img, false, false, flags, amode, meta);
    }

    HRESULT EncodeBMP(const Image& src, uint32_t flags, std::vector<uint8_t>& out)
    {
        (void)flags;
        const Kind k = KindOf(src.format);
        if (k == Kind::Unsupported) return E_NOTSUP;
        // BMP encoder: 24bppBGR, 32bppBGR, 32bppBGRA (V5 header, DirectXTex opts in), 16bpp 555/565.
        const bool alpha = !(k == Kind::RGB8 || k == Kind::RGB565 || k == Kind::Mono || k == Kind::Gray8 || k == Kind::Gray16 || k == Kind::GrayFloat || k == Kind::RGBFloat);
        ScratchImage hold; const Image* im = nullptr;
        HRESULT hr = ConvTo(src, (k == Kind::RGBA8 || k == Kind::RGB8) && (src.format == DXGI_FORMAT_B8G8R8A8_UNORM || src.format == DXGI_FORMAT_B8G8R8A8_UNORM_SRGB || src.format == DXGI_FORMAT_B8G8R8X8_UNORM || src.format == DXGI_FORMAT_B8G8R8X8_UNORM_SRGB)
                                  ? src.format : EightBitTarget(k, IsSRGB(src.format)), hold, im);
        if (FAILED(hr)) return hr;
        const bool srcBGR = im->format == DXGI_FORMAT_B8G8R8A8_UNORM || im->format == DXGI_FORMAT_B8G8R8A8_UNORM_SRGB ||
                            im->format == DXGI_FORMAT_B8G8R8X8_UNORM || im->format == DXGI_FORMAT_B8G8R8X8_UNORM_SRGB;
        const uint32_t w = uint32_t(im->width), h = uint32_t(im->height);
        const uint32_t bpp = alpha ? 32 : 24;
        const uint32_t stride = ((w * bpp + 31) / 32) * 4;
        const uint32_t hs = alpha ? 124 : 40;
        MemWriter mw;
        mw.Put("BM", 2); mw.U32(14 + hs + stride * h); mw.U32(0); mw.U32(14 + hs);
        mw.U32(hs); mw.U32(w); mw.U32(h); mw.U16(1); mw.U16(uint16_t(bpp)); mw.U32(alpha ? 3 : 0); mw.U32(stride * h);
        mw.U32(2835); mw.U32(2835); mw.U32(0); mw.U32(0);
        if (alpha)
        {
            mw.U32(0x00FF0000); mw.U32(0x0000FF00); mw.U32(0x000000FF); mw.U32(0xFF000000);
            mw.U32(0x73524742); // 'sRGB' colour space
            for (int i = 0; i < 12; ++i) mw.U32(0);              // endpoints + gamma
            mw.U32(4); mw.U32(0); mw.U32(0); mw.U32(0);            // intent, profile data/size, reserved
        }
        std::vector<uint8_t> row(stride, 0);
        for (uint32_t y = 0; y < h; ++y)
        {
            const uint8_t* s = im->pixels + size_t(h - 1 - y) * im->rowPitch;
            for (uint32_t x = 0; x < w; ++x)
            {
                uint8_t r = srcBGR ? s[x * 4 + 2] : s[x * 4], g = s[x * 4 + 1], b = srcBGR ? s[x * 4] : s[x * 4 + 2], a = s[x * 4 + 3];
                if (alpha) { row[x * 4] = b; row[x * 4 + 1] = g; row[x * 4 + 2] = r; row[x * 4 + 3] = a; }
                else { row[x * 3] = b; row[x * 3 + 1] = g; row[x * 3 + 2] = r; }
            }
            mw.Put(row.data(), row.size());
        }
        out.swap(mw.data);
        return S_OK;
    }

    // ---------------------------------------------------------------- TIFF (in-memory client I/O)
    struct TiffMem { const uint8_t* rp = nullptr; std::vector<uint8_t>* wv = nullptr; size_t size = 0, pos = 0; };
    tsize_t TRead(thandle_t h, tdata_t buf, tsize_t n)
    {
        auto m = static_cast<TiffMem*>(h); if (!m->rp) return 0;
        size_t c = (m->pos >= m->size) ? 0 : std::min<size_t>(size_t(n), m->size - m->pos);
        std::memcpy(buf, m->rp + m->pos, c); m->pos += c; return tsize_t(c);
    }
    tsize_t TWrite(thandle_t h, tdata_t buf, tsize_t n)
    {
        auto m = static_cast<TiffMem*>(h); if (!m->wv) return 0;
        try { if (m->pos + size_t(n) > m->wv->size()) m->wv->resize(m->pos + size_t(n)); } catch (...) { return -1; }
        std::memcpy(m->wv->data() + m->pos, buf, size_t(n)); m->pos += size_t(n); return n;
    }
    toff_t TSeek(thandle_t h, toff_t off, int whence)
    {
        auto m = static_cast<TiffMem*>(h);
        size_t end = m->wv ? m->wv->size() : m->size;
        size_t base = whence == SEEK_SET ? 0 : (whence == SEEK_CUR ? m->pos : end);
        m->pos = base + size_t(off);
        if (m->wv && m->pos > m->wv->size()) { try { m->wv->resize(m->pos); } catch (...) { return toff_t(-1); } }
        return toff_t(m->pos);
    }
    int TClose(thandle_t) { return 0; }
    toff_t TSize(thandle_t h) { auto m = static_cast<TiffMem*>(h); return toff_t(m->wv ? m->wv->size() : m->size); }
    int TMap(thandle_t, tdata_t*, toff_t*) { return 0; }
    void TUnmap(thandle_t, tdata_t, toff_t) {}
    void TQuiet(const char*, const char*, va_list) {}

    HRESULT DecodeTIFF(const uint8_t* src, size_t size, uint32_t flags, TexMetadata* meta, ScratchImage& img)
    {
        TIFFSetErrorHandler(TQuiet); TIFFSetWarningHandler(TQuiet);
        TiffMem mem; mem.rp = src; mem.size = size;
        TIFF* t = TIFFClientOpen("mem", "rm", &mem, TRead, TWrite, TSeek, TClose, TSize, TMap, TUnmap);
        if (!t) return E_BADDATA;
        uint32_t w = 0, h = 0; uint16_t bps = 8, spp = 1, photo = PHOTOMETRIC_MINISBLACK, planar = PLANARCONFIG_CONTIG, sf = SAMPLEFORMAT_UINT;
        uint16_t nExtra = 0; uint16_t* extra = nullptr;
        TIFFGetField(t, TIFFTAG_IMAGEWIDTH, &w); TIFFGetField(t, TIFFTAG_IMAGELENGTH, &h);
        TIFFGetFieldDefaulted(t, TIFFTAG_BITSPERSAMPLE, &bps); TIFFGetFieldDefaulted(t, TIFFTAG_SAMPLESPERPIXEL, &spp);
        TIFFGetField(t, TIFFTAG_PHOTOMETRIC, &photo); TIFFGetFieldDefaulted(t, TIFFTAG_PLANARCONFIG, &planar);
        TIFFGetFieldDefaulted(t, TIFFTAG_SAMPLEFORMAT, &sf); TIFFGetFieldDefaulted(t, TIFFTAG_EXTRASAMPLES, &nExtra, &extra);
        const bool assoc = nExtra > 0 && extra && extra[0] == EXTRASAMPLE_ASSOCALPHA;

        bool known = false, srgb = false;
        toff_t exifOff = 0;
        if (TIFFGetField(t, TIFFTAG_EXIFIFD, &exifOff))
        {
            tdir_t cur = TIFFCurrentDirectory(t);
            if (TIFFReadEXIFDirectory(t, exifOff))
            {
                uint16_t cs = 0;
                if (TIFFGetField(t, EXIFTAG_COLORSPACE, &cs) && cs) { known = true; srgb = (cs == 1); }
            }
            TIFFSetDirectory(t, cur);
        }

        HRESULT hr;
        const bool simple = planar == PLANARCONFIG_CONTIG && (photo == PHOTOMETRIC_MINISBLACK || photo == PHOTOMETRIC_RGB) &&
                            (spp == 1 || spp == 2 || spp == 3 || spp == 4) &&
                            ((sf == SAMPLEFORMAT_UINT && (bps == 8 || bps == 16)) || (sf == SAMPLEFORMAT_IEEEFP && bps == 32));
        if (simple)
        {
            DXGI_FORMAT fmt; TEX_ALPHA_MODE am = TEX_ALPHA_MODE_UNKNOWN; size_t outC;
            const bool flt = sf == SAMPLEFORMAT_IEEEFP;
            if (spp == 1) { fmt = flt ? DXGI_FORMAT_R32_FLOAT : (bps == 16 ? DXGI_FORMAT_R16_UNORM : DXGI_FORMAT_R8_UNORM); outC = 1; }
            else if (spp == 3 && flt) { fmt = DXGI_FORMAT_R32G32B32_FLOAT; outC = 3; }
            else { fmt = flt ? DXGI_FORMAT_R32G32B32A32_FLOAT : (bps == 16 ? DXGI_FORMAT_R16G16B16A16_UNORM : DXGI_FORMAT_R8G8B8A8_UNORM); outC = 4; if (spp == 3) am = TEX_ALPHA_MODE_OPAQUE; }
            hr = img.Initialize2D(fmt, w, h, 1, 1);
            if (FAILED(hr)) { TIFFClose(t); return hr; }
            const Image* im = img.GetImage(0, 0, 0);
            const size_t bytes = bps / 8, pix = size_t(spp) * bytes, scan = size_t(w) * pix;
            auto convertRow = [&](const uint8_t* line, uint32_t y) {
                uint8_t* d = im->pixels + size_t(y) * im->rowPitch;
                for (uint32_t x = 0; x < w; ++x)
                {
                    const uint8_t* s = line + size_t(x) * pix;
                    uint8_t* o = d + size_t(x) * outC * bytes;
                    if (spp == 2) // gray + alpha -> RGBA
                    {
                        for (int c = 0; c < 3; ++c) std::memcpy(o + c * bytes, s, bytes);
                        std::memcpy(o + 3 * bytes, s + bytes, bytes);
                    }
                    else
                    {
                        std::memcpy(o, s, std::min<size_t>(spp, outC) * bytes);
                        if (outC == 4 && spp == 3)
                        {
                            if (flt) { float one = 1.0f; std::memcpy(o + 12, &one, 4); }
                            else std::memset(o + 3 * bytes, 0xFF, bytes);
                        }
                    }
                }
            };
            auto fail = [&]() { TIFFClose(t); img.Release(); return E_BADDATA; };
            if (!TIFFIsTiled(t))
            {
                if (size_t(TIFFScanlineSize(t)) < scan) return fail();
                std::vector<uint8_t> line(size_t(TIFFScanlineSize(t)));
                for (uint32_t y = 0; y < h; ++y)
                {
                    if (TIFFReadScanline(t, line.data(), y, 0) < 0) return fail();
                    convertRow(line.data(), y);
                }
            }
            else
            {
                // Tiled TIFF (WIC reads these too; TIFFReadScanline refuses them; review 2026-12-21, F3): read one row of
                // tiles into a band of whole scanlines, then convert those scanlines.
                uint32_t tw = 0, tl = 0;
                TIFFGetField(t, TIFFTAG_TILEWIDTH, &tw); TIFFGetField(t, TIFFTAG_TILELENGTH, &tl);
                const size_t tileRow = size_t(TIFFTileRowSize(t)), tileSize = size_t(TIFFTileSize(t));
                if (!tw || !tl || tileRow < size_t(tw) * pix || tileSize < tileRow * tl) return fail();
                std::vector<uint8_t> tile(tileSize), band(scan * std::min<uint32_t>(tl, h));
                for (uint32_t ty = 0; ty < h; ty += tl)
                {
                    const uint32_t rows = std::min<uint32_t>(tl, h - ty);
                    for (uint32_t tx = 0; tx < w; tx += tw)
                    {
                        if (TIFFReadTile(t, tile.data(), tx, ty, 0, 0) < 0) return fail();
                        const size_t cols = size_t(std::min<uint32_t>(tw, w - tx)) * pix;
                        for (uint32_t r = 0; r < rows; ++r)
                            std::memcpy(band.data() + size_t(r) * scan + size_t(tx) * pix, tile.data() + size_t(r) * tileRow, cols);
                    }
                    for (uint32_t r = 0; r < rows; ++r) convertRow(band.data() + size_t(r) * scan, ty + r);
                }
            }
            TIFFClose(t);
            if (assoc && outC == 4)
            {
                // WIC 32bppPRGBA/64bppPRGBA -> straight RGBA conversion
                ScratchImage straight;
                if (SUCCEEDED(PremultiplyAlpha(*img.GetImage(0, 0, 0), TEX_PMALPHA_REVERSE, straight))) img = std::move(straight);
            }
            return Finish(img, known, srgb, flags, am, meta);
        }

        // Anything else (palette, YCbCr, CMYK, 1-bit, planar, tiled odd layouts): libtiff's RGBA reader -> R8G8B8A8.
        hr = img.Initialize2D(DXGI_FORMAT_R8G8B8A8_UNORM, w, h, 1, 1);
        if (FAILED(hr)) { TIFFClose(t); return hr; }
        const Image* im = img.GetImage(0, 0, 0);
        std::vector<uint32_t> rgba(size_t(w) * h);
        if (!TIFFReadRGBAImageOriented(t, w, h, rgba.data(), ORIENTATION_TOPLEFT, 0)) { TIFFClose(t); img.Release(); return E_BADDATA; }
        TIFFClose(t);
        for (uint32_t y = 0; y < h; ++y)
            std::memcpy(im->pixels + size_t(y) * im->rowPitch, rgba.data() + size_t(y) * w, size_t(w) * 4); // ABGR in uint32 = RGBA bytes (LE)
        return Finish(img, known, srgb, flags, nExtra ? TEX_ALPHA_MODE_UNKNOWN : TEX_ALPHA_MODE_OPAQUE, meta);
    }

    HRESULT EncodeTIFFFrame(TIFF* t, const Image& src)
    {
        const Kind k = KindOf(src.format);
        if (k == Kind::Unsupported) return E_NOTSUP;
        ScratchImage hold; const Image* im = nullptr; HRESULT hr;
        uint16_t spp, bps, sf = SAMPLEFORMAT_UINT, photo; bool alpha = false;
        switch (k)
        {
        case Kind::Mono: case Kind::Gray8: hr = ConvTo(src, DXGI_FORMAT_R8_UNORM, hold, im); spp = 1; bps = 8; photo = PHOTOMETRIC_MINISBLACK; break;
        case Kind::Gray16: hr = ConvTo(src, DXGI_FORMAT_R16_UNORM, hold, im); spp = 1; bps = 16; photo = PHOTOMETRIC_MINISBLACK; break;
        case Kind::GrayFloat: hr = ConvTo(src, DXGI_FORMAT_R32_FLOAT, hold, im); spp = 1; bps = 32; sf = SAMPLEFORMAT_IEEEFP; photo = PHOTOMETRIC_MINISBLACK; break;
        case Kind::RGB8: case Kind::RGB565:
            hr = ConvTo(src, IsSRGB(src.format) ? DXGI_FORMAT_R8G8B8A8_UNORM_SRGB : DXGI_FORMAT_R8G8B8A8_UNORM, hold, im); spp = 3; bps = 8; photo = PHOTOMETRIC_RGB; break;
        case Kind::RGBA8: case Kind::RGBA5551: case Kind::Alpha8:
            hr = ConvTo(src, IsSRGB(src.format) ? DXGI_FORMAT_R8G8B8A8_UNORM_SRGB : DXGI_FORMAT_R8G8B8A8_UNORM, hold, im); spp = 4; bps = 8; photo = PHOTOMETRIC_RGB; alpha = true; break;
        case Kind::RGBA16: case Kind::RGBA1010102:
            hr = ConvTo(src, DXGI_FORMAT_R16G16B16A16_UNORM, hold, im); spp = 4; bps = 16; photo = PHOTOMETRIC_RGB; alpha = true; break;
        case Kind::RGBFloat:
            hr = ConvTo(src, DXGI_FORMAT_R32G32B32_FLOAT, hold, im); spp = 3; bps = 32; sf = SAMPLEFORMAT_IEEEFP; photo = PHOTOMETRIC_RGB; break;
        case Kind::RGBAFloat:
            hr = ConvTo(src, DXGI_FORMAT_R32G32B32A32_FLOAT, hold, im); spp = 4; bps = 32; sf = SAMPLEFORMAT_IEEEFP; photo = PHOTOMETRIC_RGB; alpha = true; break;
        default: return E_NOTSUP;
        }
        if (FAILED(hr)) return hr;
        const uint32_t w = uint32_t(im->width), h = uint32_t(im->height);
        TIFFSetField(t, TIFFTAG_IMAGEWIDTH, w); TIFFSetField(t, TIFFTAG_IMAGELENGTH, h);
        TIFFSetField(t, TIFFTAG_SAMPLESPERPIXEL, spp); TIFFSetField(t, TIFFTAG_BITSPERSAMPLE, bps);
        TIFFSetField(t, TIFFTAG_SAMPLEFORMAT, sf); TIFFSetField(t, TIFFTAG_PHOTOMETRIC, photo);
        TIFFSetField(t, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG); TIFFSetField(t, TIFFTAG_COMPRESSION, COMPRESSION_NONE);
        TIFFSetField(t, TIFFTAG_ORIENTATION, ORIENTATION_TOPLEFT); TIFFSetField(t, TIFFTAG_ROWSPERSTRIP, TIFFDefaultStripSize(t, 0));
        TIFFSetField(t, TIFFTAG_SOFTWARE, "DirectXTex");
        if (alpha) { uint16_t ex = EXTRASAMPLE_UNASSALPHA; TIFFSetField(t, TIFFTAG_EXTRASAMPLES, 1, &ex); }
        const size_t inC = (im->format == DXGI_FORMAT_R8G8B8A8_UNORM || im->format == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB) ? 4 : spp;
        const size_t bytes = bps / 8;
        std::vector<uint8_t> line(size_t(w) * spp * bytes);
        for (uint32_t y = 0; y < h; ++y)
        {
            const uint8_t* s = im->pixels + size_t(y) * im->rowPitch;
            if (inC == spp) std::memcpy(line.data(), s, line.size());
            else for (uint32_t x = 0; x < w; ++x) std::memcpy(line.data() + size_t(x) * spp * bytes, s + size_t(x) * inC * bytes, spp * bytes);
            if (TIFFWriteScanline(t, line.data(), y, 0) < 0) return E_FAIL_;
        }
        return TIFFWriteDirectory(t) ? S_OK : E_FAIL_;
    }

    HRESULT EncodeTIFF(const Image* imgs, size_t n, std::vector<uint8_t>& out)
    {
        TIFFSetErrorHandler(TQuiet); TIFFSetWarningHandler(TQuiet);
        std::vector<uint8_t> v; TiffMem mem; mem.wv = &v;
        TIFF* t = TIFFClientOpen("mem", "w", &mem, TRead, TWrite, TSeek, TClose, TSize, TMap, TUnmap);
        if (!t) return E_FAIL_;
        for (size_t i = 0; i < n; ++i)
        {
            HRESULT hr = EncodeTIFFFrame(t, imgs[i]);
            if (FAILED(hr)) { TIFFClose(t); return hr; }
        }
        TIFFClose(t);
        out.swap(v);
        return S_OK;
    }

    int Sniff(const uint8_t* p, size_t n)
    {
        if (n >= 8 && std::memcmp(p, "\x89PNG\r\n\x1a\n", 8) == 0) return DXTN_PNG;
        if (n >= 3 && p[0] == 0xFF && p[1] == 0xD8 && p[2] == 0xFF) return DXTN_JPEG;
        if (n >= 2 && p[0] == 'B' && p[1] == 'M') return DXTN_BMP;
        if (n >= 4 && ((p[0] == 'I' && p[1] == 'I' && p[2] == 42 && p[3] == 0) || (p[0] == 'M' && p[1] == 'M' && p[2] == 0 && p[3] == 42))) return DXTN_TIFF;
        if (n >= 6 && std::memcmp(p, "GIF8", 4) == 0) return DXTN_GIF;
        return 0;
    }

    HRESULT Decode(const uint8_t* src, uint64_t size, uint32_t flags, TexMetadata* meta, ScratchImage& img)
    {
        if (!src || !size) return E_INVALIDARG;
        switch (Sniff(src, size_t(size)))
        {
        case DXTN_PNG: return DecodePNG(src, size_t(size), flags, meta, img);
        case DXTN_JPEG: return DecodeJPEG(src, size_t(size), flags, meta, img);
        case DXTN_BMP: return DecodeBMP(src, size_t(size), flags, meta, img);
        case DXTN_TIFF: return DecodeTIFF(src, size_t(size), flags, meta, img);
        default: return E_NOTSUP;  // GIF, JPEG XR (WMP), ICO, HEIF: not implemented on Linux
        }
    }
}

// ---------------------------------------------------------------- C ABI
DXTN_API int32_t dxtn_wic_load(const uint8_t* src, uint64_t size, uint32_t flags, dxtn_meta* meta, void** out)
try
{
    ScratchImage s; TexMetadata m{};
    HRESULT hr = Decode(src, size, flags, &m, s);
    if (SUCCEEDED(hr))
    {
        FromMeta(m, meta);
        // keep the alpha mode on the image's own metadata as DirectXTex does
        s.OverrideFormat(m.format);
    }
    return Out(hr, std::move(s), out);
}
catch (...) { return HrFromException(); }

DXTN_API int32_t dxtn_wic_metadata(const uint8_t* src, uint64_t size, uint32_t flags, dxtn_meta* meta)
try
{
    ScratchImage s; TexMetadata m{};
    HRESULT hr = Decode(src, size, flags, &m, s);
    if (SUCCEEDED(hr)) FromMeta(m, meta);
    return hr;
}
catch (...) { return HrFromException(); }

// quality < 0: codec default (JPEG 0.9). Several images: TIFF only (multi-frame), like WIC.
DXTN_API int32_t dxtn_wic_save(const dxtn_image* imgs, uint64_t n, uint32_t flags, int32_t container, float quality, void** blob)
try
{
    *blob = nullptr;
    if (!imgs || !n) return E_INVALIDARG;
    auto v = ToImages(imgs, n);
    std::vector<uint8_t> bytes;
    HRESULT hr;
    if (n > 1 && container != DXTN_TIFF) return E_NOTSUP;
    switch (container)
    {
    case DXTN_PNG: hr = EncodePNG(v[0], flags, bytes); break;
    case DXTN_JPEG: hr = EncodeJPEG(v[0], flags, quality, bytes); break;
    case DXTN_BMP: hr = EncodeBMP(v[0], flags, bytes); break;
    case DXTN_TIFF: hr = EncodeTIFF(v.data(), v.size(), bytes); break;
    default: return E_NOTSUP;
    }
    if (FAILED(hr)) return hr;
    Blob b;
    hr = ToBlob(bytes, b);
    return OutBlob(hr, std::move(b), blob);
}
catch (...) { return HrFromException(); }
