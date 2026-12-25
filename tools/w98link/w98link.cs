// w98link.exe - the other computer's end of the serial test link
// (docs/W98LINK.md): drives the test agent W98AGENT.EXE on a win98rw
// machine over a null-modem cable, shows the kernel log, tests a cable.
//
// Build on any Windows with .NET Framework 4 (nothing to install):
//   %WINDIR%\Microsoft.NET\Framework\v4.0.30319\csc.exe /nologo /optimize
//       /out:w98link.exe w98link.cs              (build.cmd does this)
// or with Mono: mcs -langversion:5 -r:System.Drawing w98link.cs
// C# 5 only: that is what the Framework's own csc.exe compiles.
//
// SPDX-License-Identifier: GPL-2.0-or-later
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.IO.Ports;
using System.Net.Sockets;
using System.Text;
using System.Threading;

class AgentException : Exception
{
    public AgentException(string m) : base(m) { }
}

class DiffersException : AgentException
{
    public DiffersException(string m) : base(m) { }
}

// ------------------------------------------------------------ the wire
abstract class Wire : IDisposable
{
    public int Baud = 115200;
    public abstract int Read(byte[] b, int timeoutMs);     // 0: nothing in time
    public abstract void Write(byte[] b, int n);
    public abstract void Dispose();

    // COM3, COM3:57600, tcp:host:port
    public static Wire Open(string spec, bool flow)
    {
        if (spec.StartsWith("tcp:", StringComparison.OrdinalIgnoreCase)) {
            int c = spec.LastIndexOf(':');
            return new TcpWire(spec.Substring(4, c - 4), int.Parse(spec.Substring(c + 1)));
        }
        int baud = 115200;
        int k = spec.IndexOf(':');
        if (k > 0) {
            baud = int.Parse(spec.Substring(k + 1));
            spec = spec.Substring(0, k);
        }
        return new SerialWire(spec, baud, flow);
    }
}

class SerialWire : Wire
{
    SerialPort p;
    bool flow;
    public SerialWire(string name, int baud, bool flow)
    {
        Baud = baud;
        this.flow = flow;
        p = new SerialPort(name, baud, Parity.None, 8, StopBits.One);
        p.DtrEnable = true;
        p.RtsEnable = true;         // our RTS up: the kernel's CTS
        p.WriteTimeout = 2000;
        p.ReadBufferSize = 65536;
        p.WriteBufferSize = 65536;
        p.Open();
    }
    public override int Read(byte[] b, int timeoutMs)
    {
        p.ReadTimeout = Math.Max(1, timeoutMs);
        try {
            return p.Read(b, 0, b.Length);
        } catch (TimeoutException) {
            return 0;
        }
    }
    // RTS/CTS only while the far end holds CTS up: with a cable that has no
    // such wires, or a machine that is off, a write would wait forever
    public override void Write(byte[] b, int n)
    {
        Handshake h = flow && p.CtsHolding ? Handshake.RequestToSend : Handshake.None;
        if (p.Handshake != h)
            p.Handshake = h;
        try {
            p.Write(b, 0, n);
        } catch (TimeoutException) {
            p.DiscardOutBuffer();   // lost: the request is repeated
        }
    }
    public override void Dispose() { p.Close(); }
    public SerialPort Port { get { return p; } }
}

class TcpWire : Wire
{
    TcpClient c;
    NetworkStream s;
    public TcpWire(string host, int port)
    {
        c = new TcpClient(host, port);
        c.NoDelay = true;
        s = c.GetStream();
    }
    public override int Read(byte[] b, int timeoutMs)
    {
        s.ReadTimeout = Math.Max(1, timeoutMs);
        try {
            int n = s.Read(b, 0, b.Length);
            if (n == 0)
                throw new AgentException("the connection closed");
            return n;
        } catch (IOException) {
            return 0;
        }
    }
    public override void Write(byte[] b, int n) { s.Write(b, 0, n); }
    public override void Dispose() { c.Close(); }
}

// ------------------------------------------------------- CRC-32, LZ4
static class Crc
{
    static uint[] tab = Make();
    static uint[] Make()
    {
        uint[] t = new uint[256];
        for (uint i = 0; i < 256; i++) {
            uint c = i;
            for (int k = 0; k < 8; k++)
                c = (c & 1) != 0 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            t[i] = c;
        }
        return t;
    }
    public static uint Of(byte[] b, int at, int n, uint c = 0)
    {
        c = ~c;
        for (int i = 0; i < n; i++)
            c = tab[(c ^ b[at + i]) & 0xFF] ^ (c >> 8);
        return ~c;
    }
}

static class Lz4
{
    public static byte[] Unpack(byte[] s, int at, int n, int outLen)
    {
        byte[] d = new byte[outLen];
        int i = at, end = at + n, o = 0;
        for (;;) {
            int t = s[i++];
            int lit = t >> 4;
            if (lit == 15) { int b; do { b = s[i++]; lit += b; } while (b == 255); }
            Buffer.BlockCopy(s, i, d, o, lit);
            i += lit;
            o += lit;
            if (i >= end)
                break;
            int off = s[i] | s[i + 1] << 8;
            i += 2;
            int m = (t & 15) + 4;
            if ((t & 15) == 15) { int b; do { b = s[i++]; m += b; } while (b == 255); }
            if (off == 0 || off > o)
                throw new AgentException("damaged LZ4 block");
            for (int k = 0; k < m; k++, o++)
                d[o] = d[o - off];
        }
        if (o != outLen)
            throw new AgentException("damaged LZ4 block");
        return d;
    }

