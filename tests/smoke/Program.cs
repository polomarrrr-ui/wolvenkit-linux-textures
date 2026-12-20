// Smoke test of the Linux DirectXTexNet implementation: synthetic images through every path WolvenKit uses.
using System;
using System.IO;
using System.Runtime.InteropServices;
using DirectXTexNet;

unsafe class P
{
    static int fails = 0;
    static void Ok(bool c, string what) { Console.WriteLine((c ? "ok   " : "FAIL ") + what); if (!c) fails++; }

    static ScratchImage Gradient(int w, int h, DXGI_FORMAT f)
    {
        var s = TexHelper.Instance.Initialize2D(DXGI_FORMAT.R8G8B8A8_UNORM, w, h, 1, 1, CP_FLAGS.NONE);
        var im = s.GetImage(0);
        for (int y = 0; y < h; y++)
        {
            byte* row = (byte*)im.Pixels + y * im.RowPitch;
            for (int x = 0; x < w; x++)
            {
                row[x * 4] = (byte)(x * 255 / (w - 1)); row[x * 4 + 1] = (byte)(y * 255 / (h - 1));
                row[x * 4 + 2] = (byte)(((x / 8) + (y / 8)) % 2 * 255); row[x * 4 + 3] = (byte)(255 - (x + y) * 255 / (w + h - 2));
            }
        }
        if (f != DXGI_FORMAT.R8G8B8A8_UNORM) { var c = s.Convert(f, TEX_FILTER_FLAGS.DEFAULT, 0.5f); s.Dispose(); return c; }
        return s;
    }

    static byte[] Bytes(UnmanagedMemoryStream ms) { var b = new byte[ms.Length]; ms.ReadExactly(b); ms.Dispose(); return b; }

    static float Mse(ScratchImage a, ScratchImage b)
    {
        TexHelper.Instance.ComputeMSE(a.GetImage(0), b.GetImage(0), out var mse, out _, CMSE_FLAGS.DEFAULT);
        return mse;
    }

