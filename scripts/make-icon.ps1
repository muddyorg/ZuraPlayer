#requires -Version 5.1
<#
.SYNOPSIS
    Generates assets/zuraplayer.ico (multi-size Windows icon) for ZuraPlayer.

.DESCRIPTION
    Draws a rounded dark tile with the violet play glyph straight from vector
    shapes, so every size stays crisp. 16-48 px frames are stored as classic
    32-bit BMP entries, 64 px and above as PNG entries (both supported by
    Windows Vista+ and the MSVC resource compiler).

.EXAMPLE
    powershell -NoProfile -ExecutionPolicy Bypass -File scripts/make-icon.ps1
#>
param(
    [string]$Output = (Join-Path $PSScriptRoot '..\assets\zuraplayer.ico')
)

$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing

Add-Type -ReferencedAssemblies System.Drawing @"
using System;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.Drawing.Imaging;
using System.IO;
using System.Collections.Generic;

public static class ZuraIcon
{
    static PointF PointOnEdge(PointF cur, PointF target, float radius)
    {
        float dx = target.X - cur.X;
        float dy = target.Y - cur.Y;
        float len = (float)Math.Sqrt(dx * dx + dy * dy);
        if (len < 0.001f) return cur;
        return new PointF(cur.X + dx / len * radius, cur.Y + dy / len * radius);
    }

    static GraphicsPath RoundedPolygon(PointF[] pts, float radius)
    {
        var path = new GraphicsPath();
        int n = pts.Length;
        for (int i = 0; i < n; i++)
        {
            PointF prev = pts[(i + n - 1) % n];
            PointF cur = pts[i];
            PointF next = pts[(i + 1) % n];
            PointF p1 = PointOnEdge(cur, prev, radius);
            PointF p2 = PointOnEdge(cur, next, radius);
            if (i == 0)
            {
                path.AddLine(p1, p2);
            }
            else
            {
                path.AddLine(path.GetLastPoint(), p1);
                path.AddBezier(p1, cur, cur, p2);
            }
        }
        path.CloseFigure();
        return path;
    }

    static GraphicsPath RoundedRect(RectangleF r, float radius)
    {
        var path = new GraphicsPath();
        float d = radius * 2f;
        path.AddArc(r.Left, r.Top, d, d, 180, 90);
        path.AddArc(r.Right - d, r.Top, d, d, 270, 90);
        path.AddArc(r.Right - d, r.Bottom - d, d, d, 0, 90);
        path.AddArc(r.Left, r.Bottom - d, d, d, 90, 90);
        path.CloseFigure();
        return path;
    }

    public static Bitmap Render(int size)
    {
        var bmp = new Bitmap(size, size, PixelFormat.Format32bppArgb);
        using (var g = Graphics.FromImage(bmp))
        {
            g.SmoothingMode = SmoothingMode.AntiAlias;
            g.PixelOffsetMode = PixelOffsetMode.HighQuality;
            g.Clear(Color.Transparent);

            float pad = size * 0.04f;
            var tile = new RectangleF(pad, pad, size - pad * 2f, size - pad * 2f);
            using (var bg = RoundedRect(tile, size * 0.22f))
            {
                using (var brush = new LinearGradientBrush(tile,
                           Color.FromArgb(255, 39, 43, 68),
                           Color.FromArgb(255, 9, 11, 20), 90f))
                {
                    g.FillPath(brush, bg);
                }
                using (var pen = new Pen(Color.FromArgb(34, 255, 255, 255),
                                         Math.Max(1f, size * 0.008f)))
                {
                    g.DrawPath(pen, bg);
                }
            }

            // Violet glow behind the glyph.
            var glowRect = new RectangleF(size * 0.10f, size * 0.10f,
                                          size * 0.80f, size * 0.80f);
            using (var glowPath = new GraphicsPath())
            {
                glowPath.AddEllipse(glowRect);
                using (var glow = new PathGradientBrush(glowPath))
                {
                    glow.CenterColor = Color.FromArgb(90, 124, 108, 255);
                    glow.SurroundColors = new[] { Color.FromArgb(0, 124, 108, 255) };
                    g.FillPath(glow, glowPath);
                }
            }

            // Play glyph.
            var tri = new[]
            {
                new PointF(size * 0.315f, size * 0.205f),
                new PointF(size * 0.315f, size * 0.795f),
                new PointF(size * 0.815f, size * 0.500f),
            };
            using (var glyph = RoundedPolygon(tri, size * 0.075f))
            {
                // Soft shadow keeps the glyph readable on bright wallpapers.
                using (var shadow = new SolidBrush(Color.FromArgb(80, 0, 0, 0)))
                {
                    var offset = new Matrix();
                    offset.Translate(size * 0.012f, size * 0.022f);
                    var shadowPath = (GraphicsPath)glyph.Clone();
                    shadowPath.Transform(offset);
                    g.FillPath(shadow, shadowPath);
                    shadowPath.Dispose();
                    offset.Dispose();
                }

                var glyphRect = new RectangleF(size * 0.30f, size * 0.18f,
                                               size * 0.55f, size * 0.64f);
                using (var brush = new LinearGradientBrush(glyphRect,
                           Color.FromArgb(255, 236, 232, 255),
                           Color.FromArgb(255, 124, 108, 255), 90f))
                {
                    g.FillPath(brush, glyph);
                }
            }
        }
        return bmp;
    }