    // greedy, inputs up to 64 KiB; null if it does not pay
    public static byte[] Pack(byte[] s, int at, int n)
    {
        var o = new MemoryStream();
        var tab = new Dictionary<uint, int>();
        int i = 0, anchor = 0;
        while (i + 12 <= n) {
            uint k = BitConverter.ToUInt32(s, at + i);
            int j;
            bool hit = tab.TryGetValue(k, out j);
            tab[k] = i;
            if (!hit || i - j > 65535) { i++; continue; }
            int m = 4;
            while (i + m < n - 5 && s[at + j + m] == s[at + i + m])
                m++;
            Seq(o, s, at + anchor, i - anchor, i - j, m);
            i += m;
            anchor = i;
        }
        Seq(o, s, at + anchor, n - anchor, 0, 0);
        return o.Length < n ? o.ToArray() : null;
    }

    static void Len(MemoryStream o, int v)
    {
        while (v >= 255) { o.WriteByte(255); v -= 255; }
        o.WriteByte((byte)v);
    }

    static void Seq(MemoryStream o, byte[] s, int from, int lit, int off, int m)
    {
        int tok = Math.Min(lit, 15) << 4;
        if (m != 0)
            tok |= Math.Min(m - 4, 15);
        o.WriteByte((byte)tok);
        if (lit >= 15)
            Len(o, lit - 15);
        o.Write(s, from, lit);
        if (m == 0)
            return;
        o.WriteByte((byte)off);
        o.WriteByte((byte)(off >> 8));
        if (m - 4 >= 15)
            Len(o, m - 4 - 15);
    }
}

// text between frames to the console, without the bytes of damaged frames:
// those seldom have 16 printable ones in a row
class Text
{
    StringBuilder run = new StringBuilder();    // printable, too few so far
    bool on;                                    // in a text

    public void Show(byte[] b)
    {
        var o = new StringBuilder();
        foreach (byte c in b) {
            if (c != 9 && c != 10 && c != 13 && (c < 32 || c > 126)) {
                run.Clear();
                on = false;
                continue;
            }
            run.Append((char)c);
            if (on || run.Length >= 16) {
                o.Append(run);
                run.Clear();
                on = true;
            }
        }
        Console.Error.Write(o);
    }
}

// ------------------------------------------------------------ the agent
class Agent
{
    public const int HELLO = 1, RUN = 2, WAIT = 3, READ = 4, WRITE = 5, DEL = 6, MKDIR = 7, LIST = 8, CRC = 9,
        REPLACE = 10,
        SHOT = 0x10, SHOTREAD = 0x11, KEYS = 0x12, MOUSE = 0x13, LOG = 0x14, REBOOT = 0x15, QUIT = 0x16,
        WATCHDOG = 0x17;
    const int MAXP = 1100, CHUNK = 1024;

    Wire w;
    byte seq = (byte)new Random().Next(256);
    List<byte> buf = new List<byte>();
    byte[] rd = new byte[8192];
    public Action<byte[]> Raw = new Text().Show;
    public int Retries;
    public int Tries = 8;
    uint proto;                     // the agent's, 0 before it said HELLO

    public Agent(Wire wire) { w = wire; }

    // a whole frame from buf, or null; bytes that make none go to Raw
    byte[] Frame(out int type, out int fseq)
    {
        type = fseq = 0;
        for (;;) {
            int i = 0;
            while (i + 1 < buf.Count && !(buf[i] == 0xA5 && buf[i + 1] == 0x5A))
                i++;
            if (i + 1 >= buf.Count) {
                int keep = buf.Count > 0 && buf[buf.Count - 1] == 0xA5 ? 1 : 0;
                Flush(buf.Count - keep);
                return null;
            }
            Flush(i);
            if (buf.Count < 6)
                return null;
            int n = buf[4] | buf[5] << 8;
            if (n > MAXP) { Flush(1); continue; }
            if (buf.Count < 10 + n)
                return null;
            byte[] f = buf.GetRange(0, 10 + n).ToArray();
            uint want = BitConverter.ToUInt32(f, 6 + n);
            if (Crc.Of(f, 2, 4 + n) != want) { Flush(1); continue; }
            buf.RemoveRange(0, 10 + n);
            type = f[2];
            fseq = f[3];
            byte[] p = new byte[n];
            Buffer.BlockCopy(f, 6, p, 0, n);
            return p;
        }
    }

    void Flush(int n)
    {
        if (n <= 0)
            return;
        Raw(buf.GetRange(0, n).ToArray());
        buf.RemoveRange(0, n);
    }

