# -*- coding: utf-8 -*-
"""中文补完：1) 静态属性/提示文案；2) 注入运行时中文扫译器，覆盖 JS 动态生成的英文。"""
import io, re, shutil, sys

F = r"D:\p4build\src329\P4-CAN-Universal-v3.29.3\dashboard_source.html"
shutil.copy2(F, F + ".bak_zhsweep")
txt = io.open(F, encoding="utf-8").read()

# ---------- 1) 静态属性文案 ----------
ATTR = {
    "Blinker TX mode": "转向灯发送模式",
    "CAN 1 RX GPIO": "CAN 1 接收 GPIO",
    "CAN 1 TX GPIO": "CAN 1 发送 GPIO",
    "CAN 2 RX GPIO": "CAN 2 接收 GPIO",
    "CAN 2 TX GPIO": "CAN 2 发送 GPIO",
    "CAN 3 RX GPIO": "CAN 3 接收 GPIO",
    "CAN 3 TX GPIO": "CAN 3 发送 GPIO",
    "Dashboard appearance value": "仪表盘外观取值",
    "Dashboard appearance": "仪表盘外观",
    "Dashboard polling rate value": "仪表盘刷新频率取值",
    "Dashboard polling rate": "仪表盘刷新频率",
    "Dashboard": "仪表盘导航",
    "Firmware .bin file": "固件 .bin 文件",
    "Legacy TSL9 route": "旧版 TSL9 路由",
    "Mode 1 MUX1 transmit wait": "模式 1 MUX1 发送等待",
    "NAG method": "NAG 方法",
    "R79 AP delay in seconds": "R79 AP 延迟（秒）",
    "R79 AP policy": "R79 AP 策略",
    "R79 bit18 policy": "R79 bit18 策略",
    "R79 mode": "R79 模式",
    "Summon Heartbeat continuous override": "召唤心跳持续覆盖",
    "Summon Heartbeat raw value": "召唤心跳原始值",
    "TSL9 input assist mode": "TSL9 输入辅助模式",
    "TSL9 periodic right speed interval in seconds": "TSL9 周期右滚间隔（秒）",
    "TSL9 sequence": "TSL9 序列",
    "Torque auto right scroll interval in seconds": "扭矩自动右滚间隔（秒）",
    "Torque auto right scroll waveform": "扭矩自动右滚波形",
    "V12 / V13 HW3": "V12 / V13 HW3 芯片",
    "Vehicle profile setup": "车辆配置",
    "Visual Speed Control injection bus": "视觉限速控制注入总线",
    "Leave blank to keep current password": "留空则保留当前密码",
    "1–600 seconds · default 30 seconds": "1–600 秒 · 默认 30 秒",
}
for en, zh in ATTR.items():
    for attr in ("aria-label", "placeholder", "title"):
        before = '%s="%s"' % (attr, en)
        if before in txt:
            txt = txt.replace(before, '%s="%s"' % (attr, zh))
            print("attr:", en, "->", zh)

# 首页刷新文案里的 “default”
old = "?(dashboardPollMs===500?' · default':'')"
if old in txt:
    txt = txt.replace(old, "?(dashboardPollMs===500?' · 默认':'')")
    print("poll default -> 默认")
else:
    print("WARN: poll default literal not found")

