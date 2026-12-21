// ScratchImage implementations for Linux (owned native image, or temporary view over caller images). Licence: MIT.
using System;
using System.IO;
using System.Runtime.InteropServices;

namespace DirectXTexNet
{
    /// <summary>Stream over a native DirectX::Blob; frees the blob on dispose.</summary>
    internal sealed unsafe class BlobStream : UnmanagedMemoryStream
    {
        private IntPtr _blob;

        private BlobStream(IntPtr blob, byte* p, long size) : base(p, size, size, FileAccess.Read) { _blob = blob; }

        internal static BlobStream Take(IntPtr blob) => new(blob, Native.dxtn_blob_ptr(blob), (long)Native.dxtn_blob_size(blob));

        protected override void Dispose(bool disposing)
        {
            base.Dispose(disposing);
            if (_blob != IntPtr.Zero) { Native.dxtn_blob_delete(_blob); _blob = IntPtr.Zero; }
        }

        internal static void WriteTo(IntPtr blob, string file)
        {
            using var s = Take(blob);
            using var f = new FileStream(file, FileMode.Create, FileAccess.Write, FileShare.None);
            s.CopyTo(f);
        }
    }

    internal abstract unsafe class ScratchImageBase : ScratchImage
    {
        // ---- what each kind provides
        protected abstract NImage[] Images();
        protected abstract NMeta Meta();
        internal NImage[] NativeImages => Images();
        internal NMeta NativeMeta => Meta();

        protected void ThrowIfDisposed()
        {
            if (IsDisposed) throw new ObjectDisposedException(GetType().Name);
        }

        // Checks a native result and keeps this object (and so its native image) reachable until the native call has
        // returned: without it the JIT may treat `this` as dead during the call and the finalizer could free the pixels
        // being read (review 2026-12-21, "not shown" item, added as insurance).
        protected void CheckAlive(int hr)
        {
            GC.KeepAlive(this);
            Native.Check(hr);
        }

        public override int GetImageCount() { ThrowIfDisposed(); return Images().Length; }

        public override int ComputeImageIndex(int mip, int item, int slice)
        {
            ThrowIfDisposed();
            var m = Meta();
            ulong r = Native.dxtn_compute_index(m, (ulong)mip, (ulong)item, (ulong)slice);
            return r == ulong.MaxValue ? TexHelper.Instance.IndexOutOfRange : (int)r;
        }

        public override Image GetImage(int idx)
        {
            ThrowIfDisposed();
            var imgs = Images();
            if (idx < 0 || idx >= imgs.Length) throw new IndexOutOfRangeException();
            return imgs[idx].ToManaged(this);
        }

        public override Image GetImage(int mip, int item, int slice)
        {
            int idx = ComputeImageIndex(mip, item, slice);
            if (idx < 0) throw new IndexOutOfRangeException();
            return GetImage(idx);
        }

        public override TexMetadata GetMetadata() { ThrowIfDisposed(); return Meta().ToManaged(); }

        // ---- helpers to run a native op on all images or one image
        protected delegate int Op(NImage* imgs, ulong n, in NMeta meta, int single, out IntPtr h);

        protected ScratchImage RunAll(Op op)
        {
            ThrowIfDisposed();
            var imgs = Images(); var meta = Meta();
            fixed (NImage* p = imgs)
            {
                CheckAlive(op(p, (ulong)imgs.Length, meta, 0, out var h));
                return new OwnedScratchImage(h);
            }
        }

        protected ScratchImage RunOne(int index, Op op)
        {
            ThrowIfDisposed();
            var imgs = Images();
            if (index < 0 || index >= imgs.Length) throw new IndexOutOfRangeException();
            var one = imgs[index]; var meta = Meta();
            CheckAlive(op(&one, 1, meta, 1, out var h));
            return new OwnedScratchImage(h);
        }

        private NImage[] Slice(int start, int count)
        {
            var imgs = Images();
            if (start < 0 || count < 1 || start + count > imgs.Length) throw new IndexOutOfRangeException();
            var r = new NImage[count];
            Array.Copy(imgs, start, r, 0, count);
            return r;
        }