    public byte[] Call(int type, byte[] payload, int timeoutMs = 0, int tries = 0)
    {
        seq++;
        byte[] f = new byte[10 + payload.Length];
        f[0] = 0xA5; f[1] = 0x5A; f[2] = (byte)type; f[3] = seq;
        f[4] = (byte)payload.Length; f[5] = (byte)(payload.Length >> 8);
        Buffer.BlockCopy(payload, 0, f, 6, payload.Length);
        BitConverter.GetBytes(Crc.Of(f, 2, 4 + payload.Length)).CopyTo(f, 6 + payload.Length);
        int wait = timeoutMs > 0 ? timeoutMs : 1000 + f.Length * 20000 / w.Baud;
        if (tries == 0)
            tries = Tries;
        for (int t = 0; t < tries; t++) {
            if (t > 0) {
                Retries++;
                Flush(buf.Count);   // the start of an answer whose rest was lost, or a false one
            }
            w.Write(f, f.Length);
            var sw = Stopwatch.StartNew();
            while (sw.ElapsedMilliseconds < wait) {
                int n = w.Read(rd, 20);
                for (int i = 0; i < n; i++)
                    buf.Add(rd[i]);
                int ft, fs;
                byte[] p;
                while ((p = Frame(out ft, out fs)) != null) {
                    if (fs != seq)
                        continue;               // an old answer
                    if (ft == 0xFF) {
                        string left = p.Length > 4 ? Encoding.GetEncoding(1252).GetString(p, 4, p.Length - 4).TrimEnd('\0') : "";
                        throw new AgentException("the agent says: error " + BitConverter.ToUInt32(p, 0) +
                                                 " (" + new System.ComponentModel.Win32Exception((int)BitConverter.ToUInt32(p, 0)).Message + ")" +
                                                 (left != "" ? ": the old file is now " + left : ""));
                    }
                    if (ft == (type | 0x80))
                        return p;
                }
            }
        }
        throw new AgentException("no answer from the agent (request " + type + ")");
    }

    // just reads the wire, for "term"
    public void Pump(int ms)
    {
        int n = w.Read(rd, ms);
        for (int i = 0; i < n; i++)
            buf.Add(rd[i]);
        int ft, fs;
        while (Frame(out ft, out fs) != null) { }
    }

    static byte[] Cat(params byte[][] parts)
    {
        var m = new MemoryStream();
        foreach (var p in parts)
            m.Write(p, 0, p.Length);
        return m.ToArray();
    }
    static byte[] U32(uint v) { return BitConverter.GetBytes(v); }
    static byte[] Str(string s) { return Cat(Encoding.GetEncoding(1252).GetBytes(s), new byte[] { 0 }); }

    public string Hello(int timeoutMs = 0)
    {
        byte[] p = Call(HELLO, new byte[0], timeoutMs, timeoutMs > 0 ? 1 : 0);
        proto = BitConverter.ToUInt32(p, 0);
        int e = Array.IndexOf(p, (byte)0, 12);
        return Encoding.GetEncoding(1252).GetString(p, 12, (e < 0 ? p.Length : e) - 12);
    }

    public uint Run(string cmd) { return BitConverter.ToUInt32(Call(RUN, Cat(U32(0), Str(cmd))), 0); }

    // the exit code, or -1 if it still runs after limitMs
    public long Wait(uint id, int limitMs)
    {
        var sw = Stopwatch.StartNew();
        for (;;) {
            byte[] p = Call(WAIT, U32(id));
            if (BitConverter.ToUInt32(p, 0) != 0)
                return BitConverter.ToUInt32(p, 4);
            if (limitMs >= 0 && sw.ElapsedMilliseconds > limitMs)
                return -1;
            Thread.Sleep(200);
        }
    }

    public void Put(byte[] data, string remote, Action<long> progress = null)
    {
        byte[] rp = Str(remote);
        int room = MAXP - 10 - rp.Length;
        long off = 0;
        uint flags = 1;
        do {
            int raw = (int)Math.Min(4 * CHUNK, data.Length - off);
            byte[] packed = Lz4.Pack(data, (int)off, raw);
            byte[] body;
            int step;
            uint fl = flags;
            if (packed != null && packed.Length + 4 <= room) {
                body = Cat(U32((uint)raw), packed);
                fl |= 2;
                step = raw;
            } else {
                step = (int)Math.Min(Math.Min(CHUNK, room), data.Length - off);
                body = new byte[step];
                Buffer.BlockCopy(data, (int)off, body, 0, step);
            }
            Call(WRITE, Cat(U32((uint)off), U32(fl), new byte[] { (byte)rp.Length, (byte)(rp.Length >> 8) }, rp, body));
            off += step;
            flags = 0;
            if (progress != null)
                progress(off);
        } while (off < data.Length);
    }

    public byte[] Get(string remote, Action<long> progress = null)
    {
        byte[] rp = Str(remote);
        var o = new MemoryStream();
        for (;;) {
            byte[] p = Call(READ, Cat(U32((uint)o.Length), U32(CHUNK), rp));
            uint size = BitConverter.ToUInt32(p, 0);
            o.Write(p, 4, p.Length - 4);
            if (progress != null)
                progress(o.Length);
            if (o.Length >= size || p.Length == 4)
                return o.ToArray();
        }
    }

    // Put, checked. The file there stays as it was until the new one, sent
    // under another name next to it, is whole on the disk.
    public void Send(byte[] data, string remote, Action<long> progress = null)
    {
        const string PART = "W98LINK.TMP";
        if (proto == 0)
            Hello();
        if (proto < 2) {
            Console.Error.WriteLine("w98link: the agent there is older and replaces files at once");
            Put(data, remote, progress);
            Check(data, remote, remote);
            return;
        }
        int cut = remote.LastIndexOfAny(new[] { '\\', '/', ':' }) + 1;
        if (remote.Substring(cut).ToUpperInvariant() == PART)
            throw new AgentException(PART + " is the name of a file on its way");
        string part = remote.Substring(0, cut) + PART;
        try {
            Put(data, part, progress);
            Check(data, remote, part);
            Call(REPLACE, Cat(Str(part), Str(remote)), 0, 120);
        } catch (AgentException) {
            try {                       // if the link is still there
                Call(DEL, Str(part), 1000, 1);
            } catch (AgentException) {
            } catch (IOException) {
            }
            throw;
        }
    }

