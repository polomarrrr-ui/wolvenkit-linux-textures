// ddsmake: image -> block-compressed DDS with DirectXTex (the same encoder WolvenKit uses), for tests and as the
// wrapper's fallback encoder. usage: ddsmake <in.png|tga|tiff|dds> <out.dds> <DXGI format name|DECODE> [--flip] [--nomips] [--pmalpha] [--bc7quick]
//        ddsmake <in> <out prefix> LEVELS <target BC format> [--flip] [--nomips] [--pmalpha]   (mip levels as 8-bit PNG files)
using DirectXTexNet;
var a = args.ToList();
bool flip = a.Remove("--flip"), nomips = a.Remove("--nomips"), pm = a.Remove("--pmalpha"), quick = a.Remove("--bc7quick");
string src = a[0], dst = a[1];
if (a[2] == "DECODE")
{   // reference decode with DirectXTex (what WolvenKit uses), no flip
    using var dds = TexHelper.Instance.LoadFromDDSFile(src, DDS_FLAGS.NONE, out _);
    using var dec = dds.Decompress(DXGI_FORMAT.UNKNOWN);
    dec.SaveToDDSFile(DDS_FLAGS.FORCE_DX10_EXT, dst);
    return;
}
var levels = a[2] == "LEVELS";
var fmt = levels ? Enum.Parse<DXGI_FORMAT>(a[3]) : Enum.Parse<DXGI_FORMAT>(a[2]);
var ext = Path.GetExtension(src).ToLowerInvariant();
ScratchImage img = ext switch
{
    ".tga" => TexHelper.Instance.LoadFromTGAFile(src),
    ".dds" => TexHelper.Instance.LoadFromDDSFile(src, DDS_FLAGS.NONE, out _),
    _ => TexHelper.Instance.LoadFromWICFile(src, WIC_FLAGS.NONE)
};
ScratchImage Step(ScratchImage cur, ScratchImage next) { if (Environment.GetEnvironmentVariable("DDSMAKE_DEBUG") != null) Console.WriteLine($"step: {next.GetMetadata().Format} misc2={next.GetMetadata().MiscFlags2}"); cur.Dispose(); return next; }
var md = img.GetMetadata();
if (TexHelper.Instance.IsCompressed(md.Format)) img = Step(img, img.Decompress(DXGI_FORMAT.UNKNOWN));
// Same conversion as WolvenKit's GetSetupAndBlob for a compressed target: only the sRGB/linear adjustment, with
// FORCE_WIC (keeps the values). For LEVELS, 8-bit RGBA PNGs are needed by the outside encoder.
var cur = img.GetMetadata().Format;
var gammaFmt = TexHelper.Instance.IsSRGB(fmt) ? TexHelper.Instance.MakeSRGB(cur) : TexHelper.Instance.MakeLinear(cur);
if (gammaFmt != cur) img = Step(img, img.Convert(gammaFmt, TEX_FILTER_FLAGS.FORCE_WIC, 0.5f));
if (levels)
{
    var rgba8 = TexHelper.Instance.IsSRGB(fmt) ? DXGI_FORMAT.R8G8B8A8_UNORM_SRGB : DXGI_FORMAT.R8G8B8A8_UNORM;
    if (img.GetMetadata().Format != rgba8) img = Step(img, img.Convert(rgba8, TEX_FILTER_FLAGS.FORCE_WIC, 0.5f));
}
if (flip) img = Step(img, img.FlipRotate(TEX_FR_FLAGS.FLIP_VERTICAL));
if (pm) img = Step(img, img.PremultiplyAlpha(TEX_PMALPHA_FLAGS.DEFAULT));
if (!nomips) img = Step(img, img.GenerateMipMaps(TEX_FILTER_FLAGS.DEFAULT, 0));
if (levels)
{   // one PNG per mip level (<dst>_00.png, _01.png...) for an outside encoder; fmt = working format (R8G8B8A8_UNORM[_SRGB])
    var lm = img.GetMetadata();
    var png = TexHelper.Instance.GetWICCodec(WICCodecs.PNG);
    for (var i = 0; i < lm.MipLevels; i++) img.SaveToWICFile(i, WIC_FLAGS.NONE, png, $"{dst}_{i:D2}.png");
    Console.WriteLine($"{dst}: {lm.MipLevels} levels {lm.Width}x{lm.Height} {lm.Format}");
    return;
}
var sw = System.Diagnostics.Stopwatch.StartNew();
img = Step(img, img.Compress(fmt, TEX_COMPRESS_FLAGS.PARALLEL | (quick ? TEX_COMPRESS_FLAGS.BC7_QUICK : 0), 0.5f));
img.SaveToDDSFile(DDS_FLAGS.FORCE_DX10_EXT | DDS_FLAGS.FORCE_DX10_EXT_MISC2, dst); // MISC2: keep the alpha mode (premultiplied) in the header
Console.WriteLine($"{dst}: {fmt} {img.GetMetadata().Width}x{img.GetMetadata().Height} mips {img.GetMetadata().MipLevels} compress {sw.Elapsed.TotalSeconds:F1} s");