        // ---- copies
        public override ScratchImage CreateImageCopy(int imageIndex, bool allow1D, CP_FLAGS flags)
        {
            ThrowIfDisposed();
            var img = Slice(imageIndex, 1)[0];
            CheckAlive(Native.dxtn_init_from_image(img, allow1D ? 1 : 0, (uint)flags, out var h));
            return new OwnedScratchImage(h);
        }

        public override ScratchImage CreateArrayCopy(int startIndex, int nImages, bool allow1D, CP_FLAGS flags)
        {
            ThrowIfDisposed();
            var s = Slice(startIndex, nImages);
            fixed (NImage* p = s) { CheckAlive(Native.dxtn_init_array_from_images(p, (ulong)s.Length, allow1D ? 1 : 0, (uint)flags, out var h)); return new OwnedScratchImage(h); }
        }

        public override ScratchImage CreateCubeCopy(int startIndex, int nImages, CP_FLAGS flags)
        {
            ThrowIfDisposed();
            var s = Slice(startIndex, nImages);
            fixed (NImage* p = s) { CheckAlive(Native.dxtn_init_cube_from_images(p, (ulong)s.Length, (uint)flags, out var h)); return new OwnedScratchImage(h); }
        }

        public override ScratchImage CreateVolumeCopy(int startIndex, int depth, CP_FLAGS flags)
        {
            ThrowIfDisposed();
            var s = Slice(startIndex, depth);
            fixed (NImage* p = s) { CheckAlive(Native.dxtn_init_3d_from_images(p, (ulong)s.Length, (uint)flags, out var h)); return new OwnedScratchImage(h); }
        }

        public override ScratchImage CreateCopyWithEmptyMipMaps(int levels, DXGI_FORMAT fmt, CP_FLAGS flags, bool zeroOutMipMaps)
        {
            // Same steps as the Windows implementation: new 2D/cube image with "levels" mips, copy mip 0 of each item.
            ThrowIfDisposed();
            var m = Meta();
            var nm = new NMeta
            {
                Width = m.Width, Height = m.Height, Depth = 1, ArraySize = m.ArraySize, MipLevels = (ulong)levels,
                MiscFlags = m.MiscFlags & 0x4u /* TEXTURECUBE */, MiscFlags2 = 0, Format = (int)fmt, Dimension = (int)TEX_DIMENSION.TEXTURE2D,
            };
            CheckAlive(Native.dxtn_initialize(nm, (uint)flags, out var h));
            var result = new OwnedScratchImage(h);
            try
            {
                var dstImgs = result.NativeImages; var dstMeta = result.NativeMeta;
                for (ulong item = 0; item < m.ArraySize; item++)
                {
                    var src = Images()[(int)Native.dxtn_compute_index(m, 0, item, 0)];
                    var dst = dstImgs[(int)Native.dxtn_compute_index(dstMeta, 0, item, 0)];
                    CheckAlive(Native.dxtn_copy_rectangle(src, 0, 0, m.Width, m.Height, dst, 0, 0, 0));
                    if (zeroOutMipMaps)
                    {
                        for (ulong mip = 1; mip < dstMeta.MipLevels; mip++)
                        {
                            var mi = dstImgs[(int)Native.dxtn_compute_index(dstMeta, mip, item, 0)];
                            new Span<byte>((void*)mi.Pixels, checked((int)(mi.RowPitch * mi.Height))).Clear();
                        }
                    }
                }
                return result;
            }
            catch
            {
                result.Dispose();
                throw;
            }
        }

        // ---- saving
        public override UnmanagedMemoryStream SaveToDDSMemory(int imageIndex, DDS_FLAGS flags)
        {
            ThrowIfDisposed();
            var one = Slice(imageIndex, 1);
            var m = OneImageMeta(one[0]);
            fixed (NImage* p = one) { CheckAlive(Native.dxtn_save_dds(p, 1, m, (uint)flags, out var b)); return BlobStream.Take(b); }
        }

        public override UnmanagedMemoryStream SaveToDDSMemory(DDS_FLAGS flags)
        {
            ThrowIfDisposed();
            var imgs = Images(); var m = Meta();
            fixed (NImage* p = imgs) { CheckAlive(Native.dxtn_save_dds(p, (ulong)imgs.Length, m, (uint)flags, out var b)); return BlobStream.Take(b); }
        }

