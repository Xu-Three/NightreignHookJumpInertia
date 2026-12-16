"""把插件的场景和接触代码放进离线测试环境。只去掉引擎初始化和游戏依赖头文件。"""
from pathlib import Path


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
        return code[unique(code, "namespace HookContact"):]

    return body("HookContact.h") + "\n" + body("HookContact.cpp")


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


if __name__ == "__main__":
    root = Path(__file__).resolve().parents[1]
    dest = root / "build/tests"
    dest.mkdir(parents=True, exist_ok=True)
    for name, extract in (("scene", scene_unit), ("contact", contact_unit), ("velocity", velocity_unit)):
        (dest / f"{name}_impl.inl").write_text(extract(root / "src"), encoding="utf-8")
