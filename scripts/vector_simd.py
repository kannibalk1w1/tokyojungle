"""Swap the lifter's per-element VMX code for the calls in src/tj_ppu_simd.h.

Exact text both ways: off restores the lifter's own lines, so the other
post-lift patches (which match those) can run again on patched files."""
import re

V = r"&ctx->vr\[(\d+)\]"
LOAD = {n: "ppu_vldf4(&ctx->vr[{%s}],%s); " % (n, n) for n in "abc"}
STORE = "ppu_vstf4(&ctx->vr[{d}],d); }}"


def _float(names, expr):
    decl = ",".join("%s[4]" % n for n in names + "d")
    return ("{{ float " + decl + "; " + "".join(LOAD[n] for n in names) +
            "for(int i=0;i<4;i++) d[i]=" + expr + "; " + STORE)


def _compare(op):
    return ("{{ float a[4],b[4]; " + LOAD["a"] + LOAD["b"] +
            "uint32_t* d=(uint32_t*)&ctx->vr[{d}]; for(int i=0;i<4;i++) d[i]=a[i]" + op + "b[i]?~0u:0; }}")


# name, operand order in the call, lifter text
OPS = [
    ("tj_vmadd", "dabc", _float("abc", "a[i]*c[i]+b[i]")),
    ("tj_vnmsub", "dabc", _float("abc", "b[i]-a[i]*c[i]")),
    ("tj_vadd", "dab", _float("ab", "a[i]+b[i]")),
    ("tj_vsub", "dab", _float("ab", "a[i]-b[i]")),
    ("tj_vmin", "dab", _float("ab", "a[i]<b[i]?a[i]:b[i]")),
    ("tj_vmax", "dab", _float("ab", "a[i]>b[i]?a[i]:b[i]")),
    ("tj_vrsqrt", "db", _float("b", "1.0f/sqrtf(b[i])")),
    ("tj_vrecip", "db", _float("b", "1.0f/b[i]")),
    ("tj_vcmpeq", "dab", _compare("==")),
    ("tj_vcmpgt", "dab", _compare(">")),
    ("tj_vcmpge", "dab", _compare(">=")),
    ("tj_vsldoi", "dabs", "{{ uint8_t tmp[32]; memcpy(tmp, &ctx->vr[{a}], 16); memcpy(tmp+16, &ctx->vr[{b}], 16); "
                          "memcpy(&ctx->vr[{d}], tmp + {s}, 16); }}"),
    ("tj_lvlx", "de", "{{ uint64_t ea = {e}; uint32_t sh = (uint32_t)(ea & 0xF); uint8_t* m = vm_base + "
                      "(uint32_t)(ea & ~0xFULL); uint8_t* d = (uint8_t*)&ctx->vr[{d}]; for (int i = 0; i < 16; "
                      "i++) d[i] = (sh + (uint32_t)i < 16) ? m[sh + i] : 0; }}"),
]


def _call(name, order):
    args = ["{%s}" % k if k in "se" else "&ctx->vr[{%s}]" % k for k in order]
    if name == "tj_lvlx":
        args.insert(1, "vm_base")
    return "%s(%s);" % (name, ", ".join(args))


def _regex(template):
    seen = set()

    def group(m):
        k = m.group(1)
        if k in seen:
            return "(?P=%s)" % k
        seen.add(k)
        return "(?P<%s>%s)" % (k, r"[^;\n]+?" if k == "e" else r"\d+")
    text = re.escape(template.replace("{{", "\x01").replace("}}", "\x02"))
    text = re.sub(r"\\\{(\w)\\\}", group, text)
    return re.compile(text.replace("\x01", r"\{").replace("\x02", r"\}"))


TABLE = [(t, _call(n, o)) for n, o, t in OPS]
ON = [(_regex(t), c) for t, c in TABLE]
OFF = [(_regex(c), t) for t, c in TABLE]


def convert(text, on):
    """Return (text, replacements)."""
    count = 0
    for pattern, template in ON if on else OFF:
        text, n = pattern.subn(lambda m: template.format(**m.groupdict()), text)
        count += n
    return text, count