        public override void SaveToDDSFile(int imageIndex, DDS_FLAGS flags, string szFile) { using var s = SaveToDDSMemory(imageIndex, flags); WriteFile(s, szFile); }
        public override void SaveToDDSFile(DDS_FLAGS flags, string szFile) { using var s = SaveToDDSMemory(flags); WriteFile(s, szFile); }

        public override UnmanagedMemoryStream SaveToHDRMemory(int imageIndex)
        {
            ThrowIfDisposed();
            var img = Slice(imageIndex, 1)[0];
            CheckAlive(Native.dxtn_save_hdr(img, out var b));
            return BlobStream.Take(b);
        }

        public override void SaveToHDRFile(int imageIndex, string szFile) { using var s = SaveToHDRMemory(imageIndex); WriteFile(s, szFile); }

        public override UnmanagedMemoryStream SaveToTGAMemory(int imageIndex)
        {
            ThrowIfDisposed();
            var img = Slice(imageIndex, 1)[0];
            CheckAlive(Native.dxtn_save_tga(img, out var b));
            return BlobStream.Take(b);
        }

        public override void SaveToTGAFile(int imageIndex, string szFile) { using var s = SaveToTGAMemory(imageIndex); WriteFile(s, szFile); }

        private UnmanagedMemoryStream SaveWic(int start, int count, WIC_FLAGS flags, int container, float quality)
        {
            ThrowIfDisposed();
            var s = Slice(start, count);
            fixed (NImage* p = s) { CheckAlive(Native.dxtn_wic_save(p, (ulong)s.Length, (uint)flags, container, quality, out var b)); return BlobStream.Take(b); }
        }

        public override UnmanagedMemoryStream SaveToWICMemory(int imageIndex, WIC_FLAGS flags, Guid guidContainerFormat) =>
            SaveWic(imageIndex, 1, flags, TexHelperImpl.ContainerOf(guidContainerFormat), -1f);

        public override UnmanagedMemoryStream SaveToWICMemory(int startIndex, int nImages, WIC_FLAGS flags, Guid guidContainerFormat) =>
            SaveWic(startIndex, nImages, flags, TexHelperImpl.ContainerOf(guidContainerFormat), -1f);

        public override void SaveToWICFile(int imageIndex, WIC_FLAGS flags, Guid guidContainerFormat, string szFile)
        { using var s = SaveToWICMemory(imageIndex, flags, guidContainerFormat); WriteFile(s, szFile); }

        public override void SaveToWICFile(int startIndex, int nImages, WIC_FLAGS flags, Guid guidContainerFormat, string szFile)
        { using var s = SaveToWICMemory(startIndex, nImages, flags, guidContainerFormat); WriteFile(s, szFile); }

        public override UnmanagedMemoryStream SaveToJPGMemory(int imageIndex, float quality) => SaveWic(imageIndex, 1, WIC_FLAGS.NONE, (int)WICCodecs.JPEG, quality);

        public override void SaveToJPGFile(int imageIndex, float quality, string szFile) { using var s = SaveToJPGMemory(imageIndex, quality); WriteFile(s, szFile); }

        private static void WriteFile(Stream s, string file)
        {
            using var f = new FileStream(file, FileMode.Create, FileAccess.Write, FileShare.None);
            s.CopyTo(f);
        }

        private static NMeta OneImageMeta(NImage i) => new()
        {
            Width = i.Width, Height = i.Height, Depth = 1, ArraySize = 1, MipLevels = 1, Format = i.Format, Dimension = (int)TEX_DIMENSION.TEXTURE2D,
        };

        // ---- operations
        public override ScratchImage FlipRotate(int imageIndex, TEX_FR_FLAGS flags) =>
            RunOne(imageIndex, (NImage* p, ulong n, in NMeta m, int s, out IntPtr h) => Native.dxtn_flip_rotate(p, n, m, s, (uint)flags, out h));
        public override ScratchImage FlipRotate(TEX_FR_FLAGS flags) =>
            RunAll((NImage* p, ulong n, in NMeta m, int s, out IntPtr h) => Native.dxtn_flip_rotate(p, n, m, s, (uint)flags, out h));

