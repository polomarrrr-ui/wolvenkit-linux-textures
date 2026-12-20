// TexHelper implementation for Linux: DirectXTex through libDirectXTexNetNative. Licence: MIT.
using System;
using System.IO;

namespace DirectXTexNet
{
    public sealed unsafe class TexHelperImpl : TexHelper
    {
        // WIC container GUIDs (GUID_ContainerFormat*), so callers that pass GetWICCodec() results keep working.
        private static readonly Guid Bmp = new("0af1d87e-fcfe-4188-bdeb-a7906471cbe3");
        private static readonly Guid Jpeg = new("19e4a5aa-5662-4fc5-a0c0-1758028e1057");
        private static readonly Guid Png = new("1b7cfaf4-713f-473c-bbcd-6137425faeaf");
        private static readonly Guid Tiff = new("163bcc30-e2e9-4f0b-961d-a3e9fdb788a3");
        private static readonly Guid Gif = new("1f8a5601-7d4d-4cbd-9c82-1bc8d4eeb9a5");
        private static readonly Guid Wmp = new("57a37caa-367a-4540-916b-f183c5093a4b");
        private static readonly Guid Ico = new("a3a860c4-338f-4c17-919a-fba4b5628f21");
        private static readonly Guid Heif = new("e1e62521-6787-405b-a339-500715b5763f");

        public TexHelperImpl()
        {
            Native.EnsureLoaded();
            if (Native.dxtn_version() < 1) throw new InvalidOperationException("libDirectXTexNetNative is too old.");
        }

        internal static int ContainerOf(Guid g)
        {
            if (g == Png) return (int)WICCodecs.PNG;
            if (g == Jpeg) return (int)WICCodecs.JPEG;
            if (g == Bmp) return (int)WICCodecs.BMP;
            if (g == Tiff) return (int)WICCodecs.TIFF;
            if (g == Gif) return (int)WICCodecs.GIF;
            if (g == Wmp) return (int)WICCodecs.WMP;
            if (g == Ico) return (int)WICCodecs.ICO;
            if (g == Heif) return (int)WICCodecs.HEIF;
            return 0;
        }

        public override Guid GetWICCodec(WICCodecs codec) => codec switch
        {
            WICCodecs.BMP => Bmp, WICCodecs.JPEG => Jpeg, WICCodecs.PNG => Png, WICCodecs.TIFF => Tiff,
            WICCodecs.GIF => Gif, WICCodecs.WMP => Wmp, WICCodecs.ICO => Ico, WICCodecs.HEIF => Heif,
            _ => Guid.Empty,
        };

        public override IntPtr GetWICFactory(bool iswic2) => IntPtr.Zero;
        public override void SetWICFactory(IntPtr pWIC) { }

        public override void SetOmpMaxThreadCount(int maxThreadCount) => Native.dxtn_set_omp_max_threads(maxThreadCount);

        // ---- format helpers
        private static bool Q(DXGI_FORMAT f, int what, int arg = 0) => Native.dxtn_fmt_query((int)f, what, arg) != 0;
        public override bool IsValid(DXGI_FORMAT fmt) => Q(fmt, 0);
        public override bool IsCompressed(DXGI_FORMAT fmt) => Q(fmt, 1);
        public override bool IsPacked(DXGI_FORMAT fmt) => Q(fmt, 2);
        public override bool IsVideo(DXGI_FORMAT fmt) => Q(fmt, 3);
        public override bool IsPlanar(DXGI_FORMAT fmt) => Q(fmt, 4);
        public override bool IsPalettized(DXGI_FORMAT fmt) => Q(fmt, 5);
        public override bool IsDepthStencil(DXGI_FORMAT fmt) => Q(fmt, 6);
        public override bool IsSRGB(DXGI_FORMAT fmt) => Q(fmt, 7);
        public override bool IsTypeless(DXGI_FORMAT fmt, bool partialTypeless) => Q(fmt, 8, partialTypeless ? 1 : 0);
        public override bool HasAlpha(DXGI_FORMAT fmt) => Q(fmt, 9);
        public override int BitsPerPixel(DXGI_FORMAT fmt) => Native.dxtn_fmt_query((int)fmt, 10, 0);
        public override int BitsPerColor(DXGI_FORMAT fmt) => Native.dxtn_fmt_query((int)fmt, 11, 0);
        public override bool IsBGR(DXGI_FORMAT fmt) => Q(fmt, 12);
        public override int BytesPerBlock(DXGI_FORMAT fmt) => Native.dxtn_fmt_query((int)fmt, 13, 0);
        public override DXGI_FORMAT MakeSRGB(DXGI_FORMAT fmt) => (DXGI_FORMAT)Native.dxtn_fmt_query((int)fmt, 20, 0);
        public override DXGI_FORMAT MakeLinear(DXGI_FORMAT fmt) => (DXGI_FORMAT)Native.dxtn_fmt_query((int)fmt, 21, 0);
        public override DXGI_FORMAT MakeTypeless(DXGI_FORMAT fmt) => (DXGI_FORMAT)Native.dxtn_fmt_query((int)fmt, 22, 0);
        public override DXGI_FORMAT MakeTypelessUNORM(DXGI_FORMAT fmt) => (DXGI_FORMAT)Native.dxtn_fmt_query((int)fmt, 23, 0);
        public override DXGI_FORMAT MakeTypelessFLOAT(DXGI_FORMAT fmt) => (DXGI_FORMAT)Native.dxtn_fmt_query((int)fmt, 24, 0);

