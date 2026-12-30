# Pone "Top Spin (PC)" en la última versión, desde cualquiera de las anteriores (Federer en adelante).
#   Doble clic en Actualizar.bat, o:  powershell -ExecutionPolicy Bypass -File Actualizar.ps1 -Carpeta "D:\Top Spin (PC)"
# Los .bin traen solo lo nuevo; el resto se toma de los archivos que ya están en esa carpeta (formato: port\tools\make_update.py).
# Primero arma y comprueba todo en memoria. Si algo no coincide, no toca nada. Guarda lo anterior en "respaldo <fecha>".
param([string]$Carpeta = '')
$ErrorActionPreference = 'Stop'

Add-Type -TypeDefinition @'
using System;
using System.Collections.Generic;
using System.IO;
using System.IO.Compression;
using System.Security.Cryptography;
using System.Text;

public class TopSpinUpdate
{
    const int Chunk = 0x80000;
    static readonly uint[] Crc = MakeCrc();
    readonly string root;
    BinaryReader r;
    int format;
    public List<string> Paths = new List<string>();
    public List<byte[]> Contents = new List<byte[]>();

    public TopSpinUpdate(string folder) { root = folder; }

    static uint[] MakeCrc()
    {
        uint[] t = new uint[256];
        for (uint i = 0; i < 256; i++) { uint c = i; for (int k = 0; k < 8; k++) c = (c & 1) != 0 ? 0xEDB88320u ^ (c >> 1) : c >> 1; t[i] = c; }
        return t;
    }
    static uint Crc32(byte[] d, int o, int n)
    {
        uint c = 0xFFFFFFFFu;
        for (int i = o; i < o + n; i++) c = Crc[(c ^ d[i]) & 0xFF] ^ (c >> 8);
        return ~c;
    }
    static uint U32(byte[] d, int o) { return BitConverter.ToUInt32(d, o); }
    static void Put(byte[] d, int o, uint v) { d[o] = (byte)v; d[o + 1] = (byte)(v >> 8); d[o + 2] = (byte)(v >> 16); d[o + 3] = (byte)(v >> 24); }
    static bool Same(byte[] a, byte[] b) { for (int i = 0; i < 32; i++) if (a[i] != b[i]) return false; return true; }
    static byte[] Sha(byte[] d) { using (SHA256 h = SHA256.Create()) return h.ComputeHash(d); }

    byte[] Bytes()
    {
        int n = r.ReadInt32();
        byte[] d = r.ReadBytes(n);
        if (d.Length != n) throw new Exception("La actualización está incompleta. Volvé a descargarla.");
        return d;
    }
    string Str() { return Encoding.UTF8.GetString(Bytes()).Replace('/', '\\'); }

    // a file the player must already have, exactly as expected
    byte[] Ref() { return Ref(false); }
    byte[] Ref(bool wad)
    {
        string rel = Str();
        byte[] want = r.ReadBytes(32);
        string p = Path.Combine(root, rel);
        int made = Paths.IndexOf(rel);                  // already built by the previous step
        if (made < 0 && !File.Exists(p)) throw new Exception("Falta el archivo " + rel);
        byte[] d = made < 0 ? File.ReadAllBytes(p) : Contents[made];
        bool ok;
        try { ok = Same(wad ? Content(d) : Sha(d), want); }
        catch (Exception) { ok = false; }               // damaged file
        if (!ok) throw new Exception("El archivo " + rel + " no es el de una versión conocida.");
        return d;
    }