        public override ScratchImage Resize(int imageIndex, int width, int height, TEX_FILTER_FLAGS filter) =>
            RunOne(imageIndex, (NImage* p, ulong n, in NMeta m, int s, out IntPtr h) => Native.dxtn_resize(p, n, m, s, (ulong)width, (ulong)height, (uint)filter, out h));
        public override ScratchImage Resize(int width, int height, TEX_FILTER_FLAGS filter) =>
            RunAll((NImage* p, ulong n, in NMeta m, int s, out IntPtr h) => Native.dxtn_resize(p, n, m, s, (ulong)width, (ulong)height, (uint)filter, out h));

        public override ScratchImage Convert(int imageIndex, DXGI_FORMAT format, TEX_FILTER_FLAGS filter, float threshold) =>
            RunOne(imageIndex, (NImage* p, ulong n, in NMeta m, int s, out IntPtr h) => Native.dxtn_convert(p, n, m, s, (int)format, (uint)filter, threshold, out h));
        public override ScratchImage Convert(DXGI_FORMAT format, TEX_FILTER_FLAGS filter, float threshold) =>
            RunAll((NImage* p, ulong n, in NMeta m, int s, out IntPtr h) => Native.dxtn_convert(p, n, m, s, (int)format, (uint)filter, threshold, out h));

        public override ScratchImage ConvertToSinglePlane(int imageIndex) =>
            RunOne(imageIndex, (NImage* p, ulong n, in NMeta m, int s, out IntPtr h) => Native.dxtn_convert_single_plane(p, n, m, s, out h));
        public override ScratchImage ConvertToSinglePlane() =>
            RunAll((NImage* p, ulong n, in NMeta m, int s, out IntPtr h) => Native.dxtn_convert_single_plane(p, n, m, s, out h));

        public override ScratchImage GenerateMipMaps(int imageIndex, TEX_FILTER_FLAGS filter, int levels, bool allow1D) =>
            RunOne(imageIndex, (NImage* p, ulong n, in NMeta m, int s, out IntPtr h) => Native.dxtn_generate_mipmaps(p, n, m, s, (uint)filter, (ulong)levels, allow1D ? 1 : 0, out h));
        public override ScratchImage GenerateMipMaps(TEX_FILTER_FLAGS filter, int levels) =>
            RunAll((NImage* p, ulong n, in NMeta m, int s, out IntPtr h) => Native.dxtn_generate_mipmaps(p, n, m, s, (uint)filter, (ulong)levels, 0, out h));

        public override ScratchImage GenerateMipMaps3D(int startIndex, int depth, TEX_FILTER_FLAGS filter, int levels)
        {
            ThrowIfDisposed();
            var s = Slice(startIndex, depth); var meta = Meta();
            fixed (NImage* p = s) { CheckAlive(Native.dxtn_generate_mipmaps_3d(p, (ulong)s.Length, meta, 1, (uint)filter, (ulong)levels, out var h)); return new OwnedScratchImage(h); }
        }
        public override ScratchImage GenerateMipMaps3D(TEX_FILTER_FLAGS filter, int levels) =>
            RunAll((NImage* p, ulong n, in NMeta m, int s, out IntPtr h) => Native.dxtn_generate_mipmaps_3d(p, n, m, s, (uint)filter, (ulong)levels, out h));

        public override ScratchImage PremultiplyAlpha(int imageIndex, TEX_PMALPHA_FLAGS flags) =>
            RunOne(imageIndex, (NImage* p, ulong n, in NMeta m, int s, out IntPtr h) => Native.dxtn_premultiply_alpha(p, n, m, s, (uint)flags, out h));
        public override ScratchImage PremultiplyAlpha(TEX_PMALPHA_FLAGS flags) =>
            RunAll((NImage* p, ulong n, in NMeta m, int s, out IntPtr h) => Native.dxtn_premultiply_alpha(p, n, m, s, (uint)flags, out h));

        public override ScratchImage Compress(int imageIndex, DXGI_FORMAT format, TEX_COMPRESS_FLAGS compress, float threshold) =>
            RunOne(imageIndex, (NImage* p, ulong n, in NMeta m, int s, out IntPtr h) => Native.dxtn_compress(p, n, m, s, (int)format, (uint)compress, threshold, out h));
        public override ScratchImage Compress(DXGI_FORMAT format, TEX_COMPRESS_FLAGS compress, float threshold) =>
            RunAll((NImage* p, ulong n, in NMeta m, int s, out IntPtr h) => Native.dxtn_compress(p, n, m, s, (int)format, (uint)compress, threshold, out h));