        public override void ComputePitch(DXGI_FORMAT fmt, int width, int height, out long rowPitch, out long slicePitch, CP_FLAGS flags)
        {
            Native.Check(Native.dxtn_compute_pitch((int)fmt, (ulong)width, (ulong)height, (uint)flags, out var r, out var s));
            rowPitch = (long)r; slicePitch = (long)s;
        }

        public override long ComputeScanlines(DXGI_FORMAT fmt, int height) => (long)Native.dxtn_compute_scanlines((int)fmt, (ulong)height);

        public override int ComputeImageIndex(TexMetadata metadata, int mip, int item, int slice)
        {
            ulong r = Native.dxtn_compute_index(NMeta.From(metadata), (ulong)mip, (ulong)item, (ulong)slice);
            return r == ulong.MaxValue ? IndexOutOfRange : (int)r;
        }

        // ---- metadata
        public override TexMetadata GetMetadataFromDDSMemory(IntPtr pSource, long size, DDS_FLAGS flags)
        { Native.Check(Native.dxtn_get_metadata_dds((byte*)pSource, (ulong)size, (uint)flags, out var m)); return m.ToManaged(); }
        public override TexMetadata GetMetadataFromHDRMemory(IntPtr pSource, long size)
        { Native.Check(Native.dxtn_get_metadata_hdr((byte*)pSource, (ulong)size, out var m)); return m.ToManaged(); }
        public override TexMetadata GetMetadataFromTGAMemory(IntPtr pSource, long size)
        { Native.Check(Native.dxtn_get_metadata_tga((byte*)pSource, (ulong)size, out var m)); return m.ToManaged(); }
        public override TexMetadata GetMetadataFromWICMemory(IntPtr pSource, long size, WIC_FLAGS flags)
        { Native.Check(Native.dxtn_wic_metadata((byte*)pSource, (ulong)size, (uint)flags, out var m)); return m.ToManaged(); }

        private delegate T FromMem<T>(IntPtr p, long size);
        private static T FromFile<T>(string file, FromMem<T> f)
        {
            var bytes = File.ReadAllBytes(file);
            fixed (byte* p = bytes) return f((IntPtr)p, bytes.Length);
        }

        public override TexMetadata GetMetadataFromDDSFile(string szFile, DDS_FLAGS flags) => FromFile(szFile, (p, n) => GetMetadataFromDDSMemory(p, n, flags));
        public override TexMetadata GetMetadataFromHDRFile(string szFile) => FromFile(szFile, GetMetadataFromHDRMemory);
        public override TexMetadata GetMetadataFromTGAFile(string szFile) => FromFile(szFile, GetMetadataFromTGAMemory);
        public override TexMetadata GetMetadataFromWICFile(string szFile, WIC_FLAGS flags) => FromFile(szFile, (p, n) => GetMetadataFromWICMemory(p, n, flags));

        // ---- creation
        public override ScratchImage Initialize(TexMetadata mdata, CP_FLAGS flags)
        {
            Native.Check(Native.dxtn_initialize(NMeta.From(mdata), (uint)flags, out var h));
            return new OwnedScratchImage(h);
        }

        public override ScratchImage Initialize1D(DXGI_FORMAT fmt, int length, int arraySize, int mipLevels, CP_FLAGS flags) =>
            Initialize(new TexMetadata(length, 1, 1, arraySize, mipLevels, 0, 0, fmt, TEX_DIMENSION.TEXTURE1D), flags);

