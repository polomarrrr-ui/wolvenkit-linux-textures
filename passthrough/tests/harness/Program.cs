using System; using System.IO; using System.Linq;
// usage: harness <format BC1..BC7> <in.bin> <out.bin> <width> <height> <failed.txt>
// in.bin = one mip level of blocks (tight pitch). Writes flipped blocks + offsets of blocks that need re-encoding.
using WolvenKit.RED4.CR2W;
var fmt = Enum.Parse<BcBlockFormat>(args[0]);
var data = File.ReadAllBytes(args[1]);
int w = int.Parse(args[3]), h = int.Parse(args[4]);
var pitch = Math.Max(1, (w + 3) / 4) * BcBlockFlip.BlockSize(fmt);
var failed = BcBlockFlip.FlipLevel(data, w, h, pitch, fmt);
File.WriteAllBytes(args[2], data);
File.WriteAllLines(args[5], failed.Select(x => x.ToString()));
Console.WriteLine($"{fmt} {w}x{h} failed={failed.Count}");
