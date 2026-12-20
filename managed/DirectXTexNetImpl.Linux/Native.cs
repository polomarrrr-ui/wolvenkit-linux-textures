// P/Invoke declarations for libDirectXTexNetNative (see src/native/dxtn.h). Licence: MIT.
using System;
using System.IO;
using System.Reflection;
using System.Runtime.InteropServices;

namespace DirectXTexNet
{
    [StructLayout(LayoutKind.Sequential)]
    internal struct NMeta
    {
        public ulong Width, Height, Depth, ArraySize, MipLevels;
        public uint MiscFlags, MiscFlags2;
        public int Format;
        public int Dimension;

        public static NMeta From(TexMetadata m) => new()
        {
            Width = (ulong)m.Width, Height = (ulong)m.Height, Depth = (ulong)m.Depth,
            ArraySize = (ulong)m.ArraySize, MipLevels = (ulong)m.MipLevels,
            MiscFlags = (uint)m.MiscFlags, MiscFlags2 = (uint)m.MiscFlags2,
            Format = (int)m.Format, Dimension = (int)m.Dimension,
        };

        public TexMetadata ToManaged() => new(checked((int)Width), checked((int)Height), checked((int)Depth), checked((int)ArraySize),
            checked((int)MipLevels), (TEX_MISC_FLAG)MiscFlags, (TEX_MISC_FLAG2)MiscFlags2, (DXGI_FORMAT)Format, (TEX_DIMENSION)Dimension);
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct NImage
    {
        public ulong Width, Height;
        public int Format;
        public int Reserved;
        public ulong RowPitch, SlicePitch;
        public IntPtr Pixels;

        public static NImage From(Image i) => new()
        {
            Width = (ulong)i.Width, Height = (ulong)i.Height, Format = (int)i.Format,
            RowPitch = (ulong)i.RowPitch, SlicePitch = (ulong)i.SlicePitch, Pixels = i.Pixels,
        };

        public Image ToManaged(object parent) =>
            new(checked((int)Width), checked((int)Height), (DXGI_FORMAT)Format, (long)RowPitch, (long)SlicePitch, Pixels, parent);
    }

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal delegate void NEvalFn(IntPtr pixels, ulong width, ulong y);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal delegate void NTransformFn(IntPtr outPixels, IntPtr inPixels, ulong width, ulong y);

    internal static unsafe class Native
    {
        internal const string Lib = "DirectXTexNetNative";

        static Native()
        {
            // Load the native library from the folder this assembly lives in (WolvenKit loads us from app/lib/).
            NativeLibrary.SetDllImportResolver(typeof(Native).Assembly, Resolve);
        }

        internal static void EnsureLoaded() { }

        private static IntPtr Resolve(string name, Assembly asm, DllImportSearchPath? path)
        {
            if (name != Lib) return IntPtr.Zero;
            var dir = Path.GetDirectoryName(asm.Location);
            foreach (var file in new[] { "libDirectXTexNetNative.so", "libDirectXTexNetNative.dylib", "DirectXTexNetNative.dll" })
            {
                if (dir != null && NativeLibrary.TryLoad(Path.Combine(dir, file), out var h)) return h;
            }
            return NativeLibrary.TryLoad(name, asm, path, out var h2) ? h2 : IntPtr.Zero;
        }

        internal static void Check(int hr)
        {
            if (hr < 0) Marshal.ThrowExceptionForHR(hr);
        }

        [DllImport(Lib)] internal static extern int dxtn_version();
        [DllImport(Lib)] internal static extern void dxtn_set_omp_max_threads(int n);

        [DllImport(Lib)] internal static extern void dxtn_blob_delete(IntPtr b);
        [DllImport(Lib)] internal static extern byte* dxtn_blob_ptr(IntPtr b);
        [DllImport(Lib)] internal static extern ulong dxtn_blob_size(IntPtr b);

        [DllImport(Lib)] internal static extern void dxtn_scratch_delete(IntPtr h);
        [DllImport(Lib)] internal static extern void dxtn_scratch_query(IntPtr h, out NMeta meta, out ulong nimages, out IntPtr pixels, out ulong pixelsSize);
        [DllImport(Lib)] internal static extern ulong dxtn_scratch_images(IntPtr h, NImage* outImages, ulong capacity);
        [DllImport(Lib)] internal static extern int dxtn_scratch_override_format(IntPtr h, int fmt);
        [DllImport(Lib)] internal static extern int dxtn_scratch_is_alpha_all_opaque(IntPtr h);

        [DllImport(Lib)] internal static extern int dxtn_initialize(in NMeta meta, uint cp, out IntPtr h);
        [DllImport(Lib)] internal static extern int dxtn_init_from_image(in NImage img, int allow1D, uint cp, out IntPtr h);
        [DllImport(Lib)] internal static extern int dxtn_init_array_from_images(NImage* imgs, ulong n, int allow1D, uint cp, out IntPtr h);
        [DllImport(Lib)] internal static extern int dxtn_init_cube_from_images(NImage* imgs, ulong n, uint cp, out IntPtr h);
        [DllImport(Lib)] internal static extern int dxtn_init_3d_from_images(NImage* imgs, ulong depth, uint cp, out IntPtr h);