    byte[] Delta(byte[] src)
    {
        byte[] res = new byte[r.ReadInt32()];
        byte[] want = r.ReadBytes(32);
        int n = r.ReadInt32();
        int[] off = new int[n], len = new int[n];
        for (int i = 0; i < n; i++) { off[i] = r.ReadInt32(); len[i] = r.ReadInt32(); }
        byte[] fresh = Bytes();
        int p = 0, q = 0;
        for (int i = 0; i < n; i++)
        {
            if (off[i] < 0) { Buffer.BlockCopy(fresh, q, res, p, len[i]); q += len[i]; }
            else Buffer.BlockCopy(src, off[i], res, p, len[i]);
            p += len[i];
        }
        if (p != res.Length || !Same(Sha(res), want)) throw new Exception("La reconstrucción no dio el resultado esperado.");
        return res;
    }

    static bool IsBlock(byte[] d, uint o)
    {
        return o < (uint)d.Length && Encoding.ASCII.GetString(d, (int)o, 7) == "PAM-ZLB" && d[o + 7] == 0 && d[o + U32(d, (int)o + 36)] == 0x78;
    }
    static void Unpack(byte[] d, int o, int size, Stream to)
    {
        int n = (int)U32(d, o + 8);
        for (int k = 0; k < n; k++)
        {
            int a = (int)U32(d, o + 36 + 4 * k), b = k + 1 < n ? (int)U32(d, o + 40 + 4 * k) : size;
            using (DeflateStream z = new DeflateStream(new MemoryStream(d, o + a + 2, b - a - 2), CompressionMode.Decompress)) z.CopyTo(to);
        }
    }
    // sha256 of what a PAM_PAK holds, whatever the compression
    static byte[] Content(byte[] d)
    {
        int n = BitConverter.ToUInt16(d, 8), names = 0x24 + 8 * n;
        MemoryStream m = new MemoryStream();
        m.Write(d, 0, 0x14);
        m.Write(d, names, (int)U32(d, 0x10) - names);
        for (int k = 0; k < n; k++)
        {
            uint o = U32(d, 0x28 + 8 * k);
            int size = (int)U32(d, 0x24 + 8 * k);
            if (IsBlock(d, o)) Unpack(d, (int)o, size, m);
            else if (o < (uint)d.Length) m.Write(d, (int)o, size);
        }
        m.Position = 0;
        using (SHA256 h = SHA256.Create()) return h.ComputeHash(m);
    }
    static byte[] Zlib(byte[] d, int o, int n)
    {
        MemoryStream m = new MemoryStream();
        m.WriteByte(0x78); m.WriteByte(0xDA);
        using (DeflateStream z = new DeflateStream(m, CompressionLevel.Optimal, true)) z.Write(d, o, n);
        uint a = 1, b = 0;
        for (int i = o; i < o + n; i++) { a = (a + d[i]) % 65521; b = (b + a) % 65521; }
        m.WriteByte((byte)(b >> 8)); m.WriteByte((byte)b); m.WriteByte((byte)(a >> 8)); m.WriteByte((byte)a);
        return m.ToArray();
    }
    static byte[] Pack(byte[] d)
    {
        int n = Math.Max(1, (d.Length + Chunk - 1) / Chunk), last = d.Length - (n - 1) * Chunk;
        byte[] h = new byte[36 + 8 * n];
        Encoding.ASCII.GetBytes("PAM-ZLB").CopyTo(h, 0);
        Put(h, 8, (uint)n); Put(h, 12, (uint)(n > 1 ? Chunk : d.Length)); Put(h, 16, (uint)last); Put(h, 20, (uint)d.Length);
        MemoryStream body = new MemoryStream();
        for (int k = 0; k < n; k++)
        {
            byte[] c = Zlib(d, k * Chunk, k + 1 < n ? Chunk : last);
            Put(h, 36 + 4 * k, (uint)(h.Length + body.Length));
            Put(h, 36 + 4 * n + 4 * k, Crc32(c, 0, c.Length));
            body.Write(c, 0, c.Length);
        }
        Put(h, 24, Crc32(h, 36, 4 * n)); Put(h, 28, Crc32(h, 36 + 4 * n, 4 * n)); Put(h, 32, Crc32(h, 8, 24));
        byte[] res = new byte[h.Length + body.Length];
        h.CopyTo(res, 0); body.ToArray().CopyTo(res, h.Length);
        return res;
    }

