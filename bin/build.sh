#!/usr/bin/env bash
set -euo pipefail

project="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
fqbn='esp32:esp32:esp32p4:ChipVariant=postv3,FlashSize=32M,PartitionScheme=app5M_fat24M_32MB,PSRAM=enabled,USBMode=hwcdc,CDCOnBoot=cdc,FlashMode=qio'
sdk=
radio=c6
check=false
while (($#)); do
    case "$1" in
        --sdk)
            [[ $# -ge 2 && -d "$2" ]] || { echo '--sdk 需要一个已存在的 SDK 目录。' >&2; exit 1; }
            sdk="$(cd -- "$2" && pwd)"
            shift 2 ;;
        --c5) radio=c5; shift ;;
        --check) check=true; shift ;;
        -h|--help)
            echo '用法：./bin/build.sh [--c5] [--sdk SDK目录] [--check]'
            echo '构建 postv3 / 32M 中文固件；默认使用 third_party/p4c6/postv3，--c5 选择 C5。'
            echo '--check 只检查环境与 SDK，不下载依赖或编译。'
            exit 0 ;;
        *) echo "未知参数：$1" >&2; exit 1 ;;
    esac
done

arduino_root="$project/third_party/arduino"
if [[ -x "$arduino_root/bin/arduino-cli" ]]; then
    export PATH="$arduino_root/bin:$PATH"
    export ARDUINO_BUILD_CACHE_PATH="${ARDUINO_BUILD_CACHE_PATH:-$arduino_root/cache}"
    export ARDUINO_DIRECTORIES_DATA="${ARDUINO_DIRECTORIES_DATA:-$arduino_root/data}"
    export ARDUINO_DIRECTORIES_DOWNLOADS="${ARDUINO_DIRECTORIES_DOWNLOADS:-$arduino_root/downloads}"
    export ARDUINO_DIRECTORIES_USER="${ARDUINO_DIRECTORIES_USER:-$arduino_root/user}"
fi
sdk=${sdk:-"$project/third_party/p4$radio/postv3"}
[[ -d "$sdk" ]] || { echo "找不到 SDK：$sdk" >&2; exit 1; }
sdk_args=(--build-property "compiler.sdk.path=$sdk"
    --build-property "compiler.c.elf.extra_flags=-Wl,--wrap=esp_hosted_sdio_set_config")
command -v python3 >/dev/null || { echo '找不到 python3。' >&2; exit 1; }
command -v arduino-cli >/dev/null || { echo '找不到 arduino-cli，请将 Arduino CLI 加入 PATH。' >&2; exit 1; }

probe="$(mktemp -d "${TMPDIR:-/tmp}/p4can-check.XXXXXX")"
trap 'rm -rf -- "$probe"' EXIT
mkdir "$probe/environment"
printf 'void setup() {}\nvoid loop() {}\n' > "$probe/environment/environment.ino"
properties="$(arduino-cli compile --fqbn "$fqbn" "${sdk_args[@]}" --build-path "$probe/build" --show-properties=expanded "$probe/environment")"
radio=$(printf '%s\n' "$properties" | python3 -c '
import hashlib, json, sys
from pathlib import Path
props = dict(line.split("=", 1) for line in sys.stdin.read().splitlines() if "=" in line)
if props.get("version") != "3.3.12":
    sys.exit("需要 Arduino-ESP32 3.3.12，当前为 " + props.get("version", "未知"))
sdk = Path(props.get("compiler.sdk.path", ""))
if not sdk.is_absolute() or not all((sdk / name).is_dir() for name in ("include", "lib", "flags")):
    sys.exit("SDK 路径无效或不完整：" + str(sdk))
try:
    pins = json.loads(Path(sys.argv[1]).read_text())
    target = next((target for target, files in pins.items() if all(
        hashlib.sha256((sdk / name).read_bytes()).hexdigest() == digest
        for name, digest in files.items())), None)
except OSError as error:
    sys.exit("SDK 检查失败：" + str(error))
if target is None:
    sys.exit("SDK 不匹配 edition 的 C5/C6 校验清单，请使用匹配的 SDK。")
print("环境检查通过：Arduino-ESP32 3.3.12，" + target + "，SDK " + str(sdk), file=sys.stderr)
print(target.lower())
' "$project/bin/hosted_sdk_3.3.12.json")
if "$check"; then exit 0; fi

timestamp=$(date +%Y%m%d%H%M)
release="$project/bin/product"
output="$release/Edition-P4${radio/c/C}-$timestamp-REV3-32"
if [[ -e "$output-O.bin" || -e "$output-F.bin" ]]; then
    echo "同一分钟的构建产物已存在：$output" >&2
    exit 1
fi
sketch="$(python3 - "$project" "$radio" <<'PYTHON'
from pathlib import Path
import shutil, subprocess, sys, tempfile
project = Path(sys.argv[1])
radio = sys.argv[2]
source = project / 'src/P4-CAN-Universal-v3.29.3'
work = project / 'build_variants/work'
work.mkdir(parents=True, exist_ok=True)
sketch = Path(tempfile.mkdtemp(prefix=radio + '-', dir=work)) / source.name
shutil.copytree(source, sketch, ignore=shutil.ignore_patterns('.git', 'build', '__pycache__'))
pins = sketch / 'pin_config.h'
text = pins.read_text()
assert text.count('#define HOSTED_SLAVE_IS_C5 0') == 1, 'C5/C6 配置宏不匹配'
pins.write_text(text.replace('#define HOSTED_SLAVE_IS_C5 0', '#define HOSTED_SLAVE_IS_C5 ' + str(int(radio == 'c5'))))
ino = sketch / (source.name + '.ino')
text = ino.read_text()
assert text.count('V3.29.3-C6v3') == 1, '固件版本串不匹配'
ino.write_text(text.replace('V3.29.3-C6v3', 'V3.29.3-' + radio.upper() + 'v3'))
subprocess.run([sys.executable, str(sketch / 'tools/build_dashboard.py')], check=True, stdout=sys.stderr)
print(sketch)
PYTHON
)"
arduino-cli compile --fqbn "$fqbn" "${sdk_args[@]}" \
    --build-path "$sketch/build" "$sketch"
ota="$sketch/build/${sketch##*/}.ino.bin"
merged="$sketch/build/${sketch##*/}.ino.merged.bin"
if [[ ! -s "$ota" || ! -s "$merged" ]]; then
    echo '构建产物缺失或为空。' >&2
    exit 1
fi
mkdir -p "$release"
for kind in O F; do
    source=$ota
    if [[ $kind == F ]]; then source=$merged; fi
    mv -n -- "$source" "$output-$kind.bin"
    if [[ -e "$source" ]]; then
        echo "构建产物已存在：$output-$kind.bin" >&2
        exit 1
    fi
    echo "$output-$kind.bin"
done