        [DllImport(Lib)] internal static extern int dxtn_get_metadata_dds(byte* src, ulong size, uint flags, out NMeta meta);
        [DllImport(Lib)] internal static extern int dxtn_get_metadata_hdr(byte* src, ulong size, out NMeta meta);
        [DllImport(Lib)] internal static extern int dxtn_get_metadata_tga(byte* src, ulong size, out NMeta meta);
        [DllImport(Lib)] internal static extern int dxtn_load_dds(byte* src, ulong size, uint flags, out NMeta meta, out IntPtr h);
        [DllImport(Lib)] internal static extern int dxtn_load_hdr(byte* src, ulong size, out NMeta meta, out IntPtr h);
        [DllImport(Lib)] internal static extern int dxtn_load_tga(byte* src, ulong size, out NMeta meta, out IntPtr h);
        [DllImport(Lib)] internal static extern int dxtn_save_dds(NImage* imgs, ulong n, in NMeta meta, uint flags, out IntPtr blob);
        [DllImport(Lib)] internal static extern int dxtn_save_hdr(in NImage img, out IntPtr blob);
        [DllImport(Lib)] internal static extern int dxtn_save_tga(in NImage img, out IntPtr blob);

        [DllImport(Lib)] internal static extern int dxtn_wic_load(byte* src, ulong size, uint flags, out NMeta meta, out IntPtr h);
        [DllImport(Lib)] internal static extern int dxtn_wic_metadata(byte* src, ulong size, uint flags, out NMeta meta);
        [DllImport(Lib)] internal static extern int dxtn_wic_save(NImage* imgs, ulong n, uint flags, int container, float quality, out IntPtr blob);

        [DllImport(Lib)] internal static extern int dxtn_flip_rotate(NImage* imgs, ulong n, in NMeta meta, int single, uint flags, out IntPtr h);
        [DllImport(Lib)] internal static extern int dxtn_resize(NImage* imgs, ulong n, in NMeta meta, int single, ulong w, ulong hgt, uint filter, out IntPtr h);
        [DllImport(Lib)] internal static extern int dxtn_convert(NImage* imgs, ulong n, in NMeta meta, int single, int fmt, uint filter, float threshold, out IntPtr h);
        [DllImport(Lib)] internal static extern int dxtn_convert_single_plane(NImage* imgs, ulong n, in NMeta meta, int single, out IntPtr h);
        [DllImport(Lib)] internal static extern int dxtn_generate_mipmaps(NImage* imgs, ulong n, in NMeta meta, int single, uint filter, ulong levels, int allow1D, out IntPtr h);
        [DllImport(Lib)] internal static extern int dxtn_generate_mipmaps_3d(NImage* imgs, ulong n, in NMeta meta, int single, uint filter, ulong levels, out IntPtr h);
        [DllImport(Lib)] internal static extern int dxtn_premultiply_alpha(NImage* imgs, ulong n, in NMeta meta, int single, uint flags, out IntPtr h);
        [DllImport(Lib)] internal static extern int dxtn_compress(NImage* imgs, ulong n, in NMeta meta, int single, int fmt, uint flags, float threshold, out IntPtr h);
        [DllImport(Lib)] internal static extern int dxtn_decompress(NImage* imgs, ulong n, in NMeta meta, int single, int fmt, out IntPtr h);
        [DllImport(Lib)] internal static extern int dxtn_compute_normal_map(NImage* imgs, ulong n, in NMeta meta, int single, uint flags, float amplitude, int fmt, out IntPtr h);
        [DllImport(Lib)] internal static extern int dxtn_evaluate_image(NImage* imgs, ulong n, in NMeta meta, int single, IntPtr fn);
        [DllImport(Lib)] internal static extern int dxtn_transform_image(NImage* imgs, ulong n, in NMeta meta, int single, IntPtr fn, out IntPtr h);
        [DllImport(Lib)] internal static extern int dxtn_copy_rectangle(in NImage src, ulong x, ulong y, ulong w, ulong h, in NImage dst, uint filter, ulong xOffset, ulong yOffset);
        [DllImport(Lib)] internal static extern int dxtn_compute_mse(in NImage a, in NImage b, uint flags, out float mse, float* mseV4);

        [DllImport(Lib)] internal static extern int dxtn_fmt_query(int fmt, int what, int arg);
        [DllImport(Lib)] internal static extern int dxtn_compute_pitch(int fmt, ulong w, ulong h, uint cp, out ulong rowPitch, out ulong slicePitch);
        [DllImport(Lib)] internal static extern ulong dxtn_compute_scanlines(int fmt, ulong h);
        [DllImport(Lib)] internal static extern ulong dxtn_compute_index(in NMeta meta, ulong mip, ulong item, ulong slice);
    }
}