    byte[] Wad()
    {
        byte[] d = Ref(format >= 2);
        MemoryStream ext = new MemoryStream();
        for (int e = r.ReadInt32(); e > 0; e--)
        {
            byte[] x = Ref(format >= 3);
            int c = BitConverter.ToUInt16(x, 8);
            for (int k = 0; k < c; k++) { uint o = U32(x, 0x28 + 8 * k); if (IsBlock(x, o)) Unpack(x, (int)o, (int)U32(x, 0x24 + 8 * k), ext); }
        }
        byte[] extra = ext.ToArray();
        Dictionary<int, byte[]> repl = new Dictionary<int, byte[]>();
        for (int b = r.ReadInt32(); b > 0; b--)
        {
            int k = r.ReadInt32();
            MemoryStream s = new MemoryStream();
            Unpack(d, (int)U32(d, 0x28 + 8 * k), (int)U32(d, 0x24 + 8 * k), s);
            s.Write(extra, 0, extra.Length);
            repl[k] = Pack(Delta(s.ToArray()));
        }
        int count = BitConverter.ToUInt16(d, 8), ds = (int)U32(d, 0x10);
        List<int> used = new List<int>();
        for (int k = 0; k < count; k++) { uint o = U32(d, 0x28 + 8 * k); if (o != 0xFFFFFFFFu && o != 0xC0000000u) used.Add(k); }
        used.Sort(delegate(int x, int y) { int c = U32(d, 0x28 + 8 * x).CompareTo(U32(d, 0x28 + 8 * y)); return c != 0 ? c : x.CompareTo(y); });
        MemoryStream res = new MemoryStream();
        res.Write(d, 0, ds);
        byte[] tab = new byte[8 * count];
        Buffer.BlockCopy(d, 0x24, tab, 0, tab.Length);
        foreach (int k in used)
        {
            while (res.Length % 4 != 0) res.WriteByte(0);
            byte[] nb;
            uint at = (uint)res.Length;
            int size;
            if (repl.TryGetValue(k, out nb)) { size = nb.Length; res.Write(nb, 0, size); }
            else { size = (int)U32(d, 0x24 + 8 * k); res.Write(d, (int)U32(d, 0x28 + 8 * k), size); }
            Put(tab, 8 * k, (uint)size); Put(tab, 8 * k + 4, at);
        }
        byte[] f = res.ToArray();
        tab.CopyTo(f, 0x24);
        Put(f, 0x14, Crc32(f, 0x24, tab.Length));
        Put(f, 0x20, Crc32(f, 0, 0x20));
        return f;
    }

    public void Build(string package)
    {
        MemoryStream m = new MemoryStream();
        using (GZipStream z = new GZipStream(File.OpenRead(package), CompressionMode.Decompress)) z.CopyTo(m);
        m.Position = 0;
        r = new BinaryReader(m);
        string magic = Encoding.ASCII.GetString(r.ReadBytes(5));
        if (magic != "TSUP1" && magic != "TSUP2" && magic != "TSUP3") throw new Exception(Path.GetFileName(package) + " no es válido. Volvé a descargarlo.");
        format = magic[4] - '0';
        for (int n = r.ReadInt32(); n > 0; n--)
        {
            int kind = r.ReadByte();
            string rel = Str();
            byte[] d;
            if (kind == 0) d = Bytes();
            else if (kind == 1) 
            {
                MemoryStream s = new MemoryStream();
                byte[] b = Ref();
                s.Write(b, 0, b.Length);
                for (int e = r.ReadInt32(); e > 0; e--) { b = Ref(); s.Write(b, 0, b.Length); }
                d = Delta(s.ToArray());
            }
            else d = Wad();
            int was = Paths.IndexOf(rel);
            if (was < 0) { Paths.Add(rel); Contents.Add(d); } else Contents[was] = d;
        }
    }
}
'@