    static void PutU16(List<byte> data, int v)
    {
        data.Add((byte)(v & 0xFF));
        data.Add((byte)((v >> 8) & 0xFF));
    }

    static void PutU32(List<byte> data, int v)
    {
        PutU16(data, v & 0xFFFF);
        PutU16(data, (v >> 16) & 0xFFFF);
    }

    static byte[] BmpFrame(Bitmap bmp)
    {
        int size = bmp.Width;
        int stride = size * 4;
        int maskStride = ((size + 31) / 32) * 4;
        var data = new List<byte>(40 + stride * size + maskStride * size);

        PutU32(data, 40);          // biSize
        PutU32(data, size);        // biWidth
        PutU32(data, size * 2);    // biHeight (XOR + AND)
        PutU16(data, 1);           // biPlanes
        PutU16(data, 32);          // biBitCount
        PutU32(data, 0);           // BI_RGB
        PutU32(data, stride * size);
        PutU32(data, 0);
        PutU32(data, 0);
        PutU32(data, 0);
        PutU32(data, 0);

        // XOR: bottom-up BGRA.
        for (int y = size - 1; y >= 0; y--)
        {
            for (int x = 0; x < size; x++)
            {
                Color c = bmp.GetPixel(x, y);
                data.Add(c.B); data.Add(c.G); data.Add(c.R); data.Add(c.A);
            }
        }

        // AND mask: fully opaque (alpha channel does the transparency).
        for (int y = 0; y < size; y++)
        {
            for (int x = 0; x < maskStride; x++) data.Add(0);
        }
        return data.ToArray();
    }

    static byte[] PngFrame(Bitmap bmp)
    {
        using (var stream = new MemoryStream())
        {
            bmp.Save(stream, ImageFormat.Png);
            return stream.ToArray();
        }
    }

    public static void WriteIco(string path)
    {
        int[] sizes = { 16, 20, 24, 32, 40, 48, 64, 128, 256 };
        var frames = new List<KeyValuePair<int, byte[]>>();

        foreach (int size in sizes)
        {
            using (var bmp = Render(size))
            {
                byte[] frame = size >= 64 ? PngFrame(bmp) : BmpFrame(bmp);
                frames.Add(new KeyValuePair<int, byte[]>(size, frame));
            }
        }

        string dir = Path.GetDirectoryName(Path.GetFullPath(path));
        Directory.CreateDirectory(dir);

        using (var file = new FileStream(path, FileMode.Create))
        using (var writer = new BinaryWriter(file))
        {
            writer.Write((ushort)0);              // reserved
            writer.Write((ushort)1);              // type: icon
            writer.Write((ushort)frames.Count);

            int offset = 6 + frames.Count * 16;
            foreach (var frame in frames)
            {
                int size = frame.Key;
                writer.Write((byte)(size >= 256 ? 0 : size));
                writer.Write((byte)(size >= 256 ? 0 : size));
                writer.Write((byte)0);            // palette
                writer.Write((byte)0);            // reserved
                writer.Write((ushort)1);          // planes
                writer.Write((ushort)32);         // bits per pixel
                writer.Write((uint)frame.Value.Length);
                writer.Write((uint)offset);
                offset += frame.Value.Length;
            }

            foreach (var frame in frames) writer.Write(frame.Value);
        }
    }
}
"@

$outputPath = [System.IO.Path]::GetFullPath($Output)
[ZuraIcon]::WriteIco($outputPath)
Write-Host "Wrote $outputPath" -ForegroundColor Green
