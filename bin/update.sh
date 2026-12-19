#!/bin/bash
# flash-firmware.sh — P4CAN USB 固件烧录
# Created by Darvin on 2026/12/11.
set -eu

project=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
port=
baud=460800
dry_run=false
slot=
firmware=
usage() {
  printf "%s\n" "用法: ${0##*/} [--port 串口] [--baud 波特率] [--ota app0|app1] [--dry-run] [固件.bin]" "默认选择 bin/product/ 最新 P4C6 REV3.X 32M OTA，FULL 需显式指定文件；OTA 覆盖当前启动槽，FULL 从 0x0 完整写入。"
}
while [[ $# -gt 0 ]]; do
  case "$1" in
    --port|--baud|--ota)
      [[ $# -ge 2 && -n $2 ]] || { usage >&2; exit 2; }
      case "$1" in
        --port) port=$2 ;;
        --baud) baud=$2 ;;
        --ota) slot=$2 ;;
      esac
      shift 2 ;;
    --dry-run) dry_run=true; shift ;;
    -h|--help) usage; exit 0 ;;
    -*) usage >&2; exit 2 ;;
    *) [[ -z $firmware ]] || { usage >&2; exit 2; }; firmware=$1; shift ;;
  esac
done
[[ $baud =~ ^[1-9][0-9]*$ ]] || { usage >&2; exit 2; }
[[ -z $slot || $slot == app0 || $slot == app1 ]] || { usage >&2; exit 2; }
if [[ -z $firmware ]]; then
  for candidate in "$project/bin/product"/Edition-P4C6-????????????-REV3-32-O.bin; do
    if [[ -f $candidate && -r $candidate && ( -z $firmware || $candidate -nt $firmware ) ]]; then
      firmware=$candidate
    fi
  done
  if [[ -z $firmware ]]; then
    printf '未找到 P4C6 REV3.X 32M OTA，请先运行 %s/bin/build.sh 或指定固件路径。\n' "$project" >&2
    exit 1
  fi
  slot=${slot:-auto}
  printf '自动选择 OTA：%s\n' "$firmware"
elif [[ ! -f $firmware || ! -r $firmware || $firmware != *.bin ]]; then
  printf '固件必须是可读的 .bin 文件：%s\n' "$firmware" >&2
  exit 1
fi

# ESP32-P4 应用镜像的描述符位于 0x20，完整包的 bootloader 位于 0x2000。
size=$(python3 -c 'import os,sys; print(os.path.getsize(sys.argv[1]))' "$firmware")
if [[ $(xxd -p -l 1 < "$firmware") == e9 && $(xxd -p -s 12 -l 2 < "$firmware") == 1200 &&
      $(xxd -p -s 32 -l 4 < "$firmware") == 3254cdab ]]; then
  slot=${slot:-auto}
elif [[ -z $slot && ( $size == 16777216 || $size == 33554432 ) &&
        $(xxd -p -s 8192 -l 1 < "$firmware") == e9 && $(xxd -p -s 8204 -l 2 < "$firmware") == 1200 &&
        $(xxd -p -s 32768 -l 2 < "$firmware") == aa50 ]]; then
  printf '识别到 ESP32-P4 完整镜像。\n'
else
  printf '无法识别为受支持的 ESP32-P4 固件镜像。\n' >&2
  exit 1
fi

if "$dry_run"; then
  printf "%s\n" "文件检查通过: $firmware ($size 字节)，未连接串口。"
  if [[ -n $slot ]]; then
    printf "%s\n" "OTA 应用包：实际运行时读取设备分区表及启动记录，确定写入位置。"
  else
    printf "%s\n" "完整包：实际运行时核对 Flash 容量，从 0x0 写入全部内容。"
  fi
  exit 0
fi
arduino_root="$project/third_party/arduino"
[[ -d "$arduino_root/data/packages/esp32" ]] || arduino_root="$(dirname -- "$project")/.arduino"
esp32="${ARDUINO_DIRECTORIES_DATA:-$arduino_root/data}/packages/esp32"
esp=${ESPTOOL:-"$esp32/tools/esptool_py/5.3.1/esptool"}
if [[ ! -x $esp ]]; then esp=$(command -v esptool || true); fi
if [[ -z $esp ]]; then
  esp="$HOME/Library/Arduino15/packages/esp32/tools/esptool_py/5.3.1/esptool"
fi
if [[ ! -x $esp ]]; then
  printf '请先在当前环境安装 esptool 5（python3 -m pip install "esptool>=5,<6"）。\n' >&2
  exit 1
fi

if [[ -n $port ]]; then
  ports=("$port")