try {
    if (-not $Carpeta) {
        Add-Type -AssemblyName System.Windows.Forms
        $dlg = New-Object System.Windows.Forms.FolderBrowserDialog
        $dlg.Description = 'Elegí la carpeta "Top Spin (PC)" (donde está "Jugar Top Spin.exe")'
        if ($dlg.ShowDialog() -ne 'OK') { Write-Host 'Cancelado. No se cambió nada.'; exit 1 }
        $Carpeta = $dlg.SelectedPath
    }
    if (-not (Test-Path -LiteralPath (Join-Path $Carpeta 'TopSpinCore.dll'))) { throw 'Esa no es la carpeta del juego: no tiene TopSpinCore.dll.' }
    $Carpeta = (Resolve-Path -LiteralPath $Carpeta).ProviderPath
    # cada paso y el archivo que muestra que ya está puesto
    $pasos = @(
        @('nadal.bin', 'override\nadal_moves.txt'),
        @('djokovic.bin', 'override\djokovic_reglas.txt'),
        @('djoko2026.bin', 'override\nadal_reglas.txt'),
        @('delpotro.bin', 'override\delpotro_reglas.txt')
    )
    $faltan = @($pasos | Where-Object { -not (Test-Path -LiteralPath (Join-Path $Carpeta $_[1])) } | ForEach-Object { $_[0] })
    if (-not $faltan) { Write-Host 'Esta carpeta ya tiene la última versión. No hace falta actualizar.' -ForegroundColor Green; exit 0 }
    $exe = Join-Path $Carpeta 'Jugar Top Spin.exe'
    if (Get-Process | Where-Object { $_.Path -eq $exe }) { throw 'El juego está abierto. Cerralo y volvé a probar.' }

    Write-Host 'Comprobando y armando los archivos (tarda unos segundos)...'
    $u = New-Object TopSpinUpdate $Carpeta
    foreach ($f in $faltan) { $u.Build((Join-Path $PSScriptRoot $f)) }

    $resp = Join-Path $Carpeta ('respaldo ' + (Get-Date -Format 'yyyy-MM-dd HH.mm.ss'))
    foreach ($rel in $u.Paths) {
        $src = Join-Path $Carpeta $rel
        $dst = Join-Path $resp $rel
        if ((Test-Path -LiteralPath $src) -and -not (Test-Path -LiteralPath $dst)) {
            [void][IO.Directory]::CreateDirectory((Split-Path $dst))
            Copy-Item -LiteralPath $src -Destination $dst
        }
    }
    # el archivo del último paso va al final: es la marca de que la actualización terminó
    $orden = 0..($u.Paths.Count - 1) | Sort-Object { $u.Paths[$_] -eq $pasos[-1][1] }
    try {
        foreach ($i in $orden) {
            $dst = Join-Path $Carpeta $u.Paths[$i]
            [void][IO.Directory]::CreateDirectory((Split-Path $dst))
            [IO.File]::WriteAllBytes($dst, $u.Contents[$i])
            Write-Host "  $($u.Paths[$i])"
        }
    }
    catch {
        foreach ($rel in $u.Paths) {
            $b = Join-Path $resp $rel
            $dst = Join-Path $Carpeta $rel
            if (Test-Path -LiteralPath $b) { Copy-Item -LiteralPath $b -Destination $dst -Force }
            elseif (Test-Path -LiteralPath $dst) { Remove-Item -LiteralPath $dst }
        }
        throw
    }
    Write-Host ''
    Write-Host 'Listo: el juego quedó en la última versión.' -ForegroundColor Green
    exit 0
}
catch {
    $e = $_.Exception
    while ($e.InnerException) { $e = $e.InnerException }
    Write-Host ''
    Write-Host "No se pudo actualizar: $($e.Message)" -ForegroundColor Red
    exit 1
}
