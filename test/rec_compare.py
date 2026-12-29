"""master.wav recording format rate: is the recording that stretch of the master?"""
import subprocess, sys, struct, math
def pcm(p, rate):
    r = subprocess.run(["ffmpeg", "-loglevel", "error", "-i", p, "-f", "s16le", "-ac", "2", "-ar", str(rate), "-"], capture_output=True, check=True).stdout
    return r
master, rec, fmt, rate = sys.argv[1], sys.argv[2], int(sys.argv[3]), int(sys.argv[4])
info = subprocess.run(["ffprobe", "-v", "error", "-show_entries", "stream=codec_name,sample_rate,channels,bit_rate", "-of", "csv=p=0", rec], capture_output=True, text=True, check=True).stdout.strip()
want = ["pcm_s16le", "flac", "mp3", "mp3"][fmt]
assert info.startswith("%s,%d,2" % (want, rate)), info
if fmt >= 2: assert ["160000", "320000"][fmt - 2] in info, info
m, r = pcm(master, 44100), pcm(rec, rate)
secs = len(r) / 4 / rate
assert 4.8 < secs < 5.2, "%.3f s" % secs
if fmt <= 1 and rate == 44100:
    at = m.find(r[:4096]); assert at >= 0 and m[at:at + len(r)] == r, "not the same samples"
else:                                                    # the same two tones at the same level
    def level(b, sr, f):
        n = sr * 2; x = struct.unpack("<%dh" % (2 * n), b[4 * sr * 2:4 * sr * 4])[0::2]
        a = sum(v * math.cos(2 * math.pi * f * i / sr) for i, v in enumerate(x)); c = sum(v * math.sin(2 * math.pi * f * i / sr) for i, v in enumerate(x))
        return 2 * math.hypot(a, c) / n
    for f in (300, 550):
        d = 20 * math.log10(level(r, rate, f) / level(m, 44100, f)); assert abs(d) < 0.6, "%d Hz: %.2f dB" % (f, d)
print("  %s: %.2f s, %s" % (rec.rsplit("/", 1)[1], secs, info))