else
  shopt -s nullglob
  ports=(/dev/cu.usbmodem* /dev/cu.usbserial* /dev/ttyACM* /dev/ttyUSB*)
  if (( ${#ports[@]} == 0 )); then
    printf '未检测到 USB 串口。\n' >&2
    exit 1
  elif (( ${#ports[@]} > 1 )); then
    for i in "${!ports[@]}"; do
      printf '  %d) %s\n' "$((i+1))" "${ports[i]}"
    done
    printf '输入编号升级一块，输入 a 升级全部，回车取消：'
    read -r choice
    case "$choice" in
      a|A) ;;
      '') exit 0 ;;
      *) [[ $choice =~ ^[1-9][0-9]{0,5}$ ]] && (( choice <= ${#ports[@]} )) || {
           printf '无效的串口编号。\n' >&2; exit 2;
         }
         ports=("${ports[choice-1]}") ;;
    esac
  fi
fi
printf '固件：%s，波特率：%s\n' "$firmware" "$baud"

if [[ -n $slot ]]; then
  # Read the board's partition table and leave boot slot selection untouched.
  parser="$esp32/hardware/esp32/3.3.12/tools/gen_esp32part.py"
  if [[ ! -f $parser ]]; then
    parser="$HOME/Library/Arduino15/packages/esp32/hardware/esp32/3.3.12/tools/gen_esp32part.py"
  fi
  [[ -f $parser ]] || { printf "%s\n" "找不到 gen_esp32part.py，请安装 Arduino-ESP32 3.3.12。" >&2; exit 1; }
  table=$(mktemp /tmp/p4can-partitions.XXXXXX)
  trap 'rm -f -- "$table"' EXIT
fi

# 全部设备通过检查后再写入，每块板独立确定启动槽。
offsets=()
for port in "${ports[@]}"; do
  printf '检查串口 %s\n' "$port"
  if [[ -z $slot ]]; then
    flash_info=$("$esp" --chip esp32p4 --port "$port" flash-id)
    printf '%s\n' "$flash_info"
    if [[ $flash_info != *"Detected flash size: $((size / 1048576))MB"* ]]; then
      printf 'Flash 容量与固件不匹配，已停止。\n' >&2
      exit 1
    fi
    offsets+=(0x0)
    continue
  fi
  "$esp" --chip esp32p4 --port "$port" read-flash 0x8000 0x1000 "$table"
  csv=$(python3 "$parser" "$table")
  target=$(python3 -c '
import binascii, csv, pathlib, struct, subprocess, sys
slot, length, esp, port, table = sys.argv[1:]
rows = list(csv.reader(line for line in sys.stdin if not line.startswith("#")))

def partition_size(value):
    units = {"K": 1024, "M": 1048576}
    return int(value[:-1]) * units[value[-1]] if value[-1] in units else int(value, 0)

if slot == "auto":
    # Match the standard two-slot ESP-IDF boot layout. Refuse ambiguous rollback states.
    apps = [row[2] for row in rows if row[1] == "app"]
    metadata = [row for row in rows if row[1:3] == ["data", "ota"]]
    if sorted(apps) != ["ota_0", "ota_1"] or len(metadata) != 1 or partition_size(metadata[0][4]) != 8192:
        sys.exit("无法自动确认双 OTA 启动布局，请核对分区表后指定 --ota。")
    subprocess.run([esp, "--chip", "esp32p4", "--port", port, "read-flash", metadata[0][3], "0x2000", table], stdout=sys.stderr, check=True)
    data = pathlib.Path(table).read_bytes()
    if len(data) != 8192:
        sys.exit("OTA 启动记录读取不完整。")
    sequences = []
    for base in (0, 4096):
        entry = data[base:base + 32]
        if entry == bytes([255]) * 32:
            continue
        # Arduino boot_app0.bin initializes the unused second sector with a zero sequence.
        if base == 4096 and sequences == [1] and data[base:] == bytes(4) + bytes([255]) * 4092:
            continue
        sequence, state, checksum = struct.unpack("<I20xII", entry)
        if sequence in (0, 0xffffffff) or checksum != binascii.crc32(entry[:4], 0xffffffff):
            sys.exit("OTA 启动记录损坏，请核对启动槽后指定 --ota。")
        if state in (3, 4):
            continue
        if state not in (2, 0xffffffff):
            sys.exit("OTA 处于待验证或未知状态，请核对启动槽后指定 --ota。")
        sequences.append(sequence)
    if not sequences and data != bytes([255]) * 8192:
        sys.exit("没有有效的 OTA 启动记录，请核对启动槽后指定 --ota。")
    index = (max(sequences, default=1) - 1) % 2
else:
    index = int(slot[-1])

matches = [row for row in rows if row[1:3] == ["app", f"ota_{index}"]]
if len(matches) != 1:
    sys.exit("未找到唯一匹配的 OTA 分区。")
name, _, _, address, capacity, *_ = matches[0]
if not 0 < int(length) <= partition_size(capacity):
    sys.exit("OTA 镜像超过目标分区容量。")
print(f"{name} {hex(int(address, 0))}")
' "$slot" "$size" "$esp" "$port" "$table" <<< "$csv")
  read -r target_name offset <<< "$target"
  offsets+=("$offset")
  printf '%s 将覆盖 %s (%s)\n' "$port" "$target_name" "$offset"
done

if [[ -z $slot ]]; then
  printf '完整刷写会覆盖分区表和配置数据。\n'
fi
printf '请核对所选设备均适用此固件。确认写入 %d 块开发板 [y/N]？ ' "${#ports[@]}"
read -r answer
[[ $answer == y || $answer == Y ]] || exit 1
for i in "${!ports[@]}"; do
  printf '[%d/%d] 正在写入 %s\n' "$((i+1))" "${#ports[@]}" "${ports[i]}"
  "$esp" --chip esp32p4 --port "${ports[i]}" --baud "$baud" write-flash "${offsets[i]}" "$firmware"
  printf '%s 写入成功。\n' "${ports[i]}"
done