        public override ScratchImage Initialize2D(DXGI_FORMAT fmt, int width, int height, int arraySize, int mipLevels, CP_FLAGS flags) =>
            Initialize(new TexMetadata(width, height, 1, arraySize, mipLevels, 0, 0, fmt, TEX_DIMENSION.TEXTURE2D), flags);

        public override ScratchImage Initialize3D(DXGI_FORMAT fmt, int width, int height, int depth, int mipLevels, CP_FLAGS flags) =>
            Initialize(new TexMetadata(width, height, depth, 1, mipLevels, 0, 0, fmt, TEX_DIMENSION.TEXTURE3D), flags);

        public override ScratchImage InitializeCube(DXGI_FORMAT fmt, int width, int height, int nCubes, int mipLevels, CP_FLAGS flags) =>
            Initialize(new TexMetadata(width, height, 1, nCubes * 6, mipLevels, TEX_MISC_FLAG.TEXTURECUBE, 0, fmt, TEX_DIMENSION.TEXTURE2D), flags);

        public override ScratchImage InitializeTemporary(Image[] images, TexMetadata metadata, params IDisposable[] takeOwnershipOf) =>
            new TemporaryScratchImage(images, metadata, takeOwnershipOf);

        // ---- loading
        public override ScratchImage LoadFromDDSMemory(IntPtr pSource, long size, DDS_FLAGS flags, out TexMetadata metadata)
        {
            Native.Check(Native.dxtn_load_dds((byte*)pSource, (ulong)size, (uint)flags, out var m, out var h));
            metadata = m.ToManaged();
            return new OwnedScratchImage(h);
        }

        public override ScratchImage LoadFromDDSFile(string szFile, DDS_FLAGS flags, out TexMetadata metadata)
        {
            var bytes = File.ReadAllBytes(szFile);
            fixed (byte* p = bytes) return LoadFromDDSMemory((IntPtr)p, bytes.Length, flags, out metadata);
        }

        public override ScratchImage LoadFromHDRMemory(IntPtr pSource, long size)
        { Native.Check(Native.dxtn_load_hdr((byte*)pSource, (ulong)size, out _, out var h)); return new OwnedScratchImage(h); }
        public override ScratchImage LoadFromTGAMemory(IntPtr pSource, long size)
        { Native.Check(Native.dxtn_load_tga((byte*)pSource, (ulong)size, out _, out var h)); return new OwnedScratchImage(h); }
        public override ScratchImage LoadFromWICMemory(IntPtr pSource, long size, WIC_FLAGS flags)
        { Native.Check(Native.dxtn_wic_load((byte*)pSource, (ulong)size, (uint)flags, out _, out var h)); return new OwnedScratchImage(h); }

        public override ScratchImage LoadFromHDRFile(string szFile) => FromFile(szFile, LoadFromHDRMemory);
        public override ScratchImage LoadFromTGAFile(string szFile) => FromFile(szFile, LoadFromTGAMemory);
        public override ScratchImage LoadFromWICFile(string szFile, WIC_FLAGS flags) => FromFile(szFile, (p, n) => LoadFromWICMemory(p, n, flags));

        // ---- misc
        public override void CopyRectangle(Image srcImage, int srcX, int srcY, int srcWidth, int srcHeight, Image dstImage, TEX_FILTER_FLAGS filter, int xOffset, int yOffset) =>
            Native.Check(Native.dxtn_copy_rectangle(NImage.From(srcImage), (ulong)srcX, (ulong)srcY, (ulong)srcWidth, (ulong)srcHeight,
                NImage.From(dstImage), (uint)filter, (ulong)xOffset, (ulong)yOffset));

        public override void ComputeMSE(Image image1, Image image2, out float mse, out MseV mseV, CMSE_FLAGS flags)
        {
            float* v = stackalloc float[4];
            Native.Check(Native.dxtn_compute_mse(NImage.From(image1), NImage.From(image2), (uint)flags, out mse, v));
            mseV = new MseV { V0 = v[0], V1 = v[1], V2 = v[2], V3 = v[3] };
        }

        public override bool IsSupportedTexture(IntPtr pDevice, TexMetadata metadata) => false;

        public override ScratchImage CaptureTexture(IntPtr pDevice, IntPtr pContext, IntPtr pSource) =>
            throw new PlatformNotSupportedException("Direct3D 11 is not available on this platform.");
    }
}