    // the file at the path at, on its way to remote, has exactly these bytes
    void Check(byte[] data, string remote, string at)
    {
        uint size, crc;
        Crc32(at, out size, out crc);
        if (size != data.Length || crc != Crc.Of(data, 0, data.Length))
            throw new DiffersException("the file there is different: " + remote + ", " + size + " bytes, CRC " + crc.ToString("X8"));
    }

    public void Crc32(string remote, out uint size, out uint crc)
    {
        // a large file takes the other side a while: the request is repeated
        // every second and carried out once
        byte[] p = Call(CRC, Str(remote), 0, 120);
        size = BitConverter.ToUInt32(p, 0);
        crc = BitConverter.ToUInt32(p, 4);
    }

    public List<string> List(string pattern)
    {
        var r = new List<string>();
        uint i = 0;
        while (i != 0xFFFFFFFF) {
            byte[] p = Call(LIST, Cat(U32(i), Str(pattern)));
            i = BitConverter.ToUInt32(p, 0);
            int o = 4;
            while (o < p.Length) {
                uint attr = BitConverter.ToUInt32(p, o), size = BitConverter.ToUInt32(p, o + 4);
                int e = Array.IndexOf(p, (byte)0, o + 8);
                string name = Encoding.GetEncoding(1252).GetString(p, o + 8, e - o - 8);
                r.Add(string.Format("{0,-14} {1,10}", name, (attr & 16) != 0 ? "<DIR>" : size.ToString()));
                o = e + 1;
            }
        }
        return r;
    }

    public void Path(int type, string remote) { Call(type, Str(remote)); }

    // the screenshot taken by SHOT: n bytes of blocks, unpacked into the
    // bottom-up DIB rows
    public byte[] ShotData(int n)
    {
        var s = new MemoryStream();
        while (s.Length < n) {
            byte[] p = Call(SHOTREAD, Cat(U32((uint)s.Length), U32(CHUNK)));
            if (p.Length == 0)
                throw new AgentException("the screenshot is shorter than said");
            s.Write(p, 0, p.Length);
        }
        byte[] b = s.ToArray();
        var img = new MemoryStream();
        for (int o = 0; o < b.Length;) {
            int raw = (int)BitConverter.ToUInt32(b, o), packed = (int)BitConverter.ToUInt32(b, o + 4);
            if (packed == raw)
                img.Write(b, o + 8, raw);
            else {
                byte[] d = Lz4.Unpack(b, o + 8, packed, raw);
                img.Write(d, 0, d.Length);
            }
            o += 8 + packed;
        }
        return img.ToArray();
    }

    public void Keys(byte[] codes) { Call(KEYS, codes, 0, 60); }
    public void Mouse(int dx, int dy, int buttons, int wheel)
    {
        Call(MOUSE, Cat(U32((uint)dx), U32((uint)dy), U32((uint)buttons), U32((uint)wheel)));
    }

    public byte[] Log(ref uint pos)
    {
        byte[] p = Call(LOG, U32(pos));
        pos = BitConverter.ToUInt32(p, 0);
        byte[] t = new byte[p.Length - 4];
        Buffer.BlockCopy(p, 4, t, 0, t.Length);
        return t;
    }

    // the kernel log as it grows, through broken links and restarts
    public void Follow(Action<byte[]> show)
    {
        uint pos = 0;
        byte[] tail = new byte[0];
        bool lost = false;
        for (;;) {
            byte[] t;
            try {
                if (lost) {
                    // the same log goes on only if the text before pos is
                    // what came last; else the machine has restarted
                    uint at = pos - (uint)tail.Length;
                    t = Log(ref at);
                    bool same = tail.Length > 0 && t.Length >= tail.Length;
                    for (int i = 0; same && i < tail.Length; i++)
                        same = t[i] == tail[i];
                    if (!same) {
                        pos = 0;
                        tail = new byte[0];
                    }
                    Console.Error.WriteLine("w98link: the agent answers again");
                    lost = false;
                }
                t = Log(ref pos);
            } catch (AgentException) {
                if (!lost)
                    Console.Error.WriteLine("w98link: no answer from the agent, waiting for it");
                lost = true;
                continue;
            }
            show(t);
            tail = Cat(tail, t);
            if (tail.Length > 64) {
                byte[] last = new byte[64];
                Buffer.BlockCopy(tail, tail.Length - 64, last, 0, 64);
                tail = last;
            }
            if (t.Length == 0)
                Thread.Sleep(1000);
        }
    }
}

// ------------------------------------------------- the files to sync
// The C:\ tree of a folder or of a disk image (the system disk of the
// build, system.img: an MBR with a FAT16 partition, or FAT16 alone).
static class Tree
{
    static readonly string[] Skip = { "W98SYNC.LST", "W98RW.LOG", "W98RW.OLD", "WINDOWS\\SYSTEM.DAT", "WINDOWS\\USER.DAT" };

    public static bool Is83(string n)
    {
        int dot = n.IndexOf('.');
        string b = dot < 0 ? n : n.Substring(0, dot), e = dot < 0 ? "" : n.Substring(dot + 1);
        if (b.Length == 0 || b.Length > 8 || e.Length > 3 || e.IndexOf('.') >= 0)
            return false;
        foreach (char c in b + e)
            if (!(char.IsLetterOrDigit(c) && c < 128) && "_-~!#$%&'(){}^@`".IndexOf(c) < 0)
                return false;
        return true;
    }

    static void Add(SortedDictionary<string, byte[]> o, string rel, byte[] data, bool all)
    {
        rel = rel.ToUpperInvariant();
        if (!all && Array.IndexOf(Skip, rel) >= 0)
            return;
        o["C:\\" + rel] = data;
    }