# ---------- 2) 运行时中文扫译器 ----------
DICT_JS = r"""
/* P4-ZH-SWEEP · 兜底中文扫译：把 JS 动态写出的英文状态/提示换成中文（只动文本，不动逻辑） */
(function(){
  var D = {
    "SUSPENDED": "已挂起", "Suspended": "已挂起",
    "Suspended · AP active or status unavailable": "已挂起 · AP 活跃或状态不可用",
    "CAN OFFLINE": "CAN 离线", "WAIT TEMPLATE": "等待模板", "TEMPLATE READY": "模板就绪",
    "AP WAIT": "AP 等待", "AP UNKNOWN": "AP 未知", "NO DATA": "无数据", "NO FRAMES": "无报文",
    "NO ID": "无 ID", "NO STATUS": "无状态", "NO LANES": "无车道", "NOT ALLOCATED": "未分配",
    "NOT INITIALIZED": "未初始化", "NOT POLLED": "未轮询", "ARCHIVE FULL": "存档已满",
    "CAPACITY FULL": "容量已满", "SEGMENTS FULL": "分段已满", "CLEAR PENDING": "待清除",
    "FIRST BOOT": "首次启动", "FIRMWARE PROFILE": "固件配置", "PROFILE SETUP MODE": "配置模式",
    "PROFILE CHANGE": "配置变更", "EXITING HIGHWAY": "正在驶离高速",
    "NEEDS ONE READY CONNECTION": "需要一条就绪连接",
    "ID PRESENT · NVS VERIFY FAILED": "ID 存在 · NVS 校验失败", "INTERNAL RAM": "内部 RAM",
    "MISSION INVALID": "任务无效", "OPPOSITE CARRIER": "反向载波", "POOR VIEW": "视野不佳",
    "RANDOM WALK": "随机游走", "READY · AP ACTIVE": "就绪 · AP 已启用", "SOLID LANE": "实线车道",
    "SONICS INVALID": "提示音无效", "STOCK · STOP CARRIER": "原厂值 · 停止载波",
    "TP FOLLOW": "跟车扭矩", "TTC LEFT": "TTC 左", "TTC RIGHT": "TTC 右",
    "TTC+USS LEFT": "TTC+USS 左", "TTC+USS RIGHT": "TTC+USS 右", "VEHICLE SPEED": "车速",
    "WAIT FWD LEFT": "等待前方左", "WAIT FWD RIGHT": "等待前方右",
    "WAIT SIDE LEFT": "等待侧方左", "WAIT SIDE RIGHT": "等待侧方右",
    "WAIT HANDS ON": "等待手握方向盘", "WAITING FOR LANE": "等待车道",
    "BLINKER OFF": "转向灯关闭", "ABORT OBST LEFT": "中断 · 障碍左侧",
    "ABORT OBST RIGHT": "中断 · 障碍右侧", "ABORT OTHER": "中断 · 其他",
    "IN PROGRESS LEFT": "进行中 · 左", "IN PROGRESS RIGHT": "进行中 · 右",
    "LANE TYPE LEFT": "车道类型 · 左", "LANE TYPE RIGHT": "车道类型 · 右",
    "LC HEALTH BAD": "变道健康度差", "AUTO ARMED": "自动已待命", "AUTO WARMUP": "自动预热中",
    "NOA INACTIVE": "NOA 未启用", "NOA · EXIT WAIT": "NOA · 退出等待",
    "AP ONLY · BLOCKED": "仅 AP · 已拦截", "AP ONLY · OPEN": "仅 AP · 开放",
    "AP bypass · other gates apply": "AP 旁路 · 其他门控仍生效",
    "UNKNOWN BUS": "未知总线", "INVALID ROUTE": "路由无效", "BUS OFF": "总线关闭",
    "BT OFF": "蓝牙关闭", "Bluetooth OFF": "蓝牙关闭", "Bluetooth Off": "蓝牙关闭",
    "Bluetooth ON": "蓝牙已开启", "Bluetooth connected": "蓝牙已连接",
    "HUMAN INTERACTION": "人工接管", "Human interaction": "人工接管",
    "AP engaged": "AP 已启用", "AP only": "仅 AP 期间",
    "ON · AP only": "开启 · 仅 AP 期间",
    "ON · PRE-AP + AP ACTIVE · AP state gate bypassed": "开启 · AP 前 + AP 启用中 · 已绕过 AP 状态门控",
    "Park standby": "驻车待命",
    "Waiting for AP": "等待 AP", "Waiting for Autopilot": "等待自动辅助驾驶",
    "Waiting for Autopilot to engage.": "等待自动辅助驾驶启用。", "Waiting for NOA": "等待 NOA",
    "Waiting for signals": "等待信号", "Waiting for stock": "等待原厂值",
    "Waiting for the dashboard access point…": "正在等待仪表盘热点…",
    "Settings ready": "设置就绪", "Settings unavailable": "设置不可用",
    "Settings unavailable · retrying": "设置不可用 · 重试中",
    "Save failed · restored saved settings": "保存失败 · 已恢复原设置",
    "Saved settings reloaded": "已重新载入原设置", "Save response not confirmed": "保存响应未确认",
    "Save result unknown · checking saved settings": "保存结果未知 · 正在核对已保存设置",
    "Retry Status": "重试状态", "Check Status": "检查状态", "Scan Again": "重新扫描",
    "Choose setting": "选择设置", "Device found": "已发现设备", "Device name": "设备名称",
    "Manual connect": "手动连接", "Connect manually now.": "立即手动连接。",
    "Auto connect": "自动连接", "Automatic reconnection is enabled.": "已启用自动重连。",
    "Current Bluetooth state": "当前蓝牙状态",
    "Bluetooth is busy. Please try again.": "蓝牙忙，请稍后重试。",
    "The Bluetooth connection could not be completed.": "蓝牙连接未能完成。",
    "Disconnect this button until manually reconnected.": "断开此按键，直到手动重连。",
    "Pair request could not be started.": "配对请求未能启动。",
    "More than one unregistered button is nearby. Choose the correct button.": "附近有多个未注册按键，请选择正确的按键。",
    "Multiple Buttons Found": "发现多个按键", "S3XY Button": "S3XY 按键",
    "this S3XY Button": "此 S3XY 按键", "The button": "该按键",
    "Preparing button": "正在准备按键",
    "Searching for a pairing-mode S3XY Button. Keep the button close to P4-CAN until setup finishes.": "正在搜索处于配对模式的 S3XY 按键，完成前请保持按键靠近 P4-CAN。",
    "P4-CAN will keep trying eligible buttons.": "P4-CAN 会继续尝试符合条件的按键。",
    "Securing connection": "正在建立安全连接",
    "Use S3XY buttons for assigned vehicle actions.": "使用 S3XY 按键执行已分配的车辆操作。",
    "Excellent signal": "信号极佳", "Good signal": "信号良好", "Weak signal": "信号较弱",
    "Very weak signal": "信号极弱", "Not secure": "不安全", "Signal unavailable": "信号不可用",
    "Global Auto Connect is OFF in Settings → Wireless.": "全局自动连接在「设置 → 无线」中为关闭。",
    "Global Auto Connect is ON. This device setting controls whether this button participates.": "全局自动连接已开启；此设备设置决定该按键是否参与。",
    "Global Auto Connect is off.": "全局自动连接已关闭。",
    "Factory Reset · Rebooting": "恢复出厂设置 · 正在重启",
    "OTA Complete · Rebooting": "OTA 完成 · 正在重启",
    "Reboot P4-CAN now?": "现在重启 P4-CAN？",
    "Reset NVS · Keep S3XY & BLE": "重置 NVS · 保留 S3XY 与蓝牙",
    "Reset all Driver Monitoring Capture segments?": "重置全部驾驶员监控记录分段？",
    "Reset runtime counters and permanently delete stored BUS OFF evidence?": "重置运行计数并永久删除已保存的 BUS OFF 记录？",
    "Resetting Bluetooth Data": "正在重置蓝牙数据",
    "Resetting Firmware Settings": "正在重置固件设置",
    "Research Capture A": "研究记录 A", "Research Capture B": "研究记录 B",
    "Research Capture C": "研究记录 C", "Research Capture D": "研究记录 D",
    "Research Capture Reset": "重置研究记录",
    "Hard reinitialize BODY, CHASSIS and PARTY?": "硬重启初始化 车身、底盘 与 PARTY？",
    "Cancel a lane change with the front door-open button.": "用前门开启按钮取消变道。",
    "Open the driver window with a two-frame Auto Down test pulse?": "用两帧 Auto Down 测试脉冲打开驾驶员车窗？",
    "Reset NAG to Mode H defaults?": "将 NAG 恢复为模式 H 默认值？",
    "Mode H reset failed": "模式 H 重置失败", "Mode H update failed": "模式 H 更新失败",
    "Mode update failed": "模式更新失败", "NAG reset failed": "NAG 重置失败",
    "NAG update failed": "脱手提醒更新失败", "Stop behavior update failed": "停止行为更新失败",
    "LAB is disabled": "实验功能未启用", "Unsupported topology": "拓扑不支持",
    "Vehicle capabilities unavailable.": "车辆能力不可用。",
    "Select your vehicle.": "请选择车型。",
    "Select the vehicle. All profiles use BODY, CHASSIS and PARTY on three native TWAI controllers.": "请选择车型。所有配置都通过三个原生 TWAI 控制器使用 车身、底盘 与 PARTY。",
    "Change vehicle profile.": "更改车辆配置。",
    "Change acceleration response for this drive.": "更改本次驾驶的加速响应。",
    "Use Chill acceleration and chosen regen during AP.": "AP 期间使用「轻松」加速和所选能量回收。",
    "Classic steering torque table injection while AP is active.": "AP 启用期间使用经典转向扭矩表注入。",
    "Continuous randomized torque-table selection while AP is active.": "AP 启用期间持续随机选择扭矩表。",
    "Alternates injection bursts with pause windows while AP is active.": "AP 启用期间「注入突发」与「暂停窗口」交替进行。",
    "Signal automatically for NOA lane changes.": "NOA 变道时自动打转向灯。",
    "HARD PAUSE active by default · confirmed STOPPED produces no Mode H TX.": "默认启用硬暂停 · 确认 STOPPED 时不发送模式 H。",
    "Stock already 0 · no TX": "原厂值已为 0 · 不发送",
    "Stock-opposite carrier and Human Interaction events.": "原厂反向载波及人工接管事件。",
    "Strict speed gate": "严格车速门控",
    "View the current Summon session and status.": "查看当前召唤会话与状态。",
    "Summon Heartbeat": "召唤心跳", "Summon session": "召唤会话",
    "Torque table": "扭矩表", "Burst cadence": "突发节奏",
    "Per-RX carrier": "逐帧载波", "Per-RX random": "逐帧随机",
    "0.10–0.60 Nm carrier": "载波 0.10–0.60 Nm",
    "Torque · Party CAN A": "扭矩 · PARTY CAN A",
    "Body CAN A · 0x39B": "车身 CAN A · 0x39B",
    "Chassis CAN B · 0x399": "底盘 CAN B · 0x399",
    "Party CAN A · 0x399": "PARTY CAN A · 0x399",
    "CAN A · BODY": "CAN A · 车身", "CAN B · CHASSIS": "CAN B · 底盘",
    "CAN A · PARTY": "CAN A · PARTY", "CAN B · VH": "CAN B · VH",
    "RAW RX · PRE 5 s · POST 2 s · auto re-arm": "原始接收 · 前置 5 秒 · 后置 2 秒 · 自动重新武装",
    "ULC CONFIRM · 6 targeted IDs · PRE 3 s + POST 7 s": "ULC 确认 · 6 个目标 ID · 前置 3 秒 + 后置 7 秒",
    "LEFT legacy": "左 · 旧版",
    "Mode 1 · SmartSummonOnly · default STOCK": "模式 1 · 仅智能召唤 · 默认原厂值",
    "Mode 2 always preserves the stock bit18 value": "模式 2 始终保留原厂 bit18 值",
    "Mode B · Burst / Pause": "模式 B · 突发 / 暂停",
    "Mode C · Random Walk": "模式 C · 随机游走",
    "Apply Mode H Tuning": "应用模式 H 调校",
    "Apply Mode H Tuning · Unsaved": "应用模式 H 调校 · 未保存",
    "Save Delay": "保存延迟", "Save Delay · Unsaved": "保存延迟 · 未保存",
    "Save Wait Times": "保存等待时间", "Save Wait Times · Unsaved": "保存等待时间 · 未保存",
    "Cancel pause": "取消暂停", "Release unconfirmed": "释放未确认",
    "Left Blinker": "左转向灯", "Right Blinker": "右转向灯",
    "No file selected": "未选择文件", "Password unchanged": "密码未修改",
    "Preparing BLE CSV": "正在准备蓝牙 CSV",
    "Preparing Driver Monitoring CSV": "正在准备驾驶员监控 CSV",
    "Preparing System Stats JSON": "正在准备系统统计 JSON",
    "Profile save failed:": "配置保存失败：",
    "Your selection is kept. Retry Save Profile & Reboot.": "已保留你的选择，请重试「保存配置并重启」。",
    "Upload cancelled": "上传已取消", "Upload error": "上传出错", "Upload timed out": "上传超时",
    "No frames yet": "暂无报文", "unknown error": "未知错误", "Not supported": "不支持",
    "Invalid delay response": "延迟响应无效", "Invalid profile status": "配置状态无效",
    "Invalid response": "响应无效",
    "Could not read the profile status. This does not confirm an NVS storage fault. Retry Status to check again.": "无法读取配置状态，这并不代表 NVS 存储故障，请点「重试状态」再检查。",
    "capture mode change failed ·": "捕获模式切换失败 ·",
    "since last frame": "距上一帧", "since frame": "距上帧",
    "Acceleration Mode Toggle": "加速模式开关",
    "Auto Blinker Toggle": "自动转向灯开关",
    "TLSSC Toggle": "TLSSC 开关",
    "NOA Lane Change Cancel": "NOA 变道取消", "NOA exit confirmation": "NOA 退出确认",
    "Echo enabled": "回显已启用", "Echo disabled": "回显已关闭",
    "Controller unavailable": "控制器不可用",
    "Performance Mode": "性能模式",
    "OFF": "关闭", "ON": "开启", "READY": "就绪", "STANDBY": "待命", "BUSY": "忙",
    "ACTIVE": "启用中", "IDLE": "空闲", "UNKNOWN": "未知", "ERROR": "错误",
    "BLOCKED": "已拦截", "WAIT": "等待", "RUNNING": "运行中", "STOPPED": "已停止",
    "PAUSED": "已暂停", "COMPLETED": "已完成", "AVAILABLE": "可用", "UNAVAILABLE": "不可用",
    "DEFAULT": "默认", "AUTOPILOT": "AP 已启用", "SUMMON": "召唤", "NONE": "无"
  };
  var SKIP = {"SCRIPT":1,"STYLE":1,"TEXTAREA":1};
  function lookup(s){
    var k = s.replace(/\s+/g, " ").trim();
    if (!k) return null;
    if (D.hasOwnProperty(k)) return D[k];
    return null;
  }
  function fixNode(n, parentTag){
    if (!n.nodeValue || !parentTag || SKIP[parentTag]) return;
    var v = n.nodeValue;
    if (!/[A-Za-z]{2,}/.test(v)) return;
    var hit = lookup(v);
    if (hit === null) return;
    var lead = v.match(/^\s*/)[0], tail = v.match(/\s*$/)[0];
    n.nodeValue = lead + hit + tail;
  }
  var busy = false;
  function sweep(root){
    if (busy) return;
    busy = true;
    try {
      var walker = document.createTreeWalker(root || document.body, NodeFilter.SHOW_TEXT, null);
      var n;
      while ((n = walker.nextNode())) fixNode(n, n.parentNode && n.parentNode.tagName);
      var attrs = ["placeholder", "title", "aria-label"];
      (root || document.body).querySelectorAll("[placeholder],[title],[aria-label]").forEach(function(el){
        attrs.forEach(function(a){
          var val = el.getAttribute(a);
          if (!val) return;
          var hit = lookup(val);
          if (hit !== null) el.setAttribute(a, hit);
        });
      });
    } finally { busy = false; }
  }
  function boot(){
    sweep(document.body);
    var timer = 0;
    var obs = new MutationObserver(function(){
      if (busy) return;
      clearTimeout(timer);
      timer = setTimeout(function(){ sweep(document.body); }, 250);
    });
    obs.observe(document.body, {subtree: true, childList: true, characterData: true});
  }
  if (document.readyState === "loading") document.addEventListener("DOMContentLoaded", boot);
  else boot();
})();
"""

BLOCK = "<script>\n" + DICT_JS + "\n</script>\n"
needle = "</body>"
if needle not in txt:
    sys.exit("no </body>")
if "P4-ZH-SWEEP" in txt:
    print("already patched")
else:
    txt = txt.replace(needle, BLOCK + needle, 1)
    print("sweeper injected")

io.open(F, "w", encoding="utf-8", newline="\n").write(txt)
print("html bytes:", len(txt.encode()))