        // No Direct3D 11 on Linux: the GPU overloads compress on the CPU (all threads), with the default alpha threshold.
        public override ScratchImage Compress(int imageIndex, IntPtr pDevice, DXGI_FORMAT format, TEX_COMPRESS_FLAGS compress, float alphaWeight) =>
            Compress(imageIndex, format, compress | TEX_COMPRESS_FLAGS.PARALLEL, 0.5f);
        public override ScratchImage Compress(IntPtr pDevice, DXGI_FORMAT format, TEX_COMPRESS_FLAGS compress, float alphaWeight) =>
            Compress(format, compress | TEX_COMPRESS_FLAGS.PARALLEL, 0.5f);

        public override ScratchImage Decompress(int imageIndex, DXGI_FORMAT format) =>
            RunOne(imageIndex, (NImage* p, ulong n, in NMeta m, int s, out IntPtr h) => Native.dxtn_decompress(p, n, m, s, (int)format, out h));
        public override ScratchImage Decompress(DXGI_FORMAT format) =>
            RunAll((NImage* p, ulong n, in NMeta m, int s, out IntPtr h) => Native.dxtn_decompress(p, n, m, s, (int)format, out h));

        public override ScratchImage ComputeNormalMap(int imageIndex, CNMAP_FLAGS flags, float amplitude, DXGI_FORMAT format) =>
            RunOne(imageIndex, (NImage* p, ulong n, in NMeta m, int s, out IntPtr h) => Native.dxtn_compute_normal_map(p, n, m, s, (uint)flags, amplitude, (int)format, out h));
        public override ScratchImage ComputeNormalMap(CNMAP_FLAGS flags, float amplitude, DXGI_FORMAT format) =>
            RunAll((NImage* p, ulong n, in NMeta m, int s, out IntPtr h) => Native.dxtn_compute_normal_map(p, n, m, s, (uint)flags, amplitude, (int)format, out h));

        private void Evaluate(NImage[] imgs, int single, EvaluatePixelsDelegate f)
        {
            NEvalFn fn = (px, w, y) => f(px, (nint)w, (nint)y);
            var meta = Meta();
            fixed (NImage* p = imgs) { CheckAlive(Native.dxtn_evaluate_image(p, (ulong)imgs.Length, meta, single, Marshal.GetFunctionPointerForDelegate(fn))); }
            GC.KeepAlive(fn);
        }

        public override void EvaluateImage(int imageIndex, EvaluatePixelsDelegate pixelFunc) { ThrowIfDisposed(); Evaluate(Slice(imageIndex, 1), 1, pixelFunc); }
        public override void EvaluateImage(EvaluatePixelsDelegate pixelFunc) { ThrowIfDisposed(); Evaluate(Images(), 0, pixelFunc); }

        private ScratchImage Transform(NImage[] imgs, int single, TransformPixelsDelegate f)
        {
            NTransformFn fn = (o, i, w, y) => f(o, i, (nint)w, (nint)y);
            var meta = Meta();
            try
            {
                fixed (NImage* p = imgs)
                {
                    CheckAlive(Native.dxtn_transform_image(p, (ulong)imgs.Length, meta, single, Marshal.GetFunctionPointerForDelegate(fn), out var h));
                    return new OwnedScratchImage(h);
                }
            }
            finally { GC.KeepAlive(fn); }
        }

        public override ScratchImage TransformImage(int imageIndex, TransformPixelsDelegate pixelFunc) { ThrowIfDisposed(); return Transform(Slice(imageIndex, 1), 1, pixelFunc); }
        public override ScratchImage TransformImage(TransformPixelsDelegate pixelFunc) { ThrowIfDisposed(); return Transform(Images(), 0, pixelFunc); }

        // ---- Direct3D 11 (Windows only)
        private static PlatformNotSupportedException NoD3D() => new("Direct3D 11 is not available on this platform.");
        public override IntPtr CreateTexture(IntPtr pDevice) => throw NoD3D();
        public override IntPtr CreateShaderResourceView(IntPtr pDevice) => throw NoD3D();
        public override IntPtr CreateTextureEx(IntPtr pDevice, D3D11_USAGE usage, D3D11_BIND_FLAG bindFlags, D3D11_CPU_ACCESS_FLAG cpuAccessFlags, D3D11_RESOURCE_MISC_FLAG miscFlags, CREATETEX_FLAGS flags) => throw NoD3D();
        public override IntPtr CreateShaderResourceViewEx(IntPtr pDevice, D3D11_USAGE usage, D3D11_BIND_FLAG bindFlags, D3D11_CPU_ACCESS_FLAG cpuAccessFlags, D3D11_RESOURCE_MISC_FLAG miscFlags, CREATETEX_FLAGS flags) => throw NoD3D();
    }