    public static SortedDictionary<string, byte[]> Load(string src, bool all)
    {
        var o = new SortedDictionary<string, byte[]>(StringComparer.Ordinal);
        if (Directory.Exists(src)) {
            string root = System.IO.Path.GetFullPath(src).TrimEnd('\\', '/');
            foreach (string f in Directory.GetFiles(root, "*", SearchOption.AllDirectories)) {
                string rel = f.Substring(root.Length + 1).Replace('/', '\\');
                bool ok = true;
                foreach (string part in rel.Split('\\'))
                    ok = ok && Is83(part.ToUpperInvariant());
                if (!ok) {
                    Console.Error.WriteLine("w98link: skipped (not an 8.3 name): " + rel);
                    continue;
                }
                Add(o, rel, File.ReadAllBytes(f), all);
            }
            return o;
        }
        new Fat16(File.ReadAllBytes(src)).Walk(o, 0, "", all);
        return o;
    }

    class Fat16
    {
        byte[] d;
        long fat, root, data;
        int spc, rootEntries;

        public Fat16(byte[] img)
        {
            d = img;
            long start = 0;
            if (U16(11) != 512) {       /* not a boot sector: an MBR */
                for (int i = 0; i < 4 && start == 0; i++) {
                    int e = 446 + i * 16, t = d[e + 4];
                    if (t == 4 || t == 6 || t == 0x0E)
                        start = BitConverter.ToUInt32(d, e + 8) * 512L;
                }
                if (start == 0)
                    throw new AgentException("no FAT16 partition in the image");
            }
            if (U16(start + 11) != 512 || U16(start + 22) == 0)
                throw new AgentException("not FAT16 (512-byte sectors, a FAT of 16 bits)");
            spc = d[start + 13];
            fat = start + U16(start + 14) * 512L;
            root = fat + d[start + 16] * (long)U16(start + 22) * 512;
            rootEntries = U16(start + 17);
            data = root + rootEntries * 32L;
        }

        int U16(long at) { return d[at] | d[at + 1] << 8; }

        byte[] Read(int cl, long size, bool dir)
        {
            var m = new MemoryStream();
            int csz = spc * 512;
            for (int n = 0; cl >= 2 && cl < 0xFFF8 && n < 65536; n++) {
                m.Write(d, (int)(data + (cl - 2) * (long)csz), csz);
                cl = U16(fat + cl * 2L);
            }
            byte[] b = m.ToArray();
            if (!dir && b.Length > size)
                Array.Resize(ref b, (int)size);
            return b;
        }

        // cl 0: the root directory
        public void Walk(SortedDictionary<string, byte[]> o, int cl, string prefix, bool all)
        {
            byte[] dir;
            if (cl == 0) {
                dir = new byte[rootEntries * 32];
                Buffer.BlockCopy(d, (int)root, dir, 0, dir.Length);
            } else
                dir = Read(cl, 0, true);
            for (int e = 0; e + 32 <= dir.Length; e += 32) {
                byte first = dir[e], attr = dir[e + 11];
                if (first == 0)
                    break;
                if (first == 0xE5 || first == '.' || attr == 0x0F || (attr & 8) != 0)
                    continue;
                string name = Encoding.ASCII.GetString(dir, e, 8).TrimEnd();
                string ext = Encoding.ASCII.GetString(dir, e + 8, 3).TrimEnd();
                if (first == 5)
                    name = (char)0xE5 + name.Substring(1);
                if (ext.Length > 0)
                    name += "." + ext;
                int start = dir[e + 26] | dir[e + 27] << 8;
                if ((attr & 0x10) != 0)
                    Walk(o, start, prefix + name + "\\", all);
                else
                    Add(o, prefix + name, Read(start, BitConverter.ToUInt32(dir, e + 28), false), all);
            }
        }
    }
}

