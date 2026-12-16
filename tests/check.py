"""在启动 C++ 构建前核对版本、INI 样例和当前配置入口。仅使用 Python 标准库。"""
from configparser import ConfigParser
from pathlib import Path
import re

ROOT = Path(__file__).resolve().parents[1]


def read(name):
    return (ROOT / name).read_text(encoding="utf-8-sig")


def keys(source):
    sections = {}
    for line in source.splitlines():
        line = line.partition("//")[0]
        decl = re.search(r'constexpr auto (\w+)\s*=\s*"(\w+)"', line)
        if decl:
            sections[decl[1]] = decl[2]
        for match in re.finditer(r'\b(?:Bool|Float|Hex|List|Str|Steps)\((\w+|"\w+"),\s*"(\w+)"', line):
            section, key = match.groups()
            yield (section.strip('"') if section.startswith('"') else sections[section], key)


def check():
    version = read("version.txt").strip()
    if not re.fullmatch(r"\d+\.\d+\.\d+", version):
        raise ValueError("version.txt 需要三个版本号分量")
    for file, pattern in (("xmake.lua", r'^\s*set_version\("([^"]+)"\)'),
                          ("src/main.cpp", r'^\s*constexpr auto kVersion = "([^"]+)"')):
        if re.findall(pattern, read(file), re.M) != [version]:
            raise ValueError(f"{file} 版本与 version.txt 不一致")

    ini = ConfigParser(interpolation=None)
    ini.optionxform = str
    ini.read_string(read("NightreignWylderSkills.ini"))
    sample = {(section, key) for section in ini.sections() for key in ini[section]}
    expected = set(keys(read("src/Settings.cpp")))
    if sample != expected:
        raise ValueError(f"样例缺少 {sorted(expected - sample)}，未读取 {sorted(sample - expected)}")
    required = {"ADTF_Reapply_attackStart", "ADTF_Reapply_attackPowerStartInPlace"}
    for key in ("sPullEndEvents", "sUnlockEvents"):
        events = {e.strip() for e in ini["Hook"][key].split(",")}
        if required - events:
            raise ValueError(f"{key} 缺少轻击或重击接管事件")
    print(f"version {version}, {len(expected)} settings, BFCO handoff OK")


if __name__ == "__main__":
    check()