    /// <summary>A ScratchImage that owns a native DirectX::ScratchImage.</summary>
    internal sealed unsafe class OwnedScratchImage : ScratchImageBase
    {
        private IntPtr _h;
        private NImage[] _images;
        private NMeta _meta;

        internal OwnedScratchImage(IntPtr handle)
        {
            if (handle == IntPtr.Zero) throw new ArgumentNullException(nameof(handle));
            _h = handle;
            Refresh();
        }

        private void Refresh()
        {
            Native.dxtn_scratch_query(_h, out _meta, out var n, out _, out _);
            _images = new NImage[n];
            fixed (NImage* p = _images) Native.dxtn_scratch_images(_h, p, n);
            GC.KeepAlive(this);
        }

        protected override NImage[] Images() => _images;
        protected override NMeta Meta() => _meta;

        public override bool IsDisposed => _h == IntPtr.Zero;

        public override bool OverrideFormat(DXGI_FORMAT f)
        {
            ThrowIfDisposed();
            bool ok = Native.dxtn_scratch_override_format(_h, (int)f) != 0;
            if (ok) Refresh();
            GC.KeepAlive(this);
            return ok;
        }

        public override bool OwnsData() => true;

        public override IntPtr GetPixels() { ThrowIfDisposed(); Native.dxtn_scratch_query(_h, out _, out _, out var p, out _); GC.KeepAlive(this); return p; }

        public override long GetPixelsSize() { ThrowIfDisposed(); Native.dxtn_scratch_query(_h, out _, out _, out _, out var s); GC.KeepAlive(this); return (long)s; }

        public override bool IsAlphaAllOpaque() { ThrowIfDisposed(); bool r = Native.dxtn_scratch_is_alpha_all_opaque(_h) != 0; GC.KeepAlive(this); return r; }

        public override void Dispose()
        {
            Release();
            GC.SuppressFinalize(this);
        }

        private void Release()
        {
            var h = System.Threading.Interlocked.Exchange(ref _h, IntPtr.Zero);
            if (h != IntPtr.Zero) Native.dxtn_scratch_delete(h);
            _images = Array.Empty<NImage>();
        }

        ~OwnedScratchImage() { Release(); }
    }

    /// <summary>InitializeTemporary: a view over caller-owned images (no native copy).</summary>
    internal sealed class TemporaryScratchImage : ScratchImageBase
    {
        private NImage[] _images;
        private NMeta _meta;
        private IDisposable[] _owned;
        private Image[] _keepAlive;

        internal TemporaryScratchImage(Image[] images, TexMetadata metadata, IDisposable[] takeOwnershipOf)
        {
            _keepAlive = images;
            _images = Array.ConvertAll(images, NImage.From);
            _meta = NMeta.From(metadata);
            _owned = takeOwnershipOf;
        }

        protected override NImage[] Images() => _images;
        protected override NMeta Meta() => _meta;

        public override bool IsDisposed => _images == null;

        public override bool OverrideFormat(DXGI_FORMAT f)
        {
            if (_images == null) return false;
            var tex = TexHelper.Instance;
            if (!tex.IsValid(f) || tex.IsPlanar(f) || tex.IsPalettized(f)) return false;
            for (int i = 0; i < _images.Length; i++) _images[i].Format = (int)f;
            _meta.Format = (int)f;
            return true;
        }

        public override bool OwnsData() => false;
        public override IntPtr GetPixels() => IntPtr.Zero;
        public override long GetPixelsSize() => -1;
        public override bool IsAlphaAllOpaque() => throw new NotSupportedException("Not supported by temporary ScratchImage.");

        public override void Dispose()
        {
            if (_owned != null) { foreach (var d in _owned) d?.Dispose(); _owned = null; }
            _images = null; _keepAlive = null;
        }
    }
}