// ---------------------------------------------------------- the commands
static class Program
{
    const string Usage =
@"w98link - drive a win98rw machine's test agent over a serial cable (docs/W98LINK.md)

w98link PORT COMMAND [ARGS]       PORT: COM3, COM3:57600, tcp:host:port
  hello                           the agent's line (version, memory, screen)
  run ""CMD"" [/wait SECONDS]       start a program; /wait: its exit code
                                  (w98link's own exit code: 0 if it was 0)
  put LOCAL REMOTE                send a file (LZ4 packed, CRC checked;
                                  REMOTE changes only once the whole file is there)
  get REMOTE LOCAL                fetch a file (CRC checked; LOCAL changes
                                  only once the whole file is here)
  crc REMOTE                      size and CRC-32 of a file
  ls PATTERN                      list (C:\*.*)
  del REMOTE | mkdir REMOTE
  shot FILE.png|.bmp [/24]        a screenshot (16 bits, /24: 24 bits)
  type TEXT                       type on the keyboard (\n: Enter)
  keys HEX...                     scan codes (set 1), e.g. 1C 9C
  mouse DX DY [BUTTONS]           move the mouse (buttons: 1 left, 2 right)
  log [/follow]                   the kernel log; /follow goes on through restarts
  reboot [/hard] | quit
  watchdog SECONDS                the kernel restarts the machine when the
                                  agent stops for that long (0: off)
  reset                           three breaks on the line: the kernel
                                  restarts the machine, agent or not
  sync FOLDER|DISK.IMG [/wait MIN] [/all]
                                  update the disk before Windows starts:
                                  the loader W98SYNC lists what it has,
                                  only changed files are sent (LZ4); an
                                  agent that answers is told to reboot
  term                            show what comes in (the kernel log
                                  before the agent runs, a panic)
w98link cabletest PORT1 PORT2 [BAUD] [SECONDS]
                                  two ends of a cable on one computer:
                                  data both ways, errors counted
Options: /noflow (no RTS/CTS).";

    static int Main(string[] a)
    {
        try {
            return Run(a);
        } catch (AgentException e) {
            Console.Error.WriteLine("w98link: " + e.Message);
            return 2;
        } catch (Exception e) {
            Console.Error.WriteLine("w98link: " + e.Message);
            return 3;
        }
    }

    static bool Has(string[] a, string opt)
    {
        foreach (string s in a)
            if (string.Equals(s, opt, StringComparison.OrdinalIgnoreCase) ||
                string.Equals(s, "-" + opt.Substring(1), StringComparison.OrdinalIgnoreCase))
                return true;
        return false;
    }

    static string After(string[] a, string opt)
    {
        for (int i = 0; i + 1 < a.Length; i++)
            if (string.Equals(a[i], opt, StringComparison.OrdinalIgnoreCase))
                return a[i + 1];
        return null;
    }

    static int Run(string[] a)
    {
        if (a.Length >= 3 && a[0].ToLower() == "cabletest")
            return CableTest(a);
        if (a.Length < 2) {
            Console.WriteLine(Usage);
            return 1;
        }
        using (Wire w = Wire.Open(a[0], !Has(a, "/noflow"))) {
            var ag = new Agent(w);
            string cmd = a[1].ToLower();
            switch (cmd) {
            case "hello":
                Console.WriteLine(ag.Hello());
                return 0;
            case "run": {
                uint id = ag.Run(a[2]);
                string s = After(a, "/wait");
                if (s == null)
                    return 0;
                long code = ag.Wait(id, (int)(double.Parse(s) * 1000));
                if (code < 0) {
                    Console.WriteLine("still running");
                    return 1;
                }
                Console.WriteLine("exit code " + code);
                return code == 0 ? 0 : 1;
            }
            case "put": {
                byte[] d = File.ReadAllBytes(a[2]);
                var sw = Stopwatch.StartNew();
                ag.Send(d, a[3], Progress(d.Length));
                Console.Error.WriteLine();
                Console.WriteLine("{0} bytes in {1:0.0} s, CRC ok", d.Length, sw.Elapsed.TotalSeconds);
                return 0;
            }
            case "get": {
                var sw = Stopwatch.StartNew();
                byte[] d = ag.Get(a[2], Progress(0));
                Console.Error.WriteLine();
                uint size, crc;
                ag.Crc32(a[2], out size, out crc);
                if (size != d.Length || crc != Crc.Of(d, 0, d.Length))
                    throw new AgentException("the copy is different from the file there");
                Save(a[3], d);
                Console.WriteLine("{0} bytes in {1:0.0} s, CRC ok", d.Length, sw.Elapsed.TotalSeconds);
                return 0;
            }
            case "crc": {
                uint size, crc;
                ag.Crc32(a[2], out size, out crc);
                Console.WriteLine("{0} bytes, CRC-32 {1:X8}", size, crc);
                return 0;
            }
            case "ls":
                foreach (string s in ag.List(a.Length > 2 ? a[2] : "C:\\*.*"))
                    Console.WriteLine(s);
                return 0;
            case "del": ag.Path(Agent.DEL, a[2]); return 0;
            case "mkdir": ag.Path(Agent.MKDIR, a[2]); return 0;
            case "shot":
                return Shot(ag, a[2], Has(a, "/24") ? 24 : 16);
            case "type":
                ag.Keys(TextCodes(a[2].Replace("\\n", "\n")));
                return 0;
            case "keys": {
                var b = new List<byte>();
                for (int i = 2; i < a.Length; i++)
                    b.Add(Convert.ToByte(a[i], 16));
                ag.Keys(b.ToArray());
                return 0;
            }
            case "mouse":
                ag.Mouse(int.Parse(a[2]), int.Parse(a[3]), a.Length > 4 ? int.Parse(a[4]) : 0, 0);
                return 0;
            case "log": {
                uint pos = 0;
                var enc = Encoding.GetEncoding(866);
                Action<byte[]> show = delegate(byte[] b) { Console.Write(enc.GetString(b)); };
                if (Has(a, "/follow"))
                    ag.Follow(show);
                byte[] t;
                while ((t = ag.Log(ref pos)).Length > 0)
                    show(t);
                return 0;
            }
            case "reboot":
                ag.Call(Agent.REBOOT, BitConverter.GetBytes(Has(a, "/hard") ? 1u : 0u));
                return 0;
            case "quit":
                ag.Call(Agent.QUIT, new byte[0]);
                return 0;
            case "watchdog":
                ag.Call(Agent.WATCHDOG, BitConverter.GetBytes(uint.Parse(a[2])));
                return 0;
            case "reset": {
                var sp = w as SerialWire;
                if (sp == null)
                    throw new AgentException("reset needs a serial port");
                Thread.Sleep(300);      // a break counts only after a silence
                for (int i = 0; i < 3; i++) {
                    sp.Port.BreakState = true;
                    Thread.Sleep(300);
                    sp.Port.BreakState = false;
                    Thread.Sleep(300);
                }
                Console.WriteLine("three breaks sent");
                return 0;
            }
            case "sync": {
                string m = After(a, "/wait");
                return Sync(ag, Tree.Load(a[2], Has(a, "/all")), (int)((m == null ? 10 : double.Parse(m)) * 60000));
            }
            case "term":
                ag.Raw = delegate(byte[] b) { Console.Write(Encoding.GetEncoding(866).GetString(b)); };
                Console.Error.WriteLine("w98link: showing what comes in; Ctrl+C ends");
                for (;;)
                    ag.Pump(200);
            }
            Console.WriteLine(Usage);
            return 1;
        }
    }

    // the loader W98SYNC (DOS, before the kernel) gives its list of what the
    // disk has (size and CRC-32); only what differs is sent and checked
    static int Sync(Agent ag, SortedDictionary<string, byte[]> files, int waitMs)
    {
        var sw = Stopwatch.StartNew();
        bool told = false;
        string line;
        for (;;) {
            try {
                line = ag.Hello(250);
                if (line.StartsWith("win98rw sync"))
                    break;
                if (!told) {
                    Console.Error.WriteLine("w98link: the agent answers: restarting the machine for the loader");
                    ag.Call(Agent.REBOOT, BitConverter.GetBytes(0u));
                    told = true;
                }
            } catch (AgentException) {
            }
            if (sw.ElapsedMilliseconds > waitMs)
                throw new AgentException("the loader did not call (W98SYNC in FDCONFIG.SYS?)");
        }
        Console.WriteLine(line);
        ag.Tries = 40;                  // the loader waits a minute for a broken link
        var have = new Dictionary<string, KeyValuePair<long, uint>>(StringComparer.OrdinalIgnoreCase);
        foreach (string ln in Encoding.GetEncoding(1252).GetString(ag.Get("?LIST")).Split('\n')) {
            string[] p = ln.Trim().Split(new[] { ' ', '\t' }, StringSplitOptions.RemoveEmptyEntries);
            if (p.Length == 3)
                have[p[0]] = new KeyValuePair<long, uint>(long.Parse(p[1]), Convert.ToUInt32(p[2], 16));
        }
        var dirs = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        int sent = 0;
        long bytes = 0;
        sw.Restart();
        foreach (var f in files) {
            byte[] d = f.Value;
            uint want = Crc.Of(d, 0, d.Length);
            KeyValuePair<long, uint> h;
            if (have.TryGetValue(f.Key, out h) && h.Key == d.Length && h.Value == want)
                continue;
            string[] parts = f.Key.Split('\\');
            for (int i = 2; i < parts.Length; i++) {
                string dir = string.Join("\\", parts, 0, i);
                if (dirs.Add(dir))
                    ag.Path(Agent.MKDIR, dir);
            }
            try {
                ag.Send(d, f.Key);
            } catch (DiffersException) {
                ag.Send(d, f.Key);      // once more
            }
            sent++;
            bytes += d.Length;
            Console.WriteLine("sent {0} ({1} bytes)", f.Key, d.Length);
        }
        ag.Call(Agent.QUIT, new byte[0]);
        Console.WriteLine("sync done: {0} of {1} files sent, {2} bytes in {3:0.0} s", sent, files.Count, bytes, sw.Elapsed.TotalSeconds);
        return 0;
    }

    static Action<long> Progress(long total)
    {
        return delegate(long n) {
            Console.Error.Write(total > 0 ? string.Format("\r{0} of {1} bytes", n, total) : string.Format("\r{0} bytes", n));
        };
    }

    // data in place of the local file path, which stays as it was if the
    // write fails: the bytes go to a new file next to it first
    static void Save(string path, byte[] data)
    {
        path = Path.GetFullPath(path);
        if (path.StartsWith("/dev/")) {         // Mono: a device, nothing to keep
            File.WriteAllBytes(path, data);
            return;
        }
        bool there = File.Exists(path);
        string part = Path.Combine(Path.GetDirectoryName(path), ".w98link-" + Guid.NewGuid().ToString("N"));
        string old = part + ".old";
        try {
            using (var f = new FileStream(part, FileMode.CreateNew, FileAccess.Write)) {
                f.Write(data, 0, data.Length);
                f.Flush(true);
            }
            if (there)
                File.Replace(part, path, old);  // keeps the attributes and the access rights
            else
                File.Move(part, path);
        } catch {
            // Replace renames twice and can fail in between
            if (File.Exists(old) && !File.Exists(path))
                File.Move(old, path);
            File.Delete(part);
            throw;
        }
        try {
            File.Delete(old);
        } catch (Exception e) {     // the new file is in place all the same
            Console.Error.WriteLine("w98link: the old file is left as " + old + ": " + e.Message);
        }
    }

    static int Shot(Agent ag, string file, int bpp)
    {
        int w, h, bits;
        byte[] hd = ag.Call(Agent.SHOT, BitConverter.GetBytes((uint)bpp), 0, 120);
        w = (int)BitConverter.ToUInt32(hd, 0);
        h = (int)BitConverter.ToUInt32(hd, 4);
        bits = (int)BitConverter.ToUInt32(hd, 8);
        var sw = Stopwatch.StartNew();
        byte[] img = ag.ShotData((int)BitConverter.ToUInt32(hd, 12));
        int stride = (w * bits / 8 + 3) & ~3;
        if (img.Length != stride * h)
            throw new AgentException("the screenshot has " + img.Length + " bytes, not " + stride * h);
        // a BMP: the rows as they came (bottom-up)
        var bmp = new MemoryStream();
        var bw = new BinaryWriter(bmp);
        bw.Write((ushort)0x4D42); bw.Write(54 + img.Length); bw.Write(0); bw.Write(54);
        bw.Write(40); bw.Write(w); bw.Write(h); bw.Write((ushort)1); bw.Write((ushort)bits);
        bw.Write(0); bw.Write(img.Length); bw.Write(2835); bw.Write(2835); bw.Write(0); bw.Write(0);
        bw.Write(img);
        bw.Flush();
        if (file.EndsWith(".png", StringComparison.OrdinalIgnoreCase)) {
            bmp.Position = 0;
            var png = new MemoryStream();
            using (var b = new System.Drawing.Bitmap(bmp))
                b.Save(png, System.Drawing.Imaging.ImageFormat.Png);
            bmp = png;
        }
        Save(file, bmp.ToArray());
        Console.WriteLine("{0}x{1}, {2} bits, {3:0.0} s", w, h, bits, sw.Elapsed.TotalSeconds);
        return 0;
    }

    static readonly string Row1 = "1234567890-=", RowQ = "qwertyuiop[]", RowA = "asdfghjkl;'`", RowZ = "\\zxcvbnm,./";
    static readonly string Row1S = "!@#$%^&*()_+", RowQS = "QWERTYUIOP{}", RowAS = "ASDFGHJKL:\"~", RowZS = "|ZXCVBNM<>?";

    static byte[] TextCodes(string text)
    {
        var o = new List<byte>();
        foreach (char ch in text) {
            int code = 0;
            bool shift = false;
            int i;
            if (ch == ' ') code = 0x39;
            else if (ch == '\n') code = 0x1C;
            else if (ch == '\t') code = 0x0F;
            else if ((i = Row1.IndexOf(ch)) >= 0) code = 2 + i;
            else if ((i = Row1S.IndexOf(ch)) >= 0) { code = 2 + i; shift = true; }
            else if ((i = RowQ.IndexOf(ch)) >= 0) code = 0x10 + i;
            else if ((i = RowQS.IndexOf(ch)) >= 0) { code = 0x10 + i; shift = true; }
            else if ((i = RowA.IndexOf(ch)) >= 0) code = 0x1E + i;
            else if ((i = RowAS.IndexOf(ch)) >= 0) { code = 0x1E + i; shift = true; }
            else if ((i = RowZ.IndexOf(ch)) >= 0) code = 0x2B + i;
            else if ((i = RowZS.IndexOf(ch)) >= 0) { code = 0x2B + i; shift = true; }
            else throw new AgentException("no key for '" + ch + "'");
            if (shift) o.Add(0x2A);
            o.Add((byte)code);
            o.Add((byte)(code | 0x80));
            if (shift) o.Add(0xAA);
        }
        return o.ToArray();
    }

    // ------------------------------------------------------ cable test
    // Two ends of one null-modem cable on this computer (two USB-COM
    // adapters): blocks of random data each way at once, compared.
    static int CableTest(string[] a)
    {
        int baud = a.Length > 3 ? int.Parse(a[3]) : 115200;
        int secs = a.Length > 4 ? int.Parse(a[4]) : 10;
        bool flow = !Has(a, "/noflow");
        var p1 = new SerialWire(a[1], baud, flow);
        var p2 = new SerialWire(a[2], baud, flow);
        try {
            Console.WriteLine("{0} <-> {1}, {2} baud, {3}, {4} s each way",
                              a[1], a[2], baud, flow ? "RTS/CTS" : "no flow control", secs);
            // the modem lines: each end's DTR/RTS is the other's DSR/CTS
            p1.Port.DtrEnable = true; p2.Port.DtrEnable = false; Thread.Sleep(100);
            bool dsr = p2.Port.DsrHolding;
            p1.Port.DtrEnable = false; Thread.Sleep(100);
            dsr = dsr && !p2.Port.DsrHolding;
            p1.Port.DtrEnable = true; p2.Port.DtrEnable = true;
            Console.WriteLine("DTR -> DSR: {0}; CTS now: {1}, {2}", dsr ? "ok" : "no",
                              p1.Port.CtsHolding, p2.Port.CtsHolding);
            int bad = Direction(p1, p2, a[1] + " -> " + a[2], secs) + Direction(p2, p1, a[2] + " -> " + a[1], secs);
            Console.WriteLine(bad == 0 ? "PASS" : "FAIL: " + bad + " bad blocks");
            return bad == 0 ? 0 : 1;
        } finally {
            p1.Dispose();
            p2.Dispose();
        }
    }

    static int Direction(SerialWire from, SerialWire to, string name, int secs)
    {
        var rnd = new Random(1);
        const int B = 256;
        int blocks = 0, bad = 0;
        long bytes = 0;
        var sw = Stopwatch.StartNew();
        byte[] blk = new byte[B], got = new byte[B];
        to.Port.DiscardInBuffer();
        while (sw.Elapsed.TotalSeconds < secs) {
            rnd.NextBytes(blk);
            from.Write(blk, B);
            int n = 0;
            var t = Stopwatch.StartNew();
            while (n < B && t.ElapsedMilliseconds < 2000) {
                byte[] tmp = new byte[B - n];
                int k = to.Read(tmp, 100);
                Buffer.BlockCopy(tmp, 0, got, n, k);
                n += k;
            }
            blocks++;
            bytes += n;
            bool same = n == B;
            for (int i = 0; same && i < B; i++)
                same = got[i] == blk[i];
            if (!same) {
                bad++;
                Thread.Sleep(200);
                to.Port.DiscardInBuffer();
            }
        }
        Console.WriteLine("{0}: {1} blocks, {2} bad, {3:0} bytes/s", name, blocks, bad, bytes / sw.Elapsed.TotalSeconds);
        return bad;
    }
}
