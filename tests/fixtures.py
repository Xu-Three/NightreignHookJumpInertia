"""提取插件代码供离线测试，另生成一份与游戏资源无关的模拟绳线。"""
from pathlib import Path
from struct import pack


def unique(text, marker):
    if text.count(marker) != 1:
        raise ValueError(f"找不到唯一的场景测试入口 {marker!r}")
    return text.index(marker)


def scene_unit(src):
    code = (src / "HookPuppet.cpp").read_text(encoding="utf-8-sig")
    start = unique(code, "namespace HookPuppet")
    hooks = unique(code, "        struct FrameHook")
    reset = unique(code, "\n    void Reset()")
    install = unique(code, "\n    void Install()")
    if not start < hooks < reset < install:
        raise ValueError("场景初始化顺序变化，请核对离线测试边界")
    return code[start:hooks] + "    }\n" + code[reset:install] + "}\n"


def contact_unit(src):
    def body(name):
        code = (src / name).read_text(encoding="utf-8-sig")
        return code[unique(code, "namespace " + Path(name).stem):]

    return "\n".join(body(name) for name in ("HookContact.h", "HookContact.cpp", "HookDrag.h", "HookDrag.cpp"))


def velocity_unit(src):
    """只模拟时钟和物理控制器。保留状态锁、速度计算和结束分支。"""
    blast = (src / "Blast.cpp").read_text(encoding="utf-8-sig")
    carry = (src / "Carry.cpp").read_text(encoding="utf-8-sig")
    body = (blast[unique(blast, "namespace Blast"):] + "\n"
            + carry[unique(carry, "namespace Carry"):unique(carry, "        template <int N>")] + "    }\n}\n")
    clock = "using Clock = std::chrono::steady_clock;"
    if body.count(clock) != 2:
        raise ValueError("惯性时钟实现变化，请检查模拟时钟")
    return body.replace(clock, "using Clock = TestClock;")


def sample_curve():
    """按 HookRope::Load 的 NWR1 格式生成简单弧线，首尾偏移量始终为零。"""
    frames, samples = 29, 65
    body = bytearray()
    for frame in range(frames):
        t = frame / (frames - 1)
        body.extend(pack("<7f", 0, 12, 0, 1, 0, 0, 0))
        for point in range(samples):
            u = point / (samples - 1)
            bend = 4 * u * (1 - u)
            body.extend(pack("<3f", (2 * t - 1) * bend, 0, -3 * bend))
    checksum = 2166136261
    for octet in body:
        checksum = ((checksum ^ octet) * 16777619) & 0xFFFFFFFF
    return pack("<4sIII", b"NWR1", frames, samples, checksum) + body


if __name__ == "__main__":
    root = Path(__file__).resolve().parents[1]
    dest = root / "build/tests"
    dest.mkdir(parents=True, exist_ok=True)
    (dest / "sample.nwr").write_bytes(sample_curve())
    for name, extract in (("scene", scene_unit), ("contact", contact_unit), ("velocity", velocity_unit)):
        (dest / f"{name}_impl.inl").write_text(extract(root / "src"), encoding="utf-8")
    for name in ("Timing", "Switch"):
        code = (root / f"src/Cast{name}.cpp").read_text(encoding="utf-8-sig")
        body = code[unique(code, "namespace Cast" + name):]
        (dest / f"{name.lower()}_impl.inl").write_text(body, encoding="utf-8")