    static int Main(string[] args)
    {
        var outDir = args.Length > 0 ? args[0] : "out";
        Directory.CreateDirectory(outDir);
        var t = TexHelper.Instance;
        Ok(t.GetType().FullName == "DirectXTexNet.TexHelperImpl", "loaded " + t.GetType().Assembly.Location);
        Ok(t.IsCompressed(DXGI_FORMAT.BC7_UNORM) && !t.IsCompressed(DXGI_FORMAT.R8G8B8A8_UNORM), "IsCompressed");
        Ok(t.BitsPerPixel(DXGI_FORMAT.R16G16B16A16_FLOAT) == 64, "BitsPerPixel");
        Ok(t.MakeSRGB(DXGI_FORMAT.R8G8B8A8_UNORM) == DXGI_FORMAT.R8G8B8A8_UNORM_SRGB, "MakeSRGB");

        using var src = Gradient(256, 128, DXGI_FORMAT.R8G8B8A8_UNORM);
        // mipmaps + flip
        using var mips = src.GenerateMipMaps(TEX_FILTER_FLAGS.DEFAULT, 0);
        Ok(mips.GetMetadata().MipLevels == 9, $"GenerateMipMaps -> {mips.GetMetadata().MipLevels} levels");
        using var flipped = src.FlipRotate(TEX_FR_FLAGS.FLIP_VERTICAL);
        byte* a = (byte*)src.GetImage(0).Pixels; byte* b = (byte*)flipped.GetImage(0).Pixels + 127 * flipped.GetImage(0).RowPitch;
        Ok(a[1] == b[1] && a[5] == b[5], "FlipRotate vertical");

        foreach (var (fmt, max) in new[] { (DXGI_FORMAT.BC1_UNORM, 60000f) /* punch-through alpha: texels under 50 % alpha decode black */, (DXGI_FORMAT.BC3_UNORM, 400f), (DXGI_FORMAT.BC4_UNORM, 50f), (DXGI_FORMAT.BC5_UNORM, 50f), (DXGI_FORMAT.BC7_UNORM, 50f) })
        {
            var sw = System.Diagnostics.Stopwatch.StartNew();
            using var c = mips.Compress(fmt, TEX_COMPRESS_FLAGS.PARALLEL, 0.5f);
            var ms = sw.ElapsedMilliseconds;
            var dds = Bytes(c.SaveToDDSMemory(DDS_FLAGS.FORCE_DX10_EXT));
            File.WriteAllBytes(Path.Combine(outDir, $"grad_{fmt}.dds"), dds);
            fixed (byte* p = dds)
            {
                using var back = t.LoadFromDDSMemory((IntPtr)p, dds.Length, DDS_FLAGS.FORCE_DX10_EXT, out var md);
                using var dec = back.Decompress(DXGI_FORMAT.UNKNOWN);
                using var ref8 = (fmt is DXGI_FORMAT.BC4_UNORM) ? src.Convert(DXGI_FORMAT.R8_UNORM, TEX_FILTER_FLAGS.RGB_COPY_RED, 0.5f)
                               : (fmt is DXGI_FORMAT.BC5_UNORM) ? src.Convert(DXGI_FORMAT.R8G8_UNORM, TEX_FILTER_FLAGS.DEFAULT, 0.5f) : src.CreateImageCopy(0, false, CP_FLAGS.NONE);
                TexHelper.Instance.ComputeMSE(ref8.GetImage(0), dec.GetImage(0), out var mse0, out _, fmt == DXGI_FORMAT.BC1_UNORM ? CMSE_FLAGS.IGNORE_ALPHA : CMSE_FLAGS.DEFAULT);
                float e = mse0 * 255f * 255f;
                Ok(md.Format == fmt && md.MipLevels == 9 && e < max, $"{fmt}: compress {ms} ms, DDS {dds.Length} B, round trip MSE {e:F2} (8-bit units^2), decompressed as {dec.GetMetadata().Format}");
            }
        }

        // WIC replacement: PNG/JPG/BMP/TIFF/TGA save + reload
        foreach (var codec in new[] { WICCodecs.PNG, WICCodecs.BMP, WICCodecs.TIFF, WICCodecs.JPEG })
        {
            var bytes = Bytes(src.SaveToWICMemory(0, WIC_FLAGS.NONE, t.GetWICCodec(codec)));
            var name = Path.Combine(outDir, "grad." + codec.ToString().ToLower());
            File.WriteAllBytes(name, bytes);
            using var back = t.LoadFromWICFile(name, WIC_FLAGS.NONE);
            using var back8 = back.GetMetadata().Format == DXGI_FORMAT.R8G8B8A8_UNORM ? back.CreateImageCopy(0, false, CP_FLAGS.NONE) : back.Convert(DXGI_FORMAT.R8G8B8A8_UNORM, TEX_FILTER_FLAGS.DEFAULT, 0.5f);
            TexHelper.Instance.ComputeMSE(src.GetImage(0), back8.GetImage(0), out var mse1, out _, codec == WICCodecs.JPEG ? CMSE_FLAGS.IGNORE_ALPHA : CMSE_FLAGS.DEFAULT);
            float e = mse1 * 255f * 255f;
            Ok(codec == WICCodecs.JPEG ? e < 3000 /* q90, 4:2:0 chroma on a hard checkerboard */ : e < 0.01f, $"{codec}: {bytes.Length} B, reloaded as {back.GetMetadata().Format}, MSE vs source {e:F3}");
        }
        var tga = Bytes(src.SaveToTGAMemory(0));
        File.WriteAllBytes(Path.Combine(outDir, "grad.tga"), tga);
        using (var back = t.LoadFromTGAFile(Path.Combine(outDir, "grad.tga"))) Ok(Mse(src, back) == 0, $"TGA round trip, {back.GetMetadata().Format}");

        // 16-bit and float to PNG, sRGB marking
        using var f16 = src.Convert(DXGI_FORMAT.R16G16B16A16_FLOAT, TEX_FILTER_FLAGS.DEFAULT, 0.5f);
        File.WriteAllBytes(Path.Combine(outDir, "grad_f16.png"), Bytes(f16.SaveToWICMemory(0, WIC_FLAGS.NONE, t.GetWICCodec(WICCodecs.PNG))));
        using (var back = t.LoadFromWICFile(Path.Combine(outDir, "grad_f16.png"), WIC_FLAGS.NONE)) Ok(back.GetMetadata().Format == DXGI_FORMAT.R16G16B16A16_UNORM, $"float16 -> PNG -> {back.GetMetadata().Format}");
        using var srgb = src.Convert(DXGI_FORMAT.R8G8B8A8_UNORM_SRGB, TEX_FILTER_FLAGS.DEFAULT, 0.5f);
        srgb.OverrideFormat(DXGI_FORMAT.R8G8B8A8_UNORM_SRGB);
        File.WriteAllBytes(Path.Combine(outDir, "grad_srgb.png"), Bytes(srgb.SaveToWICMemory(0, WIC_FLAGS.NONE, t.GetWICCodec(WICCodecs.PNG))));
        using (var back = t.LoadFromWICFile(Path.Combine(outDir, "grad_srgb.png"), WIC_FLAGS.NONE)) Ok(back.GetMetadata().Format == DXGI_FORMAT.B8G8R8A8_UNORM_SRGB, $"sRGB PNG reloads as {back.GetMetadata().Format}");
        using (var back = t.LoadFromWICFile(Path.Combine(outDir, "grad.png"), WIC_FLAGS.NONE)) Ok(back.GetMetadata().Format == DXGI_FORMAT.B8G8R8A8_UNORM, $"linear RGBA PNG reloads as {back.GetMetadata().Format}");

        // BC6H from float
        var sw6 = System.Diagnostics.Stopwatch.StartNew();
        using (var c6 = f16.Compress(DXGI_FORMAT.BC6H_UF16, TEX_COMPRESS_FLAGS.PARALLEL, 0.5f))
        {
            File.WriteAllBytes(Path.Combine(outDir, "grad_BC6H.dds"), Bytes(c6.SaveToDDSMemory(DDS_FLAGS.FORCE_DX10_EXT)));
            using var d6 = c6.Decompress(DXGI_FORMAT.R16G16B16A16_FLOAT);
            Ok(d6.GetMetadata().Format == DXGI_FORMAT.R16G16B16A16_FLOAT, $"BC6H compress {sw6.ElapsedMilliseconds} ms + decompress");
        }

        // temporary image view
        using (var tmp = t.InitializeTemporary(new[] { src.GetImage(0) }, src.GetMetadata()))
        using (var conv = tmp.Convert(DXGI_FORMAT.B8G8R8A8_UNORM, TEX_FILTER_FLAGS.DEFAULT, 0.5f))
            Ok(conv.GetMetadata().Format == DXGI_FORMAT.B8G8R8A8_UNORM, "InitializeTemporary + Convert");

        // errors become exceptions
        try { var junk = new byte[64]; fixed (byte* p = junk) t.LoadFromDDSMemory((IntPtr)p, junk.Length, DDS_FLAGS.NONE, out _); Ok(false, "bad DDS throws"); }
        catch (Exception e) { Ok(true, "bad DDS throws " + e.GetType().Name); }

        Console.WriteLine(fails == 0 ? "ALL OK" : $"{fails} FAILED");
        return fails;
    }
}
