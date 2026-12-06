#!/usr/bin/env bash
# ==============================================================================
# 青秋 v14 · 从源码重新构建 qq_v14.sh
# ------------------------------------------------------------------------------
# 前置依赖（只需准备一次）：
#   1) Android NDK r25c —— 设置下面的 NDK 为本机 NDK 路径
#   2) JDK（javac/java）—— 用于把 Java 源码编译成 classes.dex
#   3) r8.jar (含 d8) 与 android.jar —— 放到 dextools/ 目录
#      下载：
#        curl -L -o dextools/r8.jar "https://maven.aliyun.com/repository/google/com/android/tools/r8/8.2.47/r8-8.2.47.jar"
#        curl -L -o dextools/android.jar "https://maven.aliyun.com/repository/public/com/google/android/android/4.1.1.4/android-4.1.1.4.jar"
#   4) 一首 mp3（可自定义）—— 放到 ./audio.mp3，未放则沿用脚本内嵌音频
#
# 用法：
#   chmod +x build.sh && ./build.sh
# 产物：
#   ./qq_v14.sh   —— 可直接推到设备的成品脚本
# ==============================================================================
set -e
cd "$(dirname "$0")"

NDK="${NDK:-$HOME/android-ndk-r25c}"
CXX="$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/aarch64-linux-android29-clang++"
STRIP="$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-strip"
INC="-I. -I$NDK/toolchains/llvm/prebuilt/linux-x86_64/sysroot/usr/include -I$NDK/toolchains/llvm/prebuilt/linux-x86_64/sysroot/usr/include/aarch64-linux-android"

command -v "$CXX" >/dev/null || { echo "[!] 找不到 NDK clang++：$CXX，请设置 NDK 环境变量"; exit 1; }

echo "=== [1/4] 编译 C++ 主程序 (ANativeWindow overlay) ==="
$CXX -std=c++17 -O2 -fPIC -pie -static-libstdc++ -fno-exceptions -fno-rtti \
  $INC sfbuild/main.cpp sfbuild/audio_shim.cpp \
  sfbuild/imgui.cpp sfbuild/imgui_draw.cpp sfbuild/imgui_widgets.cpp sfbuild/imgui_tables.cpp \
  -llog -ldl -lm -o imgui_sf_v14
$STRIP imgui_sf_v14
echo "    产物 imgui_sf_v14 ($(wc -c < imgui_sf_v14) 字节)"

echo "=== [2/4] 编译 Java -> classes.dex (MediaPlayer + Looper) ==="
cd sfbuild/dextools
mkdir -p classes dexout
javac -source 8 -target 8 -Xbootclasspath/a:android.jar -d classes src/com/campanel/Main.java
java -cp r8.jar com.android.tools.r8.D8 --min-api 21 --output dexout \
  classes/com/campanel/Main.class \
  'classes/com/campanel/Main$1.class' \
  'classes/com/campanel/Main$2.class'
cd ../..
echo "    产物 dexout/classes.dex ($(wc -c < sfbuild/dextools/dexout/classes.dex) 字节)"

echo "=== [3/4] 准备 mp3 ==="
MP3="./audio.mp3"
if [ ! -f "$MP3" ]; then
  # 未自带 mp3 时，从现有成品脚本里提取已内嵌的音频，保证可重复构建
  echo "    未找到 ./audio.mp3，尝试从现有 qq_v14.sh 提取内嵌音频"
  python3 - <<'PY'
import re, base64, os
s=open('qq_v14.sh',encoding='utf-8').read()
m=re.search(r"<<'MP3_B64'\n(.*?)\nMP3_B64", s, re.S)
if not m:
    print("[!] 未找到内嵌 mp3，请放一个 audio.mp3 到当前目录"); raise SystemExit(1)
open('audio.mp3','wb').write(base64.b64decode(m.group(1)))
print("    已从脚本提取 audio.mp3")
PY
fi

echo "=== [4/4] base64 封装生成 qq_v14.sh ==="
python3 - <<'PY'
import base64, textwrap, os
BIN=open('imgui_sf_v14','rb').read()
DEX=open('sfbuild/dextools/dexout/classes.dex','rb').read()
MP3=open('audio.mp3','rb').read()
def blk(d,w=100): return "\n".join(textwrap.wrap(base64.b64encode(d).decode(),w))
script=f'''#!/system/bin/sh
# ==============================================================================
#  青秋 v14 · 本地悬浮工具面板 (clean)
#  - 灰色背景 + 可拖动/居中圆角菜单 + 圆角图片预览
#  - 前置摄像头 / 截图(仅本地演示) / 开机重启检测
#  - 关机/重启按钮 -> 执行本文件最下方 ACTION 自定义脚本(默认退出)
#  - 音乐: Java MediaPlayer dex 经 app_process 后台播放(不阻塞)
#  - 不含格机/分区破坏/远程下发/加密规避/防录屏/寄生
#  停止: touch /data/local/tmp/qq_stop
# ==============================================================================
if [ "$(id -u)" != "0" ]; then
  echo "[*] not root, try su ..."
  if command -v su >/dev/null 2>&1; then exec su -c "sh $0"; fi
  echo "[!] root unavailable"; exit 1
fi
D=/data/local/tmp/campanel
mkdir -p "$D"; chmod 755 "$D"
rm -f /data/local/tmp/qq_stop 2>/dev/null || true
echo "============================================"
echo "  青秋 BUILD v14 · 本地工具面板"
echo "  二进制 {len(BIN)}B · dex {len(DEX)}B · mp3 {len(MP3)}B"
echo "============================================"
base64 -d > "$D/classes.dex" <<'DEX_B64'
{blk(DEX)}
DEX_B64
base64 -d > "$D/audio.mp3" <<'MP3_B64'
{blk(MP3)}
MP3_B64
chmod 644 "$D/classes.dex" "$D/audio.mp3"
cat > "$D/action.sh" <<'ACTION_SCRIPT'
#!/system/bin/sh
# 「关机/重启」按钮点击时执行的脚本。默认动作：退出面板。
touch /data/local/tmp/qq_stop
ACTION_SCRIPT
chmod 755 "$D/action.sh"
APP_PROC=$(command -v app_process || echo /system/bin/app_process)
"$APP_PROC" -Djava.class.path="$D/classes.dex" /system/bin com.campanel.Main "$D/audio.mp3" >"$D/music.log" 2>&1 &
echo "[*] music started (pid $!)"
BIN=/data/local/tmp/qq_v14_bin
base64 -d > "$BIN" <<'PAYLOAD_B64'
{blk(BIN)}
PAYLOAD_B64
chmod 755 "$BIN"
echo "[*] launching panel from $BIN ..."
exec "$BIN"
'''
open('qq_v14.sh','w').write(script)
os.chmod('qq_v14.sh',0o755)
print("产物 qq_v14.sh：", len(script), "字节")
PY
echo "=== 校验 ==="
sh -n qq_v14.sh && echo "sh 语法 OK"
echo "完成：./qq_v14.sh 即成品脚本"
